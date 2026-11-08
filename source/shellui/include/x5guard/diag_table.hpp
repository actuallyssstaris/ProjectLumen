#pragma once

/* x5Guard diagnostics' pure part (no PS5 calls, host-tested in
   source/util/tests): cleaning evidence, the bounded table of notes and the
   report JSON. diag.cpp owns the lock, the logs and the files. */

#include "x5guard/diag.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace X5Guard::Diag::Table {

constexpr size_t kMaxDetail = 160;  /* bytes of a detail or target kept */
constexpr size_t kMaxName = 48;     /* bytes of a component name */
constexpr size_t kMaxKeys = 512;    /* distinct (component, kind, what) */
constexpr size_t kMaxOffComponents = 64;
constexpr size_t kMaxOffReasons = 8; /* per component */

inline const char *KindName(Kind kind) {
  switch (kind) {
  case Kind::Image: return "Image";
  case Kind::Class: return "Class";
  case Kind::Method: return "Method";
  case Kind::Field: return "Field";
  case Kind::Enum: return "Enum";
  case Kind::Detour: return "Detour";
  case Kind::Symbol: return "Symbol";
  case Kind::Pattern: return "Pattern";
  case Kind::Script: return "Script";
  case Kind::File: return "File";
  case Kind::Other: return "Other";
  }
  return "Other";
}

/* Bytes of the valid UTF-8 character at `at`, or 0. */
inline size_t Utf8Length(const std::string &text, size_t at) {
  const unsigned char c = static_cast<unsigned char>(text[at]);
  const size_t n = c < 0x80                ? 1
                   : c >= 0xC2 && c <= 0xDF ? 2
                   : c >= 0xE0 && c <= 0xEF ? 3
                   : c >= 0xF0 && c <= 0xF4 ? 4
                                            : 0;
  if (n == 0 || at + n > text.size())
    return 0;
  for (size_t k = 1; k < n; ++k)
    if ((static_cast<unsigned char>(text[at + k]) & 0xC0) != 0x80)
      return 0;
  return n;
}

/* One line, valid UTF-8 (a broken byte becomes '?'), no control bytes, at
   most `cap` bytes and never cut inside a character: safe in a log line and
   in the report JSON. */
inline std::string Clean(const std::string &text, size_t cap = kMaxDetail) {
  std::string out;
  for (size_t at = 0; at < text.size();) {
    const size_t n = Utf8Length(text, at);
    const unsigned char c = static_cast<unsigned char>(text[at]);
    if (n == 1 && (c < 0x20 || c == 0x7f)) {
      ++at;
      continue;
    }
    if (out.size() + (n ? n : 1) > cap)
      break;
    if (n == 0)
      out += '?';
    else
      out.append(text, at, n);
    at += n ? n : 1;
  }
  return out;
}

inline std::string JsonString(const std::string &text) {
  std::string out = "\"";
  for (unsigned char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += static_cast<char>(c);
    } else if (c < 0x20) {
      static const char kHex[] = "0123456789abcdef";
      out += "\\u00";
      out += kHex[c >> 4];
      out += kHex[c & 15];
    } else {
      out += static_cast<char>(c);
    }
  }
  return out + "\"";
}

struct Entry {
  std::string component;
  Kind kind = Kind::Other;
  std::string what;
  unsigned hits = 0;
  unsigned misses = 0;
  std::string first_detail; /* of the first miss */
  std::string last_detail;
  int64_t first_miss_ms = -1; /* since AniketosHEN loaded */
};

enum class Outcome {
  Hit,
  FirstMiss, /* the first miss of this key: log it */
  Miss,      /* a repeat: only counted */
  Full,      /* the table just filled: log that once */
  Dropped,   /* past the cap: only the totals count it */
};

enum class Off { Known, Added, First /* first reason of the component */ };

struct Context {
  std::string hen;
  std::string firmware;
  std::string model;
  int64_t uptime_s = 0;
};

/* Not thread-safe: diag.cpp calls it under its lock. Copyable, so a report
   is built from a copy outside the lock. */
class Store {
public:
  Outcome Note(const std::string &component, Kind kind, const std::string &what,
               bool ok, const std::string &detail, int64_t now_ms) {
    ok ? ++hits_ : ++misses_;
    std::string key = component;
    key += '\x1f';
    key += static_cast<char>('A' + static_cast<int>(kind));
    key += what;
    auto it = entries_.find(key);
    if (it == entries_.end() && ok) {
      /* a hit of a target that never missed: a per-component count, no
         slot (thousands of lookups succeed; only misses need their own) */
      if (component_hits_.size() < kMaxKeys || component_hits_.count(component))
        ++component_hits_[component];
      return Outcome::Hit;
    }
    if (it == entries_.end()) {
      if (entries_.size() >= kMaxKeys)
        return ++overflow_ == 1 ? Outcome::Full : Outcome::Dropped;
      Entry entry;
      entry.component = component;
      entry.kind = kind;
      entry.what = what;
      it = entries_.emplace(std::move(key), std::move(entry)).first;
    }
    Entry &entry = it->second;
    if (ok) {
      ++entry.hits;
      return Outcome::Hit;
    }
    if (entry.misses++ == 0) {
      entry.first_detail = detail;
      entry.first_miss_ms = now_ms;
    }
    entry.last_detail = detail;
    return entry.misses == 1 ? Outcome::FirstMiss : Outcome::Miss;
  }

