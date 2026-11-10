/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "dump_upload.hpp"

#include <onion_cjson.hpp>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace onion::dump_upload {

namespace {

/* value of " key=" up to the next space */
std::string Field(const std::string &line, const char *key, size_t from) {
  const std::string tag = std::string(" ") + key + "=";
  const size_t at = line.find(tag, from);
  if (at == std::string::npos)
    return {};
  const size_t start = at + tag.size();
  return line.substr(start, line.find(' ', start) - start);
}

bool SafeFileName(const std::string &name) {
  if (name.empty() || name.size() > 128 || name[0] == '.')
    return false;
  for (char c : name)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.'))
      return false;
  return true;
}

std::string Lower(std::string text) {
  for (char &c : text)
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  return text;
}

} // namespace

bool IsSha1(const std::string &text) {
  if (text.size() != 40)
    return false;
  for (char c : text)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
  return true;
}

bool ParseIndexLine(const std::string &line, Entry *out) {
  if (!out)
    return false;
  Entry entry;
  /* app="rnps-search (NPXS40015) [uuid]": the app text may hold spaces */
  size_t rest = 0;
  const size_t app_at = line.find(" app=\"");
  if (app_at != std::string::npos) {
    const size_t start = app_at + 6;
    const size_t end = line.find("\" file=", start);
    if (end == std::string::npos)
      return false;
    const std::string app = line.substr(start, end - start);
    entry.app = app.substr(0, std::min(app.find(" ("), app.find(" [")));
    const size_t open = app.find('(');
    const size_t close = app.find(')', open == std::string::npos ? 0 : open);
    if (open != std::string::npos && close == open + 10)
      entry.title_id = app.substr(open + 1, 9);
    rest = end;
  }
  entry.file = Field(line, "file", rest);
  if (!SafeFileName(entry.file))
    return false;
  entry.version = Field(line, "version", rest);
  const std::string sha1 = Lower(Field(line, "sha1", rest));
  entry.sha1 = IsSha1(sha1) ? sha1 : std::string();
  const std::string size = Field(line, "size", rest);
  char *end = nullptr;
  const long long bytes = std::strtoll(size.c_str(), &end, 10);
  entry.size = !size.empty() && end && *end == '\0' && bytes >= 0 ? bytes : -1;
  *out = entry;
  return true;
}

std::vector<Entry> ParseIndex(const std::string &text) {
  std::vector<Entry> entries;
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos)
      end = text.size();
    std::string line = text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    Entry entry;
    if (ParseIndexLine(line, &entry))
      entries.push_back(entry);
    start = end + 1;
  }
  return entries;
}

bool IsFirmwareName(const std::string &name) {
  if (name.empty() || name.size() > 8 || name[0] == '.')
    return false;
  for (char c : name)
    if (!((c >= '0' && c <= '9') || c == '.'))
      return false;
  return true;
}

std::string HeaderValue(const std::string &value) {
  std::string out;
  for (char c : value) {
    if (out.size() >= 120)
      break;
    out += c >= ' ' && c <= '~' ? c : '_';
  }
  while (!out.empty() && out.back() == ' ')
    out.pop_back();
  while (!out.empty() && out.front() == ' ')
    out.erase(0, 1);
  return out.empty() ? "unknown" : out;
}

std::string RelayBase(const std::string &report_url) {
  const size_t scheme = report_url.find("://");
  if (scheme == std::string::npos ||
      (report_url.compare(0, scheme, "https") != 0 &&
       report_url.compare(0, scheme, "http") != 0))
    return {};
  const size_t path = report_url.find('/', scheme + 3);
  if (path == std::string::npos)
    return report_url;
  const size_t ours = report_url.find("/aniketoshen/", path);
  return report_url.substr(0, ours == std::string::npos ? path : ours);
}

std::set<std::string> ParseSentList(const std::string &text) {
  std::set<std::string> sent;
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos)
      end = text.size();
    const std::string line = Lower(text.substr(start, std::min<size_t>(end - start, 40)));
    if (IsSha1(line))
      sent.insert(line);
    start = end + 1;
  }
  return sent;
}

Have ParseHave(const std::string &json) {
  Have have;
  onion_cjson::Root root(json);
  if (!root || !onion_cjson::bool_item(root.get(), "ok"))
    return have;
  have.ok = true;
  have.complete = onion_cjson::bool_item(root.get(), "complete");
  const cJSON *max = onion_cjson::item(root.get(), "max_gz_bytes");
  if (cJSON_IsNumber(max) && max->valuedouble > 0)
    have.max_gz_bytes = static_cast<long long>(max->valuedouble);
  const cJSON *sha1 = nullptr;
  cJSON_ArrayForEach(sha1, onion_cjson::item(root.get(), "have")) {
    if (cJSON_IsString(sha1) && sha1->valuestring) {
      const std::string text = Lower(sha1->valuestring);
      if (IsSha1(text))
        have.sha1s.insert(text);
    }
  }
  return have;
}

std::string ParseStored(const std::string &json) {
  onion_cjson::Root root(json);
  if (!root || !onion_cjson::bool_item(root.get(), "ok"))
    return {};
  const std::string stored = onion_cjson::string_item(root.get(), "stored", "");
  return stored == "new" || stored == "duplicate" || stored == "complete"
             ? stored
             : std::string();
}

std::vector<size_t> ToSend(const std::vector<Entry> &entries,
                           const std::set<std::string> &have,
                           const std::set<std::string> &sent, size_t cap) {
  std::vector<size_t> out;
  std::set<std::string> taken;
  for (size_t i = 0; i < entries.size() && out.size() < cap; i++) {
    const std::string &sha1 = entries[i].sha1;
    if (IsSha1(sha1) && !have.count(sha1) && !sent.count(sha1) &&
        taken.insert(sha1).second)
      out.push_back(i);
  }
  return out;
}

} // namespace onion::dump_upload
