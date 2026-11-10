/* Copyright (C) 2026 OnionHEN / LightningMods
 *
 * Send app dumps (see dump_upload.hpp): only started by the player, never by
 * itself. For each firmware folder: one "have" question to the relay, then
 * the missing bundles one at a time, gzip'd. */

#include "dump_upload.hpp"

#include "cheats/sync/http_transport_ps5.hpp"
#include "util_platform.h"

#include <onion/distribution.h>
#include <onion/log.h>
#include <onion/notify.h>
#include <onion/version.h>
#include <onion_cjson.hpp>

#include <openssl/sha.h>
#include <zlib.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#ifndef ONION_REPORT_URL
#define ONION_REPORT_URL ""
#endif

namespace {

using namespace onion::dump_upload;
using onion::cheats::sync::HttpRequest;
using onion::cheats::sync::Ps5HttpTransport;
using onion::cheats::sync::SyncStatus;

constexpr const char *kRoot = ONION_DIST_DATA_ROOT "/dumps/rnps";
constexpr const char *kSentPath = ONION_DIST_DATA_ROOT "/dumps/sent.txt";
constexpr const char *kDiagReportPath = ONION_DIST_DATA_ROOT "/x5guard_diag.json";
constexpr size_t kMaxFilesPerRun = 60;
constexpr long kMaxRetryWaitSeconds = 120;

std::atomic<bool> running{false};

std::string read_text(const char *path, size_t max_bytes) {
  char *buffer = nullptr;
  size_t size = 0;
  if (util_file_read_alloc(path, &buffer, &size, max_bytes) != 0 || !buffer)
    return {};
  std::string text(buffer, size);
  std::free(buffer);
  return text;
}

std::string hex(const unsigned char *digest, size_t size) {
  std::string out;
  char pair[3];
  for (size_t i = 0; i < size; i++) {
    std::snprintf(pair, sizeof(pair), "%02x", digest[i]);
    out += pair;
  }
  return out;
}

/* SHA-1 of the file and, when @gz is set, its gzip, in one read. */
bool digest_file(const std::string &path, std::string *sha1, std::string *gz) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return false;
  SHA_CTX sha;
  SHA1_Init(&sha);
  z_stream zs{};
  /* 15 + 16: a gzip wrapper instead of zlib's */
  if (gz && deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8,
                         Z_DEFAULT_STRATEGY) != Z_OK) {
    std::fclose(file);
    return false;
  }
  std::vector<unsigned char> in(64 * 1024), out(64 * 1024);
  bool ok = true;
  int flush = Z_NO_FLUSH;
  do {
    const size_t got = std::fread(in.data(), 1, in.size(), file);
    if (got < in.size()) {
      ok = !std::ferror(file);
      flush = Z_FINISH;
    }
    SHA1_Update(&sha, in.data(), got);
    if (!gz || !ok)
      continue;
    zs.next_in = in.data();
    zs.avail_in = static_cast<uInt>(got);
    do {
      zs.next_out = out.data();
      zs.avail_out = static_cast<uInt>(out.size());
      if (deflate(&zs, flush) == Z_STREAM_ERROR) {
        ok = false;
        break;
      }
      gz->append(reinterpret_cast<char *>(out.data()), out.size() - zs.avail_out);
    } while (zs.avail_out == 0);
  } while (ok && flush != Z_FINISH);
  if (gz)
    deflateEnd(&zs);
  std::fclose(file);
  unsigned char digest[SHA_DIGEST_LENGTH];
  SHA1_Final(digest, &sha);
  *sha1 = hex(digest, sizeof(digest));
  return ok;
}

long long file_size(const std::string &path) {
  struct stat st {};
  return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode)
             ? static_cast<long long>(st.st_size)
             : -1;
}

void remember_sent(const std::string &sha1) {
  FILE *file = std::fopen(kSentPath, "a");
  if (!file)
    return;
  std::fprintf(file, "%s\n", sha1.c_str());
  std::fclose(file);
}

/* One relay call. Retries a 429/503 once per run after its Retry-After. */
struct Relay {
  std::string base, host, model;
  Ps5HttpTransport http;
  bool waited = false;

