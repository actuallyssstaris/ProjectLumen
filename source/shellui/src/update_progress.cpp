#include "update_progress.hpp"

#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "progress_auto_return.hpp"
#include "progress_ui3.hpp"
#include "ps5_settings_ui.hpp"
#include "toolbox_i18n.hpp"
#include "toolbox_navigation.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <string>
#include <unistd.h>

namespace {

constexpr std::string_view kCustomElementId = "id_update_progress_custom";
constexpr int kPollIntervalMs = 500;
constexpr int kRecvTimeoutMs = 800;
constexpr int kMaxFailures = 10;

enum class State { Idle, Running, Ok, Error };

struct ProgressState {
  std::mutex mu;
  State state = State::Idle;
  int progress = 0;
  int displayed_progress = 0;
  std::string phase;
  std::string error;
  std::string version;
  std::uint32_t task_id = 0;
  bool task_may_be_running = false;
  bool launcher = false; /* the Aniketos HEN & Y2JB launcher setup, not the HEN update */
  progress_ui3::Panel panel;
  progress_ui3::BoundWidget page;
  std::string applied_title;
  std::string applied_phase;
  std::string applied_percent;
  bool percent_applied = false;
  bool cancel_cleared = false;
  int applied_progress = -1;
  int applied_status = -1;
};

ProgressState g_progress;
std::atomic<std::uint64_t> g_generation{0};

toolbox::ProgressAutoReturn g_auto_return(
    {toolbox::Page::HenUpdateProgress, 800, 2000});

struct PollArgs {
  std::uint64_t generation = 0;
  std::uint32_t task_id = 0;
  bool launcher = false;
};

struct CancelArgs {
  std::uint32_t task_id = 0;
  bool launcher = false;
};

bool current(std::uint64_t generation) {
  return g_generation.load(std::memory_order_acquire) == generation;
}

void release_panel_locked() {
  g_progress.panel.release();
  g_progress.applied_title.clear();
  g_progress.applied_phase.clear();
  g_progress.applied_percent.clear();
  g_progress.percent_applied = false;
  g_progress.cancel_cleared = false;
  g_progress.applied_progress = -1;
  g_progress.applied_status = -1;
}

void reset_locked() {
  release_panel_locked();
  g_progress.state = State::Idle;
  g_progress.progress = 0;
  g_progress.displayed_progress = 0;
  g_progress.phase.clear();
  g_progress.error.clear();
  g_progress.version.clear();
  g_progress.task_id = 0;
  g_progress.task_may_be_running = false;
  g_progress.launcher = false;
  progress_ui3::release_widget(g_progress.page);
  g_auto_return.reset();
}

void advance_locked() {
  if (g_progress.state != State::Running)
    return;
  const int target = std::clamp(g_progress.progress, 0, 100);
  if (g_progress.displayed_progress > target)
    g_progress.displayed_progress = target;
  else if (g_progress.displayed_progress < target)
    ++g_progress.displayed_progress;
}

struct Presentation {
  std::string title;
  std::string phase;
  std::string percent;
  int bar = 0;
  int status = 0;
};

std::string error_text(const std::string &error) {
  const char *key = "hen_update.error.unknown";
  if (error == "network")
    key = "hen_update.error.network";
  else if (error == "protocol")
    key = "hen_update.error.protocol";
  else if (error == "tls")
    key = "hen_update.error.tls";
  else if (error == "clock")
    key = "hen_update.error.clock";
  else if (error == "hash")
    key = "hen_update.error.hash";
  else if (error == "elf")
    key = "hen_update.error.elf";
  else if (error == "signature")
    key = "hen_update.error.signature";
  else if (error == "unsigned")
    key = "hen_update.error.unsigned";
  else if (error == "io")
    key = "hen_update.error.io";
  else if (error == "space")
    key = "hen_update.error.space";
  else if (error == "busy")
    key = "hen_update.error.busy";
  else if (error == "rejected")
    key = "hen_update.error.rejected";
  else if (error == "cancelled")
    key = "hen_update.error.cancelled";
  else if (error == "not_found")
    key = "hen_update.error.not_found";
  else if (error == "launch")
    key = "launcher.error.launch";
  else if (error == "unsupported")
    key = "launcher.unsupported";
  else if (error == "no_youtube")
    key = "launcher.no_youtube";
  return toolbox_i18n::tr(key);
}

Presentation presentation_locked() {
  Presentation view;
  const bool launcher = g_progress.launcher;
  view.title = toolbox_i18n::tr(launcher ? "launcher.progress.title"
                                         : "hen_update.progress.title");
  switch (g_progress.state) {
  case State::Running:
    if (g_progress.phase == "download")
      view.phase = toolbox_i18n::tr(launcher ? "launcher.phase.download"
                                             : "hen_update.phase.download");
    else if (g_progress.phase == "verify")
      view.phase = toolbox_i18n::tr(launcher ? "launcher.phase.verify"
                                             : "hen_update.phase.verify");
    else if (g_progress.phase == "save")
      view.phase = toolbox_i18n::tr(launcher ? "launcher.phase.save"
                                             : "hen_update.phase.save");
    else if (g_progress.phase == "run")
      view.phase = toolbox_i18n::tr("launcher.phase.run");
    else if (g_progress.phase == "check")
      view.phase = toolbox_i18n::tr(launcher ? "launcher.phase.check"
                                             : "hen_update.phase.check");
    else
      view.phase = toolbox_i18n::tr(launcher ? "launcher.phase.start"
                                             : "hen_update.phase.start");
    if (g_progress.progress >= 0) {
      view.bar = g_progress.displayed_progress;
      view.percent = std::to_string(view.bar) + '%';
    } else {
      view.percent = toolbox_i18n::tr("hen_update.progress.waiting");
    }
    return view;
  case State::Ok:
    if (launcher)
      view.phase = toolbox_i18n::tr("launcher.progress.ok");
    else
      view.phase = g_progress.phase == "check"
                       ? toolbox_i18n::tr("hen_update.progress.check_ok")
                       : toolbox_i18n::tr("hen_update.progress.download_ok");
    view.percent = "100%";
    view.bar = 100;
    return view;
  case State::Error:
    view.phase = error_text(g_progress.error);
    view.bar = std::clamp(g_progress.progress, 0, 100);
    view.status = 2;
    return view;
  case State::Idle:
  default:
    view.phase = toolbox_i18n::tr("hen_update.progress.idle");
    return view;
  }
}

void apply_locked() {
  if (!g_progress.panel.valid())
    return;
  advance_locked();
  const Presentation view = presentation_locked();
  if (g_progress.panel.title_label.object &&
      g_progress.applied_title != view.title) {
    if (progress_ui3::set_label_text(g_progress.panel.title_label.object,
                                     view.title))
      g_progress.applied_title = view.title;
  }
  if (g_progress.panel.phase_label.object &&
      g_progress.applied_phase != view.phase) {
    if (progress_ui3::set_label_text(g_progress.panel.phase_label.object,
                                     view.phase))
      g_progress.applied_phase = view.phase;
  }
  if (g_progress.panel.percent_label.object &&
      (!g_progress.percent_applied ||
       g_progress.applied_percent != view.percent)) {
    if (progress_ui3::set_label_text(g_progress.panel.percent_label.object,
                                     view.percent)) {
      g_progress.applied_percent = view.percent;
      g_progress.percent_applied = true;
    }
  }
  if (g_progress.panel.cancel_label.object && !g_progress.cancel_cleared) {
    if (progress_ui3::set_label_text(g_progress.panel.cancel_label.object,
                                     toolbox_i18n::tr("hen_update.progress.cancel_hint")))
      g_progress.cancel_cleared = true;
  }
  const float normalized = static_cast<float>(view.bar) / 100.0f;
  float actual = 0.0f;
  const bool readback = progress_ui3::read_progress_bar_progress(
      g_progress.panel.progress_bar.object, actual);
  const bool differs = !readback || !std::isfinite(actual) ||
                       std::abs(actual - normalized) > 0.001f;
  const bool write = readback ? differs
                              : g_progress.applied_progress != view.bar;
  if (write && progress_ui3::set_progress_bar_progress(
                   g_progress.panel.progress_bar.object, normalized))
    g_progress.applied_progress = view.bar;
  else if (readback && g_progress.applied_progress != view.bar)
    g_progress.applied_progress = view.bar;
  if (g_progress.applied_status != view.status) {
    if (progress_ui3::set_progress_bar_status(
            g_progress.panel.progress_bar.object, view.status))
      g_progress.applied_status = view.status;
  }
}

void *cancel_worker(void *raw) {
  std::unique_ptr<CancelArgs> args(static_cast<CancelArgs *>(raw));
  const std::uint32_t task_id = args ? args->task_id : 0;
  const bool launcher = args && args->launcher;
  std::string reply;
  IPC_Client &ipc = IPC_Client::getInstance(true);
  const bool sent = launcher ? ipc.LauncherCancel(task_id, reply)
                             : ipc.UpdateCancel(task_id, reply);
  if (!sent)
    LOG_ERROR("update_progress: cancel failed task_id=%u", task_id);
  return nullptr;
}

void request_cancel(std::uint32_t task_id, bool launcher) {
  if (task_id == 0)
    return;
  auto *args = new CancelArgs{task_id, launcher};
  pthread_t thread;
  if (pthread_create(&thread, nullptr, cancel_worker, args) != 0) {
    delete args;
    return;
  }
  pthread_detach(thread);
}

void *poll_worker(void *raw) {
  std::unique_ptr<PollArgs> args(static_cast<PollArgs *>(raw));
  const std::uint64_t generation = args ? args->generation : 0;
  const std::uint32_t task_id = args ? args->task_id : 0;
  const bool launcher = args && args->launcher;
  IPC_Client &ipc = IPC_Client::getInstance(true);
  int failures = 0;
  bool terminal = false;
  while (!terminal) {
    usleep(kPollIntervalMs * 1000);
    if (!current(generation))
      return nullptr;
    ipc.set_recv_timeout_ms(kRecvTimeoutMs);
    std::string json;
    const bool answered = launcher ? ipc.LauncherStatus(json)
                                   : ipc.UpdateStatus(json);
    if (!answered) {
      if (++failures >= kMaxFailures) {
        std::lock_guard<std::mutex> lock(g_progress.mu);
        if (current(generation)) {
          g_progress.state = State::Error;
          g_progress.error = "io";
        }
        return nullptr;
      }
      continue;
    }
    if (!current(generation))
      return nullptr;
    onion_cjson::Root root(json);
    if (!root) {
      if (++failures >= kMaxFailures)
        return nullptr;
      continue;
    }
    const char *state = onion_cjson::string_item(root.get(), "state", "idle");
    const int reported_task = onion_cjson::int_item(root.get(), "task_id", 0);
    if (reported_task >= 0 &&
        static_cast<std::uint32_t>(reported_task) != task_id) {
      if (++failures >= kMaxFailures)
        return nullptr;
      continue;
    }
    failures = 0;
    const char *phase = onion_cjson::string_item(root.get(), "phase", "");
    const char *error = onion_cjson::string_item(root.get(), "error", "");
    const char *version = onion_cjson::string_item(root.get(), "version", "");
    const int progress = onion_cjson::int_item(root.get(), "progress", -1);
    {
      std::lock_guard<std::mutex> lock(g_progress.mu);
      if (!current(generation))
        return nullptr;
      const std::string next_phase = phase ? phase : "";
      if (g_progress.phase != next_phase)
        g_progress.displayed_progress = 0;
      g_progress.phase = next_phase;
      g_progress.error = error ? error : "";
      if (version && version[0])
        g_progress.version = version;
      g_progress.progress = progress < 0 ? -1 : std::clamp(progress, 0, 100);
      if (state && std::strcmp(state, "running") == 0) {
        g_progress.state = State::Running;
        g_progress.task_may_be_running = true;
      } else if (state && std::strcmp(state, "ok") == 0) {
        g_progress.state = State::Ok;
        g_progress.progress = 100;
        g_progress.task_may_be_running = false;
        terminal = true;
      } else if (state && std::strcmp(state, "error") == 0) {
        g_progress.state = State::Error;
        g_progress.task_may_be_running = false;
        terminal = true;
      } else {
        g_progress.state = State::Idle;
        g_progress.task_may_be_running = false;
        terminal = true;
      }
    }
  }
  return nullptr;
}

} // namespace

