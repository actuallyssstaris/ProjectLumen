#include "update/launcher_service.hpp"

#include "cheats/sync/http_transport_ps5.hpp"

#include "common_utils.h"
#include "util_platform.h"

#include <onion/fs.h>
#include <onion/log.h>
#include <onion/notify.h>
#include <onion/update_manifest.hpp>
#include <onion/update_store.hpp>

extern "C" {
#include <sha256.h>
}

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

namespace onion::launcher {
namespace {

using onion::update::read_text_limited;
using onion::update::sync_directory;
using onion::update::write_all_bytes;
using onion::update::write_text_atomic;

std::string status_error(onion::cheats::sync::SyncStatus status) {
  using onion::cheats::sync::SyncStatus;
  switch (status) {
  case SyncStatus::Ok:
    return {};
  case SyncStatus::Network:
  case SyncStatus::Unavailable:
    return "network";
  case SyncStatus::Io:
    return "io";
  case SyncStatus::Protocol:
    return "protocol";
  case SyncStatus::NoSpace:
    return "space";
  case SyncStatus::Busy:
    return "busy";
  case SyncStatus::Rejected:
    return "rejected";
  case SyncStatus::Tls:
    return "tls";
  case SyncStatus::Clock:
    return "clock";
  case SyncStatus::Cancelled:
    return "cancelled";
  case SyncStatus::NotFound:
    return "not_found";
  }
  return "network";
}

std::string hex_digest(const std::uint8_t *digest) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out(64, '0');
  for (std::size_t i = 0; i < 32; ++i) {
    out[i * 2] = kHex[digest[i] >> 4];
    out[i * 2 + 1] = kHex[digest[i] & 0x0f];
  }
  return out;
}

bool valid_elf(const std::uint8_t *header, std::size_t size) {
  if (!header || size < 20 || header[0] != 0x7f || header[1] != 'E' ||
      header[2] != 'L' || header[3] != 'F' || header[4] != 2 || header[5] != 1)
    return false;
  return header[18] == 0x3e && header[19] == 0x00;
}

bool cancel_thunk(void *user) {
  auto *service = static_cast<Service *>(user);
  return service && service->cancellation_requested();
}

struct WorkerArg {
  Service *service = nullptr;
  std::uint32_t task_id = 0;
  bool force_download = false;
};

void *worker_thunk(void *raw) {
  std::unique_ptr<WorkerArg> arg(static_cast<WorkerArg *>(raw));
  if (arg)
    arg->service->worker_install(arg->task_id, arg->force_download);
  return nullptr;
}

bool file_sha256(const char *path, std::string *digest) {
  const int fd = open(path, O_RDONLY);
  if (fd < 0)
    return false;
  SHA256_CTX sha{};
  sha256_init(&sha);
  /* On the heap: inlined into worker_install it made a 66 KB frame, more than
     the worker thread's default stack, and the first call crashed onion_util. */
  std::vector<std::uint8_t> buffer(64 * 1024);
  bool ok = true;
  for (;;) {
    const ssize_t n = read(fd, buffer.data(), buffer.size());
    if (n < 0) {
      ok = false;
      break;
    }
    if (n == 0)
      break;
    sha256_update(&sha, buffer.data(), static_cast<std::size_t>(n));
  }
  close(fd);
  if (!ok)
    return false;
  std::uint8_t raw[32] = {};
  sha256_final(&sha, raw);
  *digest = hex_digest(raw);
  return true;
}

bool installed_matches() {
  std::string digest;
  return if_exists(kLauncherElfPath) &&
         file_sha256(kLauncherElfPath, &digest) &&
         digest == kLauncherSha256;
}

void download_file(Service *service, std::uint32_t task_id, bool *ok,
                   std::string *error) {
  using onion::cheats::sync::HttpRequest;
  using onion::cheats::sync::Ps5HttpTransport;
  using onion::cheats::sync::SyncStatus;
  (void)task_id;
  *ok = false;
  std::string pattern = std::string(kLauncherTmpDir) + "/AniketosSetup.elf.part.XXXXXX";
  std::vector<char> buffer(pattern.begin(), pattern.end());
  buffer.push_back('\0');
  const int fd = mkstemp(buffer.data());
  if (fd < 0) {
    *error = "io";
    return;
  }
  const std::string temp_path(buffer.data());
  SHA256_CTX sha{};
  sha256_init(&sha);
  std::array<std::uint8_t, 20> header{};
  std::size_t header_size = 0;
  std::uint64_t received = 0;
  bool write_failed = false;

  struct ProgressJob {
    Service *service = nullptr;
  } job{service};

  HttpRequest request;
  request.url = kLauncherUrl;
  request.timeout_ms = 180000;
  request.max_body_bytes = static_cast<std::size_t>(kLauncherSize);
  request.host_allow = "git.etawen.dev";
  request.follow_redirects = false;
  request.should_cancel = cancel_thunk;
  request.cancel_user = service;
  request.on_progress = +[](std::size_t bytes, std::size_t, void *user) {
    auto *current = static_cast<ProgressJob *>(user);
    /* The size is known exactly; the transport's total can be 0 (no length
       header), which kept the bar at 0%. */
    if (current && current->service)
      current->service->note_progress("download", bytes, kLauncherSize);
  };
  request.progress_user = &job;

  service->note_progress("download", 0, kLauncherSize);
  Ps5HttpTransport transport;
  const SyncStatus status = transport.perform(
      request, [&](const void *data, std::size_t size) {
        if (write_failed || service->cancellation_requested())
          return SyncStatus::Cancelled;
        const auto *bytes = static_cast<const std::uint8_t *>(data);
        if (received + size > kLauncherSize)
          return SyncStatus::Protocol;
        if (header_size < header.size()) {
          const std::size_t take =
              std::min<std::size_t>(header.size() - header_size, size);
          std::memcpy(header.data() + header_size, bytes, take);
          header_size += take;
        }
        sha256_update(&sha, bytes, size);
        received += size;
        if (!write_all_bytes(fd, reinterpret_cast<const char *>(bytes), size)) {
          write_failed = true;
          return SyncStatus::Io;
        }
        return SyncStatus::Ok;
      });

  if (write_failed || status == SyncStatus::Io) {
    close(fd);
    unlink(temp_path.c_str());
    *error = "io";
    return;
  }
  if (status != SyncStatus::Ok) {
    close(fd);
    unlink(temp_path.c_str());
    *error = status_error(status);
    return;
  }
  if (service->cancellation_requested()) {
    close(fd);
    unlink(temp_path.c_str());
    *error = "cancelled";
    return;
  }
  if (received != kLauncherSize) {
    close(fd);
    unlink(temp_path.c_str());
    *error = "protocol";
    return;
  }
  const bool synced = fsync(fd) == 0;
  const bool closed = close(fd) == 0;
  if (!synced || !closed) {
    unlink(temp_path.c_str());
    *error = "io";
    return;
  }
  service->note_progress("verify", received, received);
  std::uint8_t digest[32] = {};
  sha256_final(&sha, digest);
  if (hex_digest(digest) != kLauncherSha256) {
    unlink(temp_path.c_str());
    *error = "hash";
    return;
  }
  if (header_size < header.size() ||
      !valid_elf(header.data(), header_size)) {
    unlink(temp_path.c_str());
    *error = "elf";
    return;
  }
  service->note_progress("save", received, received);
  if (chmod(temp_path.c_str(), 0644) != 0 ||
      rename(temp_path.c_str(), kLauncherElfPath) != 0) {
    unlink(temp_path.c_str());
    *error = "io";
    return;
  }
  sync_directory(kLauncherDir);
  *ok = true;
}

} // namespace