  /* HTTP status (0 when unreachable) and the reply text */
  long call(const std::string &url, const char *method, const std::string &body,
            const std::vector<std::string> &extra, std::string *reply) {
    for (;;) {
      std::vector<const char *> lines;
      for (const std::string &line : extra)
        lines.push_back(line.c_str());
      lines.push_back("Expect:"); /* no 100-continue wait */
      lines.push_back(nullptr);
      HttpRequest req;
      req.url = url.c_str();
      req.method = method;
      req.content_type = body.empty() ? nullptr : "application/gzip";
      req.accept = "application/json";
      req.user_agent = ONION_DIST_NAME "/" ONIONHEN_VERSION;
      req.host_allow = host.c_str();
      req.body = body.data();
      req.body_len = body.size();
      req.timeout_ms = 120000;
      req.status_min = 200;
      req.status_max = 599; /* the body says why */
      req.max_body_bytes = 2 * 1024 * 1024;
      req.headers = lines.data();
      long status = 0, retry_after = 0;
      req.status_out = &status;
      req.retry_after_out = &retry_after;
      reply->clear();
      const SyncStatus result =
          http.perform(req, [reply](const void *data, size_t size) {
            reply->append(static_cast<const char *>(data), size);
            return SyncStatus::Ok;
          });
      if (result != SyncStatus::Ok)
        return 0;
      if ((status != 429 && status != 503) || waited)
        return status;
      waited = true;
      const long wait = std::min(retry_after > 0 ? retry_after : 30L,
                                 kMaxRetryWaitSeconds);
      LOG_INFO("[DUMPS] relay busy (%ld): trying again in %ld s", status, wait);
      sleep(static_cast<unsigned>(wait));
    }
  }
};

enum class Stop { None, Busy, Full, Failed };