void show_progress(std::uint32_t task_id, bool launcher) {
  if (!shellui_hooks_are_ready()) {
    LOG_ERROR("update_progress: hooks not ready");
    return;
  }
  const std::uint64_t generation =
      g_generation.fetch_add(1, std::memory_order_acq_rel) + 1;
  {
    std::lock_guard<std::mutex> lock(g_progress.mu);
    reset_locked();
    g_progress.state = State::Running;
    g_progress.task_id = task_id;
    g_progress.task_may_be_running = task_id != 0;
    g_progress.launcher = launcher;
    g_progress.phase = launcher ? "start" : "check";
    g_progress.progress = 0;
  }
  if (!toolbox_push_resource("hen_update_progress.xml")) {
    std::lock_guard<std::mutex> lock(g_progress.mu);
    reset_locked();
    return;
  }
  auto *args = new PollArgs{generation, task_id, launcher};
  pthread_t thread;
  if (pthread_create(&thread, nullptr, poll_worker, args) != 0) {
    delete args;
    std::lock_guard<std::mutex> lock(g_progress.mu);
    if (current(generation)) {
      g_progress.state = State::Error;
      g_progress.error = "io";
    }
    return;
  }
  pthread_detach(thread);
}

void update_progress_show(std::uint32_t task_id) {
  show_progress(task_id, false);
}

