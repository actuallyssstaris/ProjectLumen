#include "connect/server_internal.hpp"

#include <onion/distribution.h>
#include <onion/log.h>

#include <onion_cjson.hpp>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utility>
#include <vector>

extern "C" {
#include <sha256.h>
}

namespace web {
namespace {

constexpr const char *kDefaultPath = ONION_DIST_DATA_ROOT "/connect/devices.json";
constexpr long long kDaySeconds = 24LL * 60 * 60;
constexpr size_t kSaltBytes = 16;
constexpr size_t kMaxFileSize = 1024 * 1024;

std::string hex_bytes(const unsigned char *data, size_t size) {
  static const char kDigits[] = "0123456789abcdef";
  std::string out(size * 2, '0');
  for (size_t i = 0; i < size; ++i) {
    out[i * 2] = kDigits[data[i] >> 4];
    out[i * 2 + 1] = kDigits[data[i] & 0x0f];
  }
  return out;
}

bool random_bytes(unsigned char *out, size_t size) {
  const int fd = open("/dev/urandom", O_RDONLY);
  if (fd < 0)
    return false;
  size_t got = 0;
  while (got < size) {
    const ssize_t n = read(fd, out + got, size - got);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      break;
    got += static_cast<size_t>(n);
  }
  close(fd);
  return got == size;
}

bool same_secret(const std::string &a, const std::string &b) {
  unsigned diff = static_cast<unsigned>(a.size() ^ b.size());
  for (size_t i = 0; i < a.size(); ++i)
    diff |= static_cast<unsigned char>(a[i]) ^
            static_cast<unsigned char>(i < b.size() ? b[i] : 0);
  return diff == 0;
}

bool hex_text(const std::string &text, size_t size) {
  if (text.size() != size)
    return false;
  for (char c : text)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
  return true;
}

std::string token_hash(const std::string &salt, const std::string &token) {
  const std::string material = salt + token;
  SHA256_CTX ctx;
  uint8_t digest[SHA256_BLOCK_SIZE];
  sha256_init(&ctx);
  sha256_update(&ctx, reinterpret_cast<const uint8_t *>(material.data()),
                material.size());
  sha256_final(&ctx, digest);
  return hex_bytes(digest, sizeof(digest));
}

bool make_folders(const std::string &path) {
  if (path.empty())
    return false;
  std::string current;
  size_t at = 0;
  if (path[0] == '/') {
    current = "/";
    at = 1;
  }
  while (at <= path.size()) {
    const size_t end = path.find('/', at);
    const size_t stop = end == std::string::npos ? path.size() : end;
    if (stop > at) {
      if (!current.empty() && current.back() != '/')
        current.push_back('/');
      current.append(path, at, stop - at);
      if (mkdir(current.c_str(), 0700) != 0 && errno != EEXIST)
        return false;
    }
    if (end == std::string::npos)
      break;
    at = end + 1;
  }
  return true;
}

bool parent_folder(const std::string &path, std::string *out) {
  const size_t slash = path.rfind('/');
  if (slash == std::string::npos || slash == 0)
    return false;
  *out = path.substr(0, slash);
  return true;
}

bool read_file(const std::string &path, std::string *out) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return false;
  out->clear();
  char chunk[4096];
  size_t total = 0;
  while (total < kMaxFileSize) {
    const size_t n = std::fread(chunk, 1, sizeof(chunk), file);
    if (n == 0)
      break;
    out->append(chunk, n);
    total += n;
  }
  const bool failed = std::ferror(file) != 0;
  std::fclose(file);
  return !failed;
}

} // namespace

DeviceTable::DeviceTable() : path_(kDefaultPath) {}

DeviceTable::DeviceTable(std::string path) : path_(std::move(path)) {}

void DeviceTable::set_path_for_tests(const std::string &path) {
  std::lock_guard<std::mutex> lock(mu_);
  path_ = path;
  records_.clear();
  loaded_ = false;
}

void DeviceTable::set_default_days(int days) {
  std::lock_guard<std::mutex> lock(mu_);
  default_days_ = days == 0 || days == 7 || days == 30 || days == 90 ||
                          days == 365
                      ? days
                      : 30;
}

int DeviceTable::default_days() const {
  std::lock_guard<std::mutex> lock(mu_);
  return default_days_;
}