void *run_thread(void *) {
  Relay relay;
  relay.base = RelayBase(ONION_REPORT_URL);
  const char *host = std::strstr(ONION_REPORT_URL, "://");
  relay.host = host ? std::string(host + 3, std::strcspn(host + 3, ":/?#")) : "";
  onion_cjson::Root diag(read_text(kDiagReportPath, 4 * 1024 * 1024));
  relay.model = HeaderValue(onion_cjson::string_item(diag.get(), "model", ""));

  std::set<std::string> sent = ParseSentList(read_text(kSentPath, 1024 * 1024));
  std::vector<std::string> firmwares;
  if (DIR *dir = opendir(kRoot)) {
    while (dirent *entry = readdir(dir))
      if (IsFirmwareName(entry->d_name))
        firmwares.emplace_back(entry->d_name);
    closedir(dir);
  }
  std::sort(firmwares.begin(), firmwares.end());

  int local = 0, uploaded = 0, already = 0;
  size_t tried = 0; /* POSTs this run, new or not */
  std::string complete; /* "11.40, 13.42" */
  bool left_over = false;
  Stop stop = Stop::None;
  for (const std::string &firmware : firmwares) {
    if (stop != Stop::None)
      break;
    const std::string folder = std::string(kRoot) + "/" + firmware;
    std::vector<Entry> entries =
        ParseIndex(read_text((folder + "/index.txt").c_str(), 4 * 1024 * 1024));
    /* only files still there, whole, with a SHA-1 */
    std::vector<Entry> present;
    std::set<std::string> unique;
    for (Entry &entry : entries) {
      const std::string path = folder + "/" + entry.file;
      const long long size = file_size(path);
      if (size < 0 || (entry.size >= 0 && size != entry.size))
        continue;
      if (entry.sha1.empty() && !digest_file(path, &entry.sha1, nullptr))
        continue;
      if (unique.insert(entry.sha1).second)
        present.push_back(entry);
    }
    if (present.empty())
      continue;
    local += static_cast<int>(present.size());
    const std::set<std::string> none;
    if (ToSend(present, none, sent, present.size()).empty()) {
      already += static_cast<int>(present.size());
      continue; /* all confirmed before: no need to ask */
    }

    if (tried >= kMaxFilesPerRun) {
      left_over = true; /* the next press goes on */
      break;
    }
    std::string reply;
    const long status = relay.call(
        relay.base + "/aniketoshen/dumps/have?firmware=" + firmware, "GET", "",
        {}, &reply);
    const Have have = ParseHave(reply);
    if (status == 429 || status == 503) {
      stop = Stop::Busy;
      break;
    }
    if (status != 200 || !have.ok) {
      LOG_WARN("[DUMPS] have %s: status %ld", firmware.c_str(), status);
      stop = Stop::Failed;
      break;
    }
    if (have.complete) {
      already += static_cast<int>(present.size());
      complete += (complete.empty() ? "" : ", ") + firmware;
      continue;
    }
    const size_t room = kMaxFilesPerRun - tried;
    const std::vector<size_t> plan = ToSend(present, have.sha1s, sent, room);
    const size_t wanted = ToSend(present, have.sha1s, sent, present.size()).size();
    already += static_cast<int>(present.size() - wanted);
    left_over = left_over || wanted > plan.size();

    for (size_t index : plan) {
      const Entry &entry = present[index];
      const std::string path = folder + "/" + entry.file;
      std::string sha1, gz;
      if (!digest_file(path, &sha1, &gz) || sha1 != entry.sha1) {
        LOG_WARN("[DUMPS] %s changed or unreadable; skipped", entry.file.c_str());
        continue;
      }
      if (have.max_gz_bytes > 0 &&
          static_cast<long long>(gz.size()) > have.max_gz_bytes) {
        LOG_WARN("[DUMPS] %s: %zu bytes gzip'd, over the relay's %lld",
                 entry.file.c_str(), gz.size(), have.max_gz_bytes);
        continue;
      }
      const std::vector<std::string> headers = {
          "X-Aniketos-Dump: 1",
          "X-Firmware: " + HeaderValue(firmware),
          "X-Model: " + relay.model,
          "X-Hen-Version: " + HeaderValue(ONIONHEN_VERSION),
          "X-App: " + HeaderValue(entry.app),
          "X-Title-Id: " + HeaderValue(entry.title_id),
          "X-App-Version: " + HeaderValue(entry.version),
          "X-Sha1: " + sha1};
      ++tried;
      const long code = relay.call(relay.base + "/aniketoshen/dump", "POST",
                                   gz, headers, &reply);
      const std::string stored = code == 200 ? ParseStored(reply) : "";
      LOG_INFO("[DUMPS] %s/%s: %ld %s", firmware.c_str(), entry.file.c_str(),
               code, stored.c_str());
      if (stored == "new" || stored == "duplicate") {
        remember_sent(sha1);
        sent.insert(sha1);
        if (stored == "new")
          ++uploaded;
        else
          ++already;
        continue;
      }
      if (stored == "complete") {
        complete += (complete.empty() ? "" : ", ") + firmware;
        break;
      }
      if (code == 400)
        continue; /* this file only */
      stop = code == 507                 ? Stop::Full
             : code == 429 || code == 503 ? Stop::Busy
                                          : Stop::Failed;
      break;
    }
  }

  LOG_INFO("[DUMPS] run done: %d local, %d new, %d already there, stop %d",
           local, uploaded, already, static_cast<int>(stop));
  if (uploaded > 0 && (stop != Stop::None || left_over))
    onion_notify(true, "notify.x5guard.dumps.sent_more_fmt", uploaded);
  else if (uploaded > 0)
    onion_notify(true, "notify.x5guard.dumps.sent_fmt", uploaded, already);
  else if (stop == Stop::Busy)
    onion_notify(true, "notify.x5guard.dumps.busy");
  else if (stop == Stop::Full)
    onion_notify(true, "notify.x5guard.dumps.full");
  else if (stop == Stop::Failed)
    onion_notify(true, "notify.x5guard.dumps.failed");
  else if (local == 0)
    onion_notify(true, "notify.x5guard.dumps.none");
  else if (!complete.empty())
    onion_notify(true, "notify.x5guard.dumps.complete_fmt", complete.c_str());
  else
    onion_notify(true, "notify.x5guard.dumps.had_all_fmt", already);
  running = false;
  return nullptr;
}

} // namespace

const char *dump_upload_start() {
  if (!ONION_REPORT_URL[0] || RelayBase(ONION_REPORT_URL).empty())
    return "off";
  if (running.exchange(true))
    return "busy";
  pthread_t thread = nullptr;
  if (pthread_create(&thread, nullptr, run_thread, nullptr) != 0) {
    running = false;
    return "failed";
  }
  pthread_detach(thread);
  return "queued";
}