bool firmware_supported() {
  const std::uint32_t fw = util_system_fw_major();
  return fw >= 0x0403u && fw <= 0x1360u;
}

bool youtube_installed() {
  static const char *const kTitles[] = {"PPSA01650", "PPSA01651",
                                        "PPSA01652"};
  /* The same appmeta roots util_platform uses for a game's version: YouTube
     can sit in the system appmeta, the external one or the user one. */
  static const char *const kDirs[] = {
      "/system_data/priv/appmeta/%s",
      "/system_data/priv/appmeta/external/%s",
      "/user/appmeta/%s",
      "/user/appmeta/external/%s",
      "/user/app/%s",
  };
  static const char *const kFiles[] = {
      "/system_data/priv/appmeta/%s/param.json",
      "/system_data/priv/appmeta/external/%s/param.json",
      "/system_ex/app/%s/sce_sys/param.json",
      "/user/appmeta/%s/param.json",
      "/user/app/%s/sce_sys/param.json",
      "/system_data/priv/appmeta/%s/param.sfo",
      "/system_data/priv/appmeta/external/%s/param.sfo",
      "/user/appmeta/%s/param.sfo",
  };
  char path[192];
  for (const char *title : kTitles) {
    for (const char *pattern : kDirs) {
      std::snprintf(path, sizeof(path), pattern, title);
      if (if_exists(path))
        return true;
    }
    for (const char *pattern : kFiles) {
      std::snprintf(path, sizeof(path), pattern, title);
      if (if_exists(path))
        return true;
    }
  }
  return false;
}

