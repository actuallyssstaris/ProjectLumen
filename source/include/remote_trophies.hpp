#pragma once

/* Remote control API, trophies (/api/v1/trophies): the pure parts, shared by
 * util (request checks, icon decode) and ShellUI (trophies_remote.cpp) and
 * host-tested in util/tests/test_remote_trophies.cpp. */

#include "onion_cjson.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace remote_trophies {

/* At most this many trophy ids in one unlock or lock request. */
constexpr size_t kMaxIds = 512;
/* Trophy ids are small (PS4 sets hold at most 128). */
constexpr int kMaxTrophyId = 4095;

/* A trophy set's NP communication id: NPWR + 5 digits + _ + 2 digits. The
   only form a set id from the web may take. */
inline bool valid_set_id(std::string_view id) {
  if (id.size() != 12 || id.compare(0, 4, "NPWR") != 0 || id[9] != '_')
    return false;
  for (size_t i = 4; i < 12; ++i)
    if (i != 9 && !(id[i] >= '0' && id[i] <= '9'))
      return false;
  return true;
}

/* An unlock or lock body: either {"all": true} or {"ids": [n, ...]} with 1 to
   kMaxIds distinct ids in 0..kMaxTrophyId (sorted in *ids). False: @error says
   what is wrong (for the 400 message). */
inline bool parse_unlock(const cJSON *body, bool *all, std::vector<int> *ids,
                         std::string *error) {
  const cJSON *all_item = cJSON_GetObjectItemCaseSensitive(body, "all");
  const cJSON *ids_item = cJSON_GetObjectItemCaseSensitive(body, "ids");
  *all = cJSON_IsTrue(all_item);
  ids->clear();
  if (*all == (ids_item != nullptr)) {
    *error = "Send {\"all\": true} or {\"ids\": [trophy ids]}.";
    return false;
  }
  if (*all)
    return true;
  const int count = cJSON_IsArray(ids_item) ? cJSON_GetArraySize(ids_item) : 0;
  if (count < 1 || static_cast<size_t>(count) > kMaxIds) {
    *error = "ids must list 1 to 512 trophy ids.";
    return false;
  }
  std::set<int> seen;
  for (const cJSON *n = ids_item->child; n; n = n->next) {
    const double v = cJSON_IsNumber(n) ? n->valuedouble : -1;
    if (v < 0 || v > kMaxTrophyId || v != static_cast<int>(v) ||
        !seen.insert(static_cast<int>(v)).second) {
      *error = "ids must be distinct whole numbers from 0 to 4095.";
      return false;
    }
  }
  ids->assign(seen.begin(), seen.end());
  return true;
}

/* The order a web job works through @ids: the platinum last when unlocking
   (the others usually bring it), first when locking (so the record never
   holds a platinum without the trophies it stands for). Otherwise kept. */
template <class IsPlatinum>
inline void job_order(bool lock, std::vector<int> *ids, IsPlatinum is_platinum) {
  std::stable_partition(ids->begin(), ids->end(),
                        [&](int id) { return static_cast<bool>(is_platinum(id)) == lock; });
}

/* SceRtcTick (microseconds since 0001-01-01) as Unix seconds; 0 for no time. */
inline long long unix_time(uint64_t tick) {
  constexpr uint64_t kEpoch = 62135596800ull * 1000000ull;
  return tick > kEpoch ? static_cast<long long>((tick - kEpoch) / 1000000ull) : 0;
}

/* SceNpTrophyGrade (same on PS4 and PS5). */
inline const char *grade_name(int grade) {
  switch (grade) {
  case 1: return "platinum";
  case 2: return "gold";
  case 3: return "silver";
  case 4: return "bronze";
  default: return "unknown";
  }
}

inline std::string base64(const uint8_t *data, size_t size) {
  static const char kAlphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((size + 2) / 3 * 4);
  for (size_t i = 0; i < size; i += 3) {
    const uint32_t n = static_cast<uint32_t>(data[i]) << 16 |
                       (i + 1 < size ? data[i + 1] << 8 : 0) |
                       (i + 2 < size ? data[i + 2] : 0);
    out += kAlphabet[n >> 18 & 63];
    out += kAlphabet[n >> 12 & 63];
    out += i + 1 < size ? kAlphabet[n >> 6 & 63] : '=';
    out += i + 2 < size ? kAlphabet[n & 63] : '=';
  }
  return out;
}

/* A PNG file starts with these 8 bytes. */
inline bool is_png(const std::string &data) {
  return data.size() > 8 && data.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0;
}

} // namespace remote_trophies