void DeviceTable::ensure_loaded_locked() {
  if (loaded_)
    return;
  loaded_ = true;
  std::string text;
  if (!read_file(path_, &text))
    return;
  onion_cjson::Root root(text);
  if (!root || !cJSON_IsObject(root.get()) ||
      onion_cjson::int_item(root.get(), "version", 0) != 1)
    return;
  const cJSON *items = onion_cjson::item(root.get(), "devices");
  if (!cJSON_IsArray(items))
    return;
  const cJSON *item = nullptr;
  cJSON_ArrayForEach(item, items) {
    if (!cJSON_IsObject(item))
      continue;
    Record record;
    record.id = onion_cjson::string_item(item, "id", "");
    record.hash = onion_cjson::string_item(item, "hash", "");
    record.salt = onion_cjson::string_item(item, "salt", "");
    record.label = onion_cjson::string_item(item, "label", "");
    record.ip = onion_cjson::string_item(item, "ip", "");
    const cJSON *created = onion_cjson::item(item, "created");
    const cJSON *expires = onion_cjson::item(item, "expires");
    if (!cJSON_IsNumber(created) || !cJSON_IsNumber(expires))
      continue;
    record.created = static_cast<long long>(created->valuedouble);
    record.expires = static_cast<long long>(expires->valuedouble);
    if (!hex_text(record.id, 16) || !hex_text(record.hash, 64) ||
        !hex_text(record.salt, 32) || record.created < 0 || record.expires < 0)
      continue;
    records_.push_back(std::move(record));
  }
  prune_locked(static_cast<long long>(time(nullptr)));
  if (!records_.empty())
    LOG_INFO("[connect] %zu paired device(s) loaded", records_.size());
}

void DeviceTable::prune_locked(long long now) {
  records_.erase(
      std::remove_if(records_.begin(), records_.end(),
                     [now](const Record &record) {
                       return record.expires != 0 && record.expires <= now;
                     }),
      records_.end());
  while (records_.size() > kMaxDevices) {
    size_t oldest = 0;
    for (size_t i = 1; i < records_.size(); ++i)
      if (records_[i].created < records_[oldest].created)
        oldest = i;
    records_.erase(records_.begin() + static_cast<std::ptrdiff_t>(oldest));
  }
}

bool DeviceTable::write_locked(long long now) {
  prune_locked(now);
  std::string folder;
  if (!parent_folder(path_, &folder) || !make_folders(folder))
    return false;

  cJSON *root = cJSON_CreateObject();
  if (!root)
    return false;
  cJSON_AddNumberToObject(root, "version", 1);
  cJSON *items = cJSON_AddArrayToObject(root, "devices");
  for (const Record &record : records_) {
    cJSON *item = cJSON_CreateObject();
    if (!item)
      continue;
    cJSON_AddStringToObject(item, "id", record.id.c_str());
    cJSON_AddStringToObject(item, "hash", record.hash.c_str());
    cJSON_AddStringToObject(item, "salt", record.salt.c_str());
    cJSON_AddStringToObject(item, "label", record.label.c_str());
    cJSON_AddStringToObject(item, "ip", record.ip.c_str());
    cJSON_AddNumberToObject(item, "created", static_cast<double>(record.created));
    cJSON_AddNumberToObject(item, "expires", static_cast<double>(record.expires));
    cJSON_AddItemToArray(items, item);
  }
  const std::string text = onion_cjson::print_owned(root);
  const std::string temp = path_ + ".tmp";
  const int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (fd < 0)
    return false;
  size_t written = 0;
  bool ok = true;
  while (written < text.size()) {
    const ssize_t n = write(fd, text.data() + written, text.size() - written);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0) {
      ok = false;
      break;
    }
    written += static_cast<size_t>(n);
  }
  if (ok && fsync(fd) != 0)
    ok = false;
  if (close(fd) != 0)
    ok = false;
  if (!ok || std::rename(temp.c_str(), path_.c_str()) != 0) {
    unlink(temp.c_str());
    LOG_WARN("[connect] paired devices not saved (%s)", path_.c_str());
    return false;
  }
  return true;
}