bool installed_version(std::string *version) {
  if (!version)
    return false;
  std::string text;
  if (!read_text_limited(kLauncherInstalledPath, &text, 64) || text.empty())
    return false;
  while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
    text.pop_back();
  *version = std::move(text);
  return !version->empty();
}

Service &Service::instance() {
  static Service service;
  return service;
}

Service::Service() = default;
Service::~Service() = default;

Service::StartResult Service::install(std::uint32_t *task_id) {
  std::string installed;
  const bool already_installed = installed_version(&installed);
  const bool supported = firmware_supported();
  const bool youtube = youtube_installed();
  /* Once it was installed, Run again must work even if the appmeta probe or
     the firmware string no longer matches: the setup itself is already on the
     PS5 and running it again is what the row promises. A first install still
     needs both. */
  if (!already_installed && (!supported || !youtube)) {
    std::lock_guard<std::mutex> lock(mu_);
    status_.state = Status::State::Error;
    status_.error = supported ? "no_youtube" : "unsupported";
    status_.supported = supported;
    status_.youtube = youtube;
    return StartResult::Rejected;
  }
  /* Run again is the same job as Install: fetch the setup again (the release
     can have changed since the last run) and start it. */
  return start_job(task_id, /*force_download=*/already_installed);
}

Service::StartResult Service::run_again(std::uint32_t *task_id) {
  return install(task_id);
}

Service::StartResult Service::start_job(std::uint32_t *task_id,
                                        bool force_download) {
  /* Probe before taking the lock: these are file and firmware queries, and the
     status poll runs every second on the same object. */
  const bool supported = firmware_supported();
  const bool youtube = youtube_installed();
  std::string installed;
  const bool installed_flag = installed_version(&installed);
  (void)mkdir_tree(kLauncherDir);
  (void)mkdir_tree(kLauncherTmpDir);
  std::lock_guard<std::mutex> lock(mu_);
  if (running_) {
    if (task_id)
      *task_id = status_.task_id;
    return StartResult::AlreadyRunning;
  }
  if (next_task_id_ >= 0x7fffffffu)
    next_task_id_ = 1;
  else
    ++next_task_id_;
  running_ = true;
  cancel_requested_ = false;
  status_ = {};
  status_.state = Status::State::Running;
  status_.task_id = next_task_id_;
  status_.phase = "start";
  status_.progress = 0;
  status_.version = kLauncherVersion;
  status_.size = kLauncherSize;
  status_.supported = supported;
  status_.youtube = youtube;
  status_.installed = std::move(installed);
  status_.installed_flag = installed_flag;
  if (task_id)
    *task_id = next_task_id_;
  auto *arg = new WorkerArg{this, next_task_id_, force_download};
  pthread_t thread;
  if (pthread_create(&thread, nullptr, worker_thunk, arg) != 0) {
    delete arg;
    running_ = false;
    status_.state = Status::State::Error;
    status_.error = "busy";
    return StartResult::Rejected;
  }
  pthread_detach(thread);
  return StartResult::Started;
}

