#pragma once

#include <cstdint>
#include <mutex>
#include <string>

namespace onion::update {

struct Status {
  enum class State { Idle, Running, Ok, Error } state = State::Idle;
  std::uint32_t task_id = 0;
  std::string phase;
  std::string error;
  std::string version;
  std::string installed;
  std::string summary;
  std::string channel;
  int progress = -1;
  std::uint64_t size = 0;
  long long checked_at = 0;
  bool newer = false;
  bool downloaded = false;
};

class Service {
public:
  enum class StartResult { Started, AlreadyRunning, Rejected };

  static Service &instance();

  StartResult check(const std::string &channel, bool notify,
                    std::uint32_t *task_id = nullptr);
  StartResult download(const std::string &channel,
                       std::uint32_t *task_id = nullptr);
  bool cancel(std::uint32_t task_id);
  Status status() const;

  void worker_check(std::string channel, bool notify, std::uint32_t task_id);
  void worker_download(std::string channel, std::uint32_t task_id);
  void note_progress(const char *phase, std::uint64_t completed,
                     std::uint64_t total);
  bool cancellation_requested() const;

  Service(const Service &) = delete;
  Service &operator=(const Service &) = delete;

private:
  Service();
  ~Service();

  enum class JobKind { Check, Download };
  StartResult start(JobKind kind, std::string channel, bool notify,
                    std::uint32_t *task_id);
  void finish(Status::State state, const std::string &error);

  mutable std::mutex mu_;
  Status status_{};
  bool running_ = false;
  bool cancel_requested_ = false;
  std::uint32_t next_task_id_ = 0;
};

// At util start: drops a staged build that is older than this one or has no
// signature (0.04t), and announces the first start of a handed-over build.
void reconcile_staged_update();
// Once this start reached "running": the handed-over build's attempt is done.
void finish_update_attempt();
// reconcile_staged_update(), then the boot check thread.
void start_boot_check();

} // namespace onion::update
