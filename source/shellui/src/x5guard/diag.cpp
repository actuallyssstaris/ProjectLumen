#include "x5guard/diag.hpp"

#include "aniketos_shell/core/console_exports.hpp"
#include "aniketos_shell/hardware/firmware_version.hpp"
#include "x5guard/diag_table.hpp"
#include "x5guard/diag_tick.hpp"
#include "hooked_funcs.hpp"
#include "ipc.hpp"

#include <onion/distribution.h>
#include <onion/log.h>
#include <onion/version.h>

#include <atomic>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <pthread.h>
#include <sys/stat.h>

namespace X5Guard::Diag {

namespace {

constexpr const char *kLogPath = ONION_DIST_USER_DATA_ROOT "/x5guard_diag.log";
constexpr const char *kReportPath =
    ONION_DIST_USER_DATA_ROOT "/x5guard_diag.json";
constexpr long kLogCap = 128 * 1024;
/* What the last report sent on its own held (MissingSignature): the same
   problems are not sent again at every start. */
constexpr const char *kSentPath =
    ONION_DIST_USER_DATA_ROOT "/x5guard_diag.sent";
constexpr int64_t kFirstReportMs = 45 * 1000;
constexpr int64_t kReportEveryMs = 30 * 1000;

int64_t NowMs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return int64_t(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

const int64_t s_loaded_ms = NowMs(); /* base of uptime_s and first_s */

thread_local const char *t_component = nullptr;

std::mutex s_lock; /* the table: notes come from every thread */
Table::Store s_store;
std::atomic<unsigned> s_changes{0}; /* misses and new reasons, for Tick */

std::mutex s_file_lock;   /* the log file, never held with s_lock */
std::mutex s_report_lock; /* one report writer at a time */
std::atomic<bool> s_writing{false};
/* A report with something new missing, waiting to be sent by Tick. */
std::mutex s_send_lock;
std::string s_send_signature;
std::atomic<bool> s_send_due{false};

std::string ReadSent() {
  std::string text;
  if (FILE *file = std::fopen(kSentPath, "r")) {
    char buffer[4096];
    size_t got;
    while ((got = std::fread(buffer, 1, sizeof(buffer), file)) > 0 &&
           text.size() < (64u << 10))
      text.append(buffer, got);
    std::fclose(file);
  }
  return text;
}

void WriteSent(const std::string &signature) {
  if (FILE *file = std::fopen(kSentPath, "w")) {
    std::fwrite(signature.data(), 1, signature.size(), file);
    std::fclose(file);
  }
}

/* Starts over past the cap: a record, not an archive. */
void AppendLog(const std::string &component, const char *kind,
               const std::string &what, const std::string &detail) {
  std::lock_guard<std::mutex> hold(s_file_lock);
  struct stat st {};
  const bool full = stat(kLogPath, &st) == 0 && st.st_size > kLogCap;
  FILE *file = std::fopen(kLogPath, full ? "w" : "a");
  if (!file)
    return;
  char when[32] = "?";
  const time_t now = time(nullptr);
  tm local{};
  if (localtime_r(&now, &local))
    strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &local);
  const int64_t up = NowMs() - s_loaded_ms;
  std::fprintf(file, "%s up=%lld.%03llds %s %s %s \"%s\"\n", when,
               (long long)(up / 1000), (long long)(up % 1000),
               component.c_str(), kind, what.c_str(), detail.c_str());
  std::fclose(file);
}

/* Firmware, model and HEN version: read once, by the first report. */
const Table::Context &ConsoleContext() {
  static const Table::Context context = [] {
    Table::Context out;
    out.hen = ONIONHEN_VERSION;
    OrbisKernelSwVersion firmware{};
    if (AniketosShell::Firmware::Read(firmware))
      out.firmware = AniketosShell::Firmware::Short(firmware);
    char model[128]{};
    if (sceKernelGetHwModelName && sceKernelGetHwModelName(model) == 0) {
      model[sizeof(model) - 1] = '\0';
      out.model = Table::Clean(model, 64);
    }
    return out;
  }();
  return context;
}

void *ReportWorker(void *) {
  if (!WriteReport().empty()) {
    /* something missing that the last report sent did not hold: queued
       for Tick, which asks util to send it like the other reports */
    std::string signature;
    {
      std::lock_guard<std::mutex> hold(s_lock);
      signature = s_store.MissingSignature();
    }
    if (!signature.empty() && signature != ReadSent()) {
      std::lock_guard<std::mutex> hold(s_send_lock);
      s_send_signature = signature;
      s_send_due.store(true);
    }
  }
  s_writing.store(false);
  return nullptr;
}

/* The report sent through util's report pipeline (scrubbed; with
   x5guard_diag_send on, the default, and a relay in this build). Frame
   thread. */
void SendQueued() {
  if (!s_send_due.exchange(false))
    return;
#ifdef ONION_REPORT_URL
  const bool relay = ONION_REPORT_URL[0] != '\0';
#else
  const bool relay = false;
#endif
  if (!relay || !g_settings.x5guard_diag_send)
    return;
  std::string signature;
  {
    std::lock_guard<std::mutex> hold(s_send_lock);
    signature = s_send_signature;
  }
  std::string state;
  const bool sent = IPC_Client::getInstance(true).IPCSendCommand(
      BREW_UTIL_SEND_X5GUARD_DIAG, state);
  LOG_INFO("[X5GUARD:DIAG] report sent on its own: %s",
           sent ? state.c_str() : "util not answering");
  if (sent && state == "queued")
    WriteSent(signature);
}

} // namespace

Scope::Scope(const char *component) : previous_(t_component) {
  t_component = component;
}

Scope::~Scope() { t_component = previous_; }

const char *Component() { return t_component ? t_component : "unscoped"; }

namespace {
thread_local int t_probing = 0;
} // namespace

Probe::Probe() { ++t_probing; }
Probe::~Probe() { --t_probing; }

bool Note(Kind kind, const char *what, bool ok, const std::string &detail,
          const char *component) {
  if (!ok && t_probing > 0)
    return false; /* a first try with a fallback after it */
  const std::string name =
      Table::Clean(component ? component : Component(), Table::kMaxName);
  const std::string target = Table::Clean(what ? what : "");
  const std::string evidence = ok ? std::string() : Table::Clean(detail);
  const int64_t at = NowMs() - s_loaded_ms;
  Table::Outcome outcome;
  {
    std::lock_guard<std::mutex> hold(s_lock);
    outcome = s_store.Note(name, kind, target, ok, evidence, at);
  }
  if (outcome == Table::Outcome::Full)
    LOG_WARN("[X5GUARD:DIAG] table full (%zu targets): new ones only counted",
             Table::kMaxKeys);
  if (ok)
    return true;
  s_changes.fetch_add(1, std::memory_order_relaxed);
  if (outcome == Table::Outcome::FirstMiss) {
    LOG_WARN("[X5GUARD:DIAG] MISS %s %s %s | %s", name.c_str(),
             Table::KindName(kind), target.c_str(), evidence.c_str());
    AppendLog(name, Table::KindName(kind), target, evidence);
  }
  return false;
}

void FeatureOff(const char *component, const std::string &reason) {
  const std::string name =
      Table::Clean(component ? component : Component(), Table::kMaxName);
  const std::string why = Table::Clean(reason);
  Table::Off off;
  {
    std::lock_guard<std::mutex> hold(s_lock);
    off = s_store.FeatureOff(name, why);
  }
  if (off == Table::Off::Known)
    return;
  s_changes.fetch_add(1, std::memory_order_relaxed);
  if (off == Table::Off::First)
    LOG_WARN("[X5GUARD:DIAG] FEATURE OFF %s: %s", name.c_str(), why.c_str());
  AppendLog(name, "FEATURE_OFF", "-", why);
}

std::string WriteReport() {
  std::lock_guard<std::mutex> writing(s_report_lock);
  Table::Store copy;
  {
    std::lock_guard<std::mutex> hold(s_lock);
    copy = s_store;
  }
  Table::Context context = ConsoleContext();
  context.uptime_s = (NowMs() - s_loaded_ms) / 1000;
  const std::string json = copy.ReportJson(context);

  const std::string temp = std::string(kReportPath) + ".tmp";
  FILE *file = std::fopen(temp.c_str(), "w");
  bool written = file && std::fwrite(json.data(), 1, json.size(), file) ==
                             json.size();
  if (file && std::fclose(file) != 0)
    written = false;
  if (!written || std::rename(temp.c_str(), kReportPath) != 0) {
    std::remove(temp.c_str());
    LOG_WARN("[X5GUARD:DIAG] report not written: %s", kReportPath);
    return {};
  }
  const std::string missing = copy.MissingComponents();
  LOG_INFO("[X5GUARD:DIAG] report %s: hen %s fw %s, %u hits, %u misses, "
           "missing in: %s",
           kReportPath, context.hen.c_str(), context.firmware.c_str(),
           copy.Hits(), copy.Misses(),
           missing.empty() ? "none" : missing.c_str());
  return kReportPath;
}

unsigned Hits() {
  std::lock_guard<std::mutex> hold(s_lock);
  return s_store.Hits();
}

unsigned Misses() {
  std::lock_guard<std::mutex> hold(s_lock);
  return s_store.Misses();
}

std::string MissingComponents() {
  std::lock_guard<std::mutex> hold(s_lock);
  return s_store.MissingComponents();
}

void Tick() {
  /* the frame thread only */
  SendQueued();
  static int64_t s_due_ms = 0;
  static bool s_reported = false;
  static unsigned s_reported_changes = 0;
  const unsigned changes = s_changes.load(std::memory_order_relaxed);
  if (s_reported && changes == s_reported_changes)
    return;
  const int64_t now = NowMs();
  if (s_due_ms == 0) {
    s_due_ms = now + kFirstReportMs;
    return;
  }
  if (now < s_due_ms || s_writing.exchange(true))
    return;
  s_reported = true;
  s_reported_changes = changes;
  s_due_ms = now + kReportEveryMs;
  /* the file write stays off the frame */
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, ReportWorker, nullptr) != 0) {
    s_writing.store(false);
    LOG_WARN("[X5GUARD:DIAG] report thread not started");
    return;
  }
  pthread_detach(thread);
}

} // namespace X5Guard::Diag