bool Service::cancel(std::uint32_t task_id) {
  std::lock_guard<std::mutex> lock(mu_);
  if (!running_ || cancel_requested_ || task_id == 0 ||
      task_id != status_.task_id)
    return false;
  cancel_requested_ = true;
  status_.phase = "cancel";
  status_.progress = -1;
  return true;
}

Status Service::status() const {
  Status out;
  {
    /* Copy under the lock only; the probes below are file/firmware queries
       and must never hold it, or a status poll can stall a running job. */
    std::lock_guard<std::mutex> lock(mu_);
    out = status_;
  }
  out.supported = firmware_supported();
  out.youtube = youtube_installed();
  out.installed_flag = installed_version(&out.installed);
  return out;
}

void Service::note_progress(const char *phase, std::uint64_t completed,
                            std::uint64_t total) {
  std::lock_guard<std::mutex> lock(mu_);
  status_.phase = phase ? phase : "";
  if (total == 0) {
    status_.progress = 0;
    return;
  }
  const std::uint64_t percent = completed * 100u / total;
  status_.progress = static_cast<int>(std::min<std::uint64_t>(percent, 100));
}

bool Service::cancellation_requested() const {
  std::lock_guard<std::mutex> lock(mu_);
  return cancel_requested_;
}

void Service::finish(Status::State state, const std::string &error) {
  std::lock_guard<std::mutex> lock(mu_);
  running_ = false;
  cancel_requested_ = false;
  status_.state = state;
  status_.error = error;
  if (state == Status::State::Ok)
    status_.progress = 100;
}

void Service::worker_install(std::uint32_t task_id, bool force_download) {
  LOG_INFO("launcher: job %u started (download=%s)", task_id,
           force_download ? "always" : "if needed");
  if (!mkdir_tree(kLauncherDir) || !mkdir_tree(kLauncherTmpDir)) {
    finish(Status::State::Error, "io");
    return;
  }
  note_progress("check", 0, 0);
  if (cancellation_requested()) {
    finish(Status::State::Error, "cancelled");
    return;
  }
  if (force_download || !installed_matches()) {
    LOG_INFO("launcher: fetching the setup");
    bool ok = false;
    std::string error;
    download_file(this, task_id, &ok, &error);
    if (!ok) {
      LOG_WARN("launcher: setup download failed (%s)", error.c_str());
      finish(Status::State::Error, error);
      return;
    }
  }
  note_progress("run", kLauncherSize, kLauncherSize);
  /* The caller still has to receive its reply (ShellUI's IPC waits for it, the
     web sheet for the HTTP response) before the setup restarts AniketosHEN
     underneath this process. */
  usleep(400 * 1000);
  if (cancellation_requested()) {
    finish(Status::State::Error, "cancelled");
    return;
  }
  LOG_INFO("launcher: starting %s", kLauncherElfPath);
  if (!load_payload_with_key(kLauncherElfPath, "launcher")) {
    LOG_WARN("launcher: the setup did not start");
    finish(Status::State::Error, "launch");
    return;
  }
  (void)write_text_atomic(kLauncherInstalledPath, kLauncherVersion);
  {
    std::lock_guard<std::mutex> lock(mu_);
    status_.installed = kLauncherVersion;
    status_.installed_flag = true;
  }
  onion_notify(true, "notify.launcher.installed", kLauncherVersion);
  finish(Status::State::Ok, {});
}

} // namespace onion::launcher
