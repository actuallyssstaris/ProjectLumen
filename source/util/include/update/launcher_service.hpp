#pragma once

#include <onion/distribution.h>

#include <cstdint>
#include <mutex>
#include <string>

namespace onion::launcher {

inline constexpr const char *kLauncherDir = ONION_DIST_DATA_ROOT "/launcher";
inline constexpr const char *kLauncherTmpDir =
    ONION_DIST_DATA_ROOT "/launcher/tmp";
inline constexpr const char *kLauncherElfPath =
    ONION_DIST_DATA_ROOT "/launcher/AniketosSetup.elf";
inline constexpr const char *kLauncherInstalledPath =
    ONION_DIST_DATA_ROOT "/launcher/installed.txt";
inline constexpr const char *kLauncherVersion = "1.0.7";
inline constexpr const char *kLauncherUrl =
    "https://git.etawen.dev/andriushka.exe/aniketos-setup/releases/download/"
    "v1.0.7/AniketosSetup.elf";
inline constexpr const char *kLauncherSha256 =
    "352cf53d0367ff516727510b277bac6db7c94c76b96fc84490cc6ec6fdbf77dd";
inline constexpr std::uint64_t kLauncherSize = 7612904;

struct Status {
  enum class State { Idle, Running, Ok, Error } state = State::Idle;
  std::uint32_t task_id = 0;
  std::string phase;
  std::string error;
  std::string version;
  std::string installed;
  int progress = -1;
  std::uint64_t size = 0;
  bool youtube = false;
  bool supported = false;
  bool installed_flag = false;
};

class Service {
public:
  enum class StartResult { Started, AlreadyRunning, Rejected };

  static Service &instance();

  StartResult install(std::uint32_t *task_id = nullptr);
  /* Run again: the same job as Install, which fetches the setup again and
     starts it. No firmware/YouTube gate, because it already ran once. */
  StartResult run_again(std::uint32_t *task_id = nullptr);
  bool cancel(std::uint32_t task_id);
  Status status() const;

  void worker_install(std::uint32_t task_id, bool force_download);
  void note_progress(const char *phase, std::uint64_t completed,
                     std::uint64_t total);
  bool cancellation_requested() const;

  Service(const Service &) = delete;
  Service &operator=(const Service &) = delete;

private:
  Service();
  ~Service();

  StartResult start_job(std::uint32_t *task_id, bool force_download);
  void finish(Status::State state, const std::string &error);

  mutable std::mutex mu_;
  Status status_{};
  bool running_ = false;
  bool cancel_requested_ = false;
  std::uint32_t next_task_id_ = 0;
};

bool firmware_supported();
bool youtube_installed();
bool installed_version(std::string *version);

} // namespace onion::launcher