bool DeviceTable::pair(const std::string &label, const std::string &ip,
                       long long now, std::string *token, std::string *id,
                       long long *expires) {
  std::lock_guard<std::mutex> lock(mu_);
  ensure_loaded_locked();
  prune_locked(now);
  const std::vector<Record> previous = records_;

  unsigned char raw_token[kTokenBytes];
  unsigned char raw_salt[kSaltBytes];
  if (!random_bytes(raw_token, sizeof(raw_token)) ||
      !random_bytes(raw_salt, sizeof(raw_salt))) {
    records_ = previous;
    return false;
  }
  const std::string made_token =
      hex_bytes(raw_token, sizeof(raw_token));
  const std::string made_salt = hex_bytes(raw_salt, sizeof(raw_salt));
  Record record;
  record.id = made_token.substr(0, 16);
  record.salt = made_salt;
  record.hash = token_hash(made_salt, made_token);
  record.label = label;
  record.ip = ip;
  record.created = now;
  record.expires = default_days_ > 0 ? now + kDaySeconds * default_days_ : 0;

  if (records_.size() >= kMaxDevices) {
    size_t oldest = 0;
    for (size_t i = 1; i < records_.size(); ++i)
      if (records_[i].created < records_[oldest].created)
        oldest = i;
    records_.erase(records_.begin() + static_cast<std::ptrdiff_t>(oldest));
  }
  records_.push_back(record);
  if (!write_locked(now)) {
    records_ = previous;
    return false;
  }
  LOG_INFO("[connect] paired device %.16s (%s)", record.id.c_str(),
           record.label.c_str());
  if (token)
    *token = made_token;
  if (id)
    *id = record.id;
  if (expires)
    *expires = record.expires;
  return true;
}

bool DeviceTable::lookup(const std::string &token, long long now,
                         Device *out) {
  if (!hex_text(token, kTokenLength))
    return false;
  std::lock_guard<std::mutex> lock(mu_);
  ensure_loaded_locked();
  const std::string id = token.substr(0, 16);
  for (Record &record : records_) {
    if (record.id != id)
      continue;
    if (record.expires != 0 && record.expires <= now)
      return false;
    if (!same_secret(record.hash, token_hash(record.salt, token)))
      return false;
    record.last_seen = now;
    if (out) {
      out->id = record.id;
      out->label = record.label;
      out->ip = record.ip;
      out->created = record.created;
      out->expires = record.expires;
      out->last_seen = now;
    }
    return true;
  }
  return false;
}

bool DeviceTable::revoke(const std::string &id, bool *write_failed) {
  if (write_failed)
    *write_failed = false;
  std::lock_guard<std::mutex> lock(mu_);
  ensure_loaded_locked();
  for (auto it = records_.begin(); it != records_.end(); ++it) {
    if (it->id != id)
      continue;
    Record removed = *it;
    records_.erase(it);
    if (!write_locked(static_cast<long long>(time(nullptr)))) {
      records_.push_back(std::move(removed));
      if (write_failed)
        *write_failed = true;
      return false;
    }
    LOG_INFO("[connect] paired device %s revoked", id.c_str());
    return true;
  }
  return false;
}

void DeviceTable::revoke_all() {
  std::lock_guard<std::mutex> lock(mu_);
  ensure_loaded_locked();
  const bool had = !records_.empty();
  records_.clear();
  if (unlink(path_.c_str()) != 0 && errno != ENOENT)
    write_locked(static_cast<long long>(time(nullptr)));
  unlink((path_ + ".tmp").c_str());
  if (had)
    LOG_INFO("[connect] all paired devices revoked");
}

std::vector<DeviceTable::Device> DeviceTable::list(long long now) {
  std::lock_guard<std::mutex> lock(mu_);
  ensure_loaded_locked();
  std::vector<Device> out;
  for (const Record &record : records_) {
    if (record.expires != 0 && record.expires <= now)
      continue;
    out.push_back({record.id, record.label, record.ip, record.created,
                   record.expires, record.last_seen});
  }
  std::sort(out.begin(), out.end(),
            [](const Device &a, const Device &b) { return a.created < b.created; });
  return out;
}

size_t DeviceTable::count(long long now) {
  std::lock_guard<std::mutex> lock(mu_);
  ensure_loaded_locked();
  size_t total = 0;
  for (const Record &record : records_)
    if (record.expires == 0 || record.expires > now)
      ++total;
  return total;
}

size_t DeviceTable::online_count(long long now) {
  std::lock_guard<std::mutex> lock(mu_);
  ensure_loaded_locked();
  size_t total = 0;
  for (const Record &record : records_)
    if ((record.expires == 0 || record.expires > now) && record.last_seen > 0 &&
        now - record.last_seen <= kOnlineSec)
      ++total;
  return total;
}

DeviceTable &devices() {
  static DeviceTable table;
  return table;
}

void set_device_cookie(Response &res, const std::string &token,
                       long long max_age) {
  res.headers.emplace_back(
      "Set-Cookie",
      "akd=" + token + "; Path=/; HttpOnly; SameSite=Strict; Max-Age=" +
          std::to_string(max_age));
}

void clear_device_cookie(Response &res) {
  res.headers.emplace_back(
      "Set-Cookie", "akd=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
}

} // namespace web