  Off FeatureOff(const std::string &component, const std::string &reason) {
    auto it = off_.find(component);
    if (it == off_.end()) {
      if (off_.size() >= kMaxOffComponents)
        return Off::Known;
      off_[component].push_back(reason);
      return Off::First;
    }
    std::vector<std::string> &reasons = it->second;
    if (reasons.size() >= kMaxOffReasons ||
        std::find(reasons.begin(), reasons.end(), reason) != reasons.end())
      return Off::Known;
    reasons.push_back(reason);
    return Off::Added;
  }

  unsigned Hits() const { return hits_; }
  unsigned Misses() const { return misses_; }
  unsigned Overflow() const { return overflow_; }

  /* What is missing, as one line per target and per feature-off reason,
     sorted: the same problems give the same text however the session went
     (counts and times are left out), so a report is sent again only when
     something new is missing. Empty when nothing is. */
  std::string MissingSignature() const {
    std::vector<std::string> lines;
    for (const auto &item : entries_)
      if (item.second.misses)
        lines.push_back(item.second.component + "|" +
                        KindName(item.second.kind) + "|" + item.second.what);
    for (const auto &item : off_)
      for (const std::string &reason : item.second)
        lines.push_back(item.first + "|off|" + reason);
    std::sort(lines.begin(), lines.end());
    std::string out;
    for (const std::string &line : lines)
      out += line + "\n";
    return out;
  }

  /* "OSK, PadSpeaker": components with a miss, by name. */
  std::string MissingComponents() const {
    std::vector<std::string> names;
    for (const auto &item : entries_)
      if (item.second.misses)
        names.push_back(item.second.component);
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    std::string out;
    for (const std::string &name : names)
      out += (out.empty() ? "" : ", ") + name;
    return out;
  }

  /* Components with a miss or a feature off first, then by name; inside one,
     the missing targets by kind and name. */
  std::string ReportJson(const Context &context) const {
    struct Component {
      unsigned hits = 0, misses = 0;
      std::vector<const Entry *> missing;
      const std::vector<std::string> *off = nullptr;
    };
    std::map<std::string, Component> components;
    for (const auto &item : entries_) {
      const Entry &entry = item.second;
      Component &component = components[entry.component];
      component.hits += entry.hits;
      component.misses += entry.misses;
      if (entry.misses)
        component.missing.push_back(&entry);
    }
    for (const auto &item : component_hits_)
      components[item.first].hits += item.second;
    for (const auto &item : off_)
      components[item.first].off = &item.second;

    std::vector<std::pair<const std::string *, Component *>> order;
    for (auto &item : components)
      order.emplace_back(&item.first, &item.second);
    std::stable_sort(order.begin(), order.end(), [](const auto &a, const auto &b) {
      return Bad(*a.second) && !Bad(*b.second);
    });

    std::string out = "{\"schema\":1,\"hen\":" + JsonString(context.hen) +
                      ",\"firmware\":" + JsonString(context.firmware) +
                      ",\"model\":" + JsonString(context.model) +
                      ",\"uptime_s\":" + std::to_string(context.uptime_s) +
                      ",\"hits\":" + std::to_string(hits_) +
                      ",\"misses\":" + std::to_string(misses_) +
                      ",\"overflow\":" + std::to_string(overflow_) +
                      ",\"components\":[";
    bool first_component = true;
    for (auto &item : order) {
      Component &component = *item.second;
      std::sort(component.missing.begin(), component.missing.end(),
                [](const Entry *a, const Entry *b) {
                  if (a->kind != b->kind)
                    return std::string(KindName(a->kind)) < KindName(b->kind);
                  return a->what < b->what;
                });
      out += first_component ? "{" : ",{";
      first_component = false;
      out += "\"name\":" + JsonString(*item.first) +
             ",\"hits\":" + std::to_string(component.hits) +
             ",\"misses\":" + std::to_string(component.misses) +
             ",\"features_off\":[";
      if (component.off)
        for (size_t i = 0; i < component.off->size(); ++i)
          out += (i ? "," : "") + JsonString((*component.off)[i]);
      out += "],\"missing\":[";
      for (size_t i = 0; i < component.missing.size(); ++i) {
        const Entry &entry = *component.missing[i];
        out += i ? ",{" : "{";
        out += "\"kind\":" + JsonString(KindName(entry.kind)) +
               ",\"what\":" + JsonString(entry.what) +
               ",\"misses\":" + std::to_string(entry.misses) +
               ",\"hits\":" + std::to_string(entry.hits) +
               ",\"detail\":" + JsonString(entry.first_detail);
        if (entry.last_detail != entry.first_detail)
          out += ",\"last_detail\":" + JsonString(entry.last_detail);
        out += ",\"first_s\":" + std::to_string(entry.first_miss_ms / 1000) + "}";
      }
      out += "]}";
    }
    return out + "]}\n";
  }

private:
  template <typename C> static bool Bad(const C &component) {
    return component.misses || component.off;
  }

  std::map<std::string, unsigned> component_hits_;
  std::unordered_map<std::string, Entry> entries_;
  std::map<std::string, std::vector<std::string>> off_;
  unsigned hits_ = 0;
  unsigned misses_ = 0;
  unsigned overflow_ = 0;
};

} // namespace X5Guard::Diag::Table