void update_progress_show_launcher(std::uint32_t task_id) {
  show_progress(task_id, true);
}

void generate_hen_update_progress_xml(std::string &xml_buffer) {
  bool launcher = false;
  {
    std::lock_guard<std::mutex> lock(g_progress.mu);
    launcher = g_progress.launcher;
  }
  ps5ui::Page page("id_hen_update_progress",
                   toolbox_i18n::tr(launcher ? "launcher.progress.title"
                                            : "hen_update.progress.title"));
  page.root_list_size("1340,740")
      .root_restorable(false)
      .user_custom(std::string(kCustomElementId));
  xml_buffer = page.build();
}

void update_progress_attach_panel(std::string_view id, MonoObject *widget) {
  if (id != kCustomElementId || !widget)
    return;
  std::lock_guard<std::mutex> lock(g_progress.mu);
  if (g_progress.panel.attach(widget))
    apply_locked();
}

void update_progress_bind_page(MonoObject *page) {
  if (!page)
    return;
  std::lock_guard<std::mutex> lock(g_progress.mu);
  if (g_progress.page.object == page)
    return;
  progress_ui3::release_widget(g_progress.page);
  (void)progress_ui3::pin_widget(g_progress.page, page, "page");
}

bool update_progress_handle_popping(MonoObject *outgoing) {
  std::uint32_t cancel_task = 0;
  bool cancel_launcher = false;
  {
    std::lock_guard<std::mutex> lock(g_progress.mu);
    if (!outgoing || outgoing != g_progress.page.object)
      return false;
    if (g_progress.task_may_be_running) {
      cancel_task = g_progress.task_id;
      cancel_launcher = g_progress.launcher;
    }
    g_generation.fetch_add(1, std::memory_order_acq_rel);
    reset_locked();
  }
  request_cancel(cancel_task, cancel_launcher);
  return true;
}

void shellui_poll_update_progress(void) {
  toolbox::ProgressOutcome outcome = toolbox::ProgressOutcome::Ongoing;
  {
    std::lock_guard<std::mutex> lock(g_progress.mu);
    apply_locked();
    if (g_progress.state == State::Ok)
      outcome = toolbox::ProgressOutcome::Success;
    else if (g_progress.state == State::Error)
      outcome = toolbox::ProgressOutcome::Failed;
  }
  g_auto_return.poll(outcome);
}
