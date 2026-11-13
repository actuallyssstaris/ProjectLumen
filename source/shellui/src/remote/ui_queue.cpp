/* UI-thread ops of the remote bridge: queued by the reader thread, run one per
   frame by RemoteBridge::Tick. */
#include "connect_page.hpp"
#include "remote/remote_bridge.hpp"
#include "remote/shellmenu_remote.hpp"
#include "remote/toolbox_remote.hpp"
#include "remote_internal.hpp"
#include "x5guard/diag.hpp"

#include <onion/log.h>

#include <deque>
#include <mutex>

namespace RemoteBridge {
namespace {

struct Job {
  uint32_t link = 0;
  uint32_t id = 0;
  RemoteFn fn = nullptr;
  std::string args;
  uint64_t deadline_ms = 0;
};

struct Queue {
  std::mutex mu;
  std::deque<Job> jobs;
};
Queue queue;
constexpr size_t kMaxJobs = 16;

bool started = false; /* UI thread only */

} // namespace

namespace detail {

bool queue_push(uint32_t link, uint32_t id, RemoteFn fn, std::string args,
                uint64_t deadline_ms) {
  std::lock_guard<std::mutex> lock(queue.mu);
  if (queue.jobs.size() >= kMaxJobs)
    return false;
  queue.jobs.push_back({link, id, fn, std::move(args), deadline_ms});
  return true;
}

void queue_clear() {
  std::lock_guard<std::mutex> lock(queue.mu);
  queue.jobs.clear();
}

} // namespace detail

void Tick() {
  X5Guard::Diag::Scope scope("RemoteBridge");
  if (!started) {
    started = true;
    remote_register("telemetry", detail::telemetry_op, false);
    remote_register("identity", detail::identity_op, true);
    detail::apps_register();
    detail::trophies_register();
    detail::packages_register();
    detail::look_register();
    detail::themes_register(); /* Themes */
    detail::home_tabs_register(); /* Themes r2: layout manager tabs */
    toolbox_remote_register();
    connect_presence_register();
    shellmenu_remote_register();
    if (!detail::start_threads())
      LOG_ERROR("[remote] bridge threads did not start");
  }

  detail::approval_tick();
  detail::look_remote_tick();

  Job job;
  {
    std::unique_lock<std::mutex> lock(queue.mu, std::try_to_lock);
    if (!lock)
      return;
    const uint64_t now = detail::now_ms();
    /* util has already answered the caller with a timeout: never run late */
    while (!queue.jobs.empty() && queue.jobs.front().deadline_ms <= now)
      queue.jobs.pop_front();
    if (queue.jobs.empty())
      return;
    job = std::move(queue.jobs.front());
    queue.jobs.pop_front();
  }

  std::string result, code;
  const bool ok = job.fn(job.args, result, code);
  if (!ok && code == "retry") {
    std::lock_guard<std::mutex> lock(queue.mu);
    queue.jobs.push_front(std::move(job));
    return;
  }
  detail::reply(job.link, job.id, ok, ok ? result : code);
}

} // namespace RemoteBridge
