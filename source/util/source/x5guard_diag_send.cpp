/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "x5guard_diag_send.hpp"

#include <onion/report.h>
#include <onion_cjson.hpp>

#include <cstring>

namespace onion::x5guard_diag {

namespace {

using onion_cjson::item;

std::string Scrub(const std::string &text) {
  /* "[redacted]" can be longer than the value it replaces */
  std::string out(text.size() * 4 + 32, '\0');
  out.resize(onion_report_sanitize(text.data(), text.size(), &out[0],
                                   out.size(), nullptr));
  return out;
}

/* At most @cap bytes, never cut inside a UTF-8 character. */
std::string Clip(std::string text, size_t cap) {
  if (text.size() <= cap)
    return text;
  while (cap > 0 && (static_cast<unsigned char>(text[cap]) & 0xC0) == 0x80)
    --cap;
  text.resize(cap);
  return text;
}

/* Each string scrubbed on its own first: the scrub of the whole text then
   finds little left to change. */
void ScrubStrings(cJSON *node) {
  for (cJSON *child = node ? node->child : nullptr; child; child = child->next)
    if (cJSON_IsString(child) && child->valuestring)
      cJSON_SetValuestring(child, Scrub(child->valuestring).c_str());
    else
      ScrubStrings(child);
}

/* The text as util writes it (scrubbed as a whole), kept only when it still
   parses and fits. */
bool Fit(const cJSON *tree, size_t max_bytes, std::string &out) {
  std::string text = Scrub(onion_cjson::Printed(tree).str());
  if (text.size() > max_bytes || !onion_cjson::Root(text))
    return false;
  out = std::move(text);
  return true;
}

bool Bad(const cJSON *component) {
  return onion_cjson::int_item(component, "misses") > 0 ||
         cJSON_GetArraySize(item(component, "features_off")) > 0;
}

template <typename F> void ForEachEntry(cJSON *components, F f) {
  cJSON *component = nullptr;
  cJSON_ArrayForEach(component, components) {
    cJSON *entry = nullptr;
    cJSON_ArrayForEach(entry, item(component, "missing")) f(entry);
  }
}

/* From the longest missing list, its latest miss (the first ones usually
   cause the rest). False when no list has any left. */
bool DropOneEntry(cJSON *components) {
  cJSON *longest = nullptr;
  cJSON *component = nullptr;
  cJSON_ArrayForEach(component, components) {
    cJSON *missing = item(component, "missing");
    if (cJSON_GetArraySize(missing) > cJSON_GetArraySize(longest))
      longest = missing;
  }
  if (!longest)
    return false;
  int latest = 0, index = 0, latest_s = -1;
  cJSON *entry = nullptr;
  cJSON_ArrayForEach(entry, longest) {
    const int first_s = onion_cjson::int_item(entry, "first_s");
    if (first_s >= latest_s) {
      latest_s = first_s;
      latest = index;
    }
    ++index;
  }
  cJSON_DeleteItemFromArray(longest, latest);
  return true;
}

void SetNumber(cJSON *tree, const char *key, double value) {
  if (cJSON *number = item(tree, key))
    cJSON_SetNumberValue(number, value);
  else
    cJSON_AddNumberToObject(tree, key, value);
}

std::string Summary(const cJSON *full, const cJSON *components) {
  const std::string firmware =
      Clip(onion_cjson::string_item(full, "firmware", ""), 48);
  const std::string model = Clip(onion_cjson::string_item(full, "model", ""), 48);
  const cJSON *misses = item(full, "misses");
  std::string names;
  const cJSON *component = nullptr;
  cJSON_ArrayForEach(component, components) {
    if (Bad(component) && names.size() < 200)
      names += (names.empty() ? "" : ", ") +
               Clip(onion_cjson::string_item(component, "name", "?"), 48);
  }
  std::string out;
  if (!firmware.empty())
    out += "firmware: " + firmware + "\n";
  out += "x5Guard diagnostics: " +
         (cJSON_IsNumber(misses) ? std::to_string(misses->valueint)
                                 : std::string("?")) +
         " lookups missing";
  if (!names.empty())
    out += " in " + names;
  if (!model.empty())
    out += " (" + model + ")";
  return out + ".\n";
}

} // namespace

Sent ForReport(const std::string &full_json, size_t max_bytes) {
  Sent sent;
  onion_cjson::Root full(full_json);
  const cJSON *components = item(full.get(), "components");
  sent.summary = Summary(full.get(), components);
  if (!cJSON_IsArray(components) || sent.summary.size() >= max_bytes)
    return sent;
  const size_t budget = max_bytes - sent.summary.size();

  cJSON *tree = cJSON_CreateObject();
  for (const cJSON *field = full.get()->child; field; field = field->next)
    if (field != components)
      cJSON_AddItemToObject(tree, field->string, cJSON_Duplicate(field, true));
  cJSON_AddNumberToObject(tree, "compact", 1);
  cJSON *bad = cJSON_AddArrayToObject(tree, "components");
  cJSON *ok = cJSON_AddObjectToObject(tree, "ok");
  const cJSON *component = nullptr;
  cJSON_ArrayForEach(component, components) {
    if (Bad(component))
      cJSON_AddItemToArray(bad, cJSON_Duplicate(component, true));
    else
      cJSON_AddNumberToObject(ok, onion_cjson::string_item(component, "name", "?"),
                              onion_cjson::int_item(component, "hits"));
  }
  ScrubStrings(tree);

  bool fits = Fit(tree, budget, sent.json);
  if (!fits) {
    /* the least useful first: names of the components that worked, repeat
       details, then detail text, then targets, then whole components */
    cJSON_AddNumberToObject(tree, "truncated", 1);
    const int ok_count = cJSON_GetArraySize(ok);
    cJSON_DeleteItemFromObjectCaseSensitive(tree, "ok");
    cJSON_AddNumberToObject(tree, "ok_components", ok_count);
    ForEachEntry(bad, [](cJSON *entry) {
      cJSON_DeleteItemFromObjectCaseSensitive(entry, "last_detail");
    });
    fits = Fit(tree, budget, sent.json);
  }
  if (!fits) {
    ForEachEntry(bad, [](cJSON *entry) {
      if (cJSON *detail = item(entry, "detail"); cJSON_IsString(detail))
        cJSON_SetValuestring(detail, Clip(detail->valuestring, 48).c_str());
    });
    fits = Fit(tree, budget, sent.json);
  }
  if (!fits) {
    ForEachEntry(bad, [](cJSON *entry) {
      cJSON_DeleteItemFromObjectCaseSensitive(entry, "detail");
    });
    fits = Fit(tree, budget, sent.json);
  }
  for (int dropped = 1; !fits && DropOneEntry(bad); ++dropped) {
    SetNumber(tree, "dropped_missing", dropped);
    fits = Fit(tree, budget, sent.json);
  }
  for (int dropped = 1; !fits && cJSON_GetArraySize(bad) > 0; ++dropped) {
    cJSON_DeleteItemFromArray(bad, cJSON_GetArraySize(bad) - 1);
    SetNumber(tree, "dropped_components", dropped);
    fits = Fit(tree, budget, sent.json);
  }
  cJSON_Delete(tree);
  return sent;
}

} // namespace onion::x5guard_diag
