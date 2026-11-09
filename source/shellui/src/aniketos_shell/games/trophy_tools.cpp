#include "aniketos_shell/games/trophy_tools.hpp"

#include "aniketos_shell/rn_scripts/js_string.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "hooked_funcs.hpp"
#include "remote_trophies.hpp"
#include "toolbox_i18n.hpp"
#include "x5guard/diag.hpp"

#include <onion/log.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <ps5/kernel.h>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace TrophyTools {
namespace {

using toolbox_i18n::tr;

struct CommId { /* SceNpCommunicationId: "NPWR12345", the _00 in num */
  char data[9];
  char term;
  uint8_t num;
  char dummy;
};
static_assert(sizeof(CommId) == 12, "SceNpCommunicationId");

struct NpTitleId { /* SceNpTitleId: "PPSA01234_00" */
  char id[13];
  uint8_t padding[3];
};

struct Title1Id { /* SceNpTrophyTitleId (PS4 trophies) */
  char id[33];
};

struct DebugParam { /* SceNpTrophy(2)DebugUnlockParam / LockParam */
  int32_t op;       /* 1 the whole title, 2 a group, 3 one trophy */
  int32_t id;       /* the trophy or group */
};
constexpr int32_t kOpTitle = 1;
constexpr int32_t kOpTrophy = 3;

struct Progress {
  int32_t type;
  uint64_t value;
};

struct Game2Details { /* SceNpTrophy2SystemGameDetails */
  uint32_t groups, trophies, platinum, gold, silver, bronze;
  uint32_t platforms;
  char title[128];
};

struct Trophy2Details { /* SceNpTrophy2SystemTrophyDetails */
  int32_t trophy_id, grade, group_id;
  bool hidden, has_reward, has_background;
  uint8_t reserved;
  Progress target;
  char name[128];
  char description[1024];
  char reward[128];
};
static_assert(offsetof(Trophy2Details, name) == 32, "trophy2 details");

struct Title1Details { /* SceNpTrophySystemWrapTitleDetails */
  Title1Id id;
  char name[128];
  char description[1024];
  char icon[128];
  uint32_t platforms, groups;
  int32_t trophies, platinum, gold, silver, bronze;
  bool has_group;
};

struct Trophy1Details { /* SceNpTrophySystemWrapTrophyDetails */
  int32_t trophy_id, group_id;
  char name[128];
  char description[1024];
  char icon[128];
  int32_t grade;
  bool hidden;
};

/* Layouts below: ShellUI's own declarations (Sce.Vsh.Np.Trophy2.dll and
   Sce.Vsh.Np.Trophy.dll), the same from 5.50 on. Ticks: SceRtcTick. */
struct Num2 { /* SceNpTrophy2NumInfo */
  uint32_t platinum, gold, silver, bronze;
};

struct Title2Mini { /* SceNpTrophy2SystemTitleDataMini */
  CommId comm;
  Num2 unlocked;
  uint64_t updated, updated_uc;
};
static_assert(sizeof(Title2Mini) == 48, "trophy2 title data mini");

struct Trophy2Data { /* SceNpTrophy2SystemTrophyData */
  int32_t trophy_id;
  uint32_t unlock_attr;
  uint8_t reserved[4];
  uint64_t unlocked_at, unlocked_at_uc, progressed_at, progressed_at_uc;
  bool unlocked, visible;
  Progress progress;
};
static_assert(offsetof(Trophy2Data, unlocked) == 48 && sizeof(Trophy2Data) == 72,
              "trophy2 data");

struct Title1Mini { /* SceNpTrophySystemWrapTitleDataMini */
  Title1Id id;
  int32_t platinum, gold, silver, bronze;
  uint64_t updated, updated_uc;
};
static_assert(sizeof(Title1Mini) == 72, "trophy1 title data mini");

struct Trophy1Data { /* SceNpTrophySystemWrapTrophyData */
  int32_t trophy_id;
  bool unlocked;
  uint64_t unlocked_at;
  bool visible;
};
static_assert(sizeof(Trophy1Data) == 24, "trophy1 data");

struct Api {
  bool ready = false;
  int (*create_handle)(int *) = nullptr;
  int (*destroy_handle)(int) = nullptr;
  int (*create_context)(int *, int, const void *, uint64_t) = nullptr;
  int (*destroy_context)(int) = nullptr;
  /* PS5: (handle, title, offset, ids, in capacity / out count) */
  int (*titles_by_np_title)(int, const NpTitleId *, uint64_t, void *,
                            uint64_t *) = nullptr;
  /* PS4: (handle, title, offset, ids, capacity, out count) */
  int (*titles_by_np_title1)(int, const NpTitleId *, uint64_t, void *,
                             uint64_t, uint64_t *) = nullptr;
  int (*title_details)(int, int, void *) = nullptr;
  int (*trophy_details)(int, int, int, void *) = nullptr;
  /* PS5: (handle, context, param); PS4 also reports the platinum it changed */
  int (*unlock2)(int, int, const DebugParam *) = nullptr;
  int (*lock2)(int, int, const DebugParam *) = nullptr;
  int (*unlock1)(int, int, const DebugParam *, int32_t *) = nullptr;
  int (*lock1)(int, int, const DebugParam *, int32_t *) = nullptr;
  /* the web remote's, optional: the menus work without them */
  int (*played2)(int, int, uint64_t, Title2Mini *, uint64_t *) = nullptr;
  int (*played1)(int, int, uint64_t, Title1Mini *, uint64_t,
                 uint64_t *) = nullptr;
  int (*trophy_data)(int, int, int, void *) = nullptr;
  int (*title_icon_uri)(const CommId *, char *, size_t) = nullptr;     /* PS5 */
  int (*trophy_icon_uri)(const CommId *, int, char *, size_t) = nullptr; /* PS5 */
  /* PS5: a system handle; PS4: an "Int" handle (int_create) */
  int (*icon_by_uri)(int, const char *, void *, uint64_t, size_t *) = nullptr;
  int (*int_create)(int *) = nullptr;  /* PS4 */
  int (*int_destroy)(int) = nullptr;   /* PS4 */
};
Api s_ps5, s_ps4;

/* 1 when found; every name is looked up, so each missing one is logged. */
template <typename F>
int find(uint32_t module, const char *name, F *function) {
  const intptr_t address = kernel_dynlib_dlsym(-1, module, name);
  *function = address > 0 ? reinterpret_cast<F>(address) : nullptr;
  if (!*function)
    LOG_WARN("[TROPHY] %s not found", name);
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Symbol, name, *function != nullptr);
  return *function != nullptr ? 1 : 0;
}

void resolve_once() {
  X5Guard::Diag::Scope scope("TrophyTools");
  uint32_t module = 0;
  if (kernel_dynlib_handle(getpid(), "libSceNpTrophy2.sprx", &module) == 0) {
    Api &a = s_ps5;
    const int found =
        find(module, "sceNpTrophy2SystemCreateHandle", &a.create_handle) &
        find(module, "sceNpTrophy2SystemDestroyHandle", &a.destroy_handle) &
        find(module, "sceNpTrophy2SystemCreateContext", &a.create_context) &
        find(module, "sceNpTrophy2SystemDestroyContext", &a.destroy_context) &
        find(module, "sceNpTrophy2SystemListTitlesByNpTitleId",
             &a.titles_by_np_title) &
        find(module, "sceNpTrophy2SystemGetTrophyTitleDetails",
             &a.title_details) &
        find(module, "sceNpTrophy2SystemGetTrophyDetails", &a.trophy_details) &
        find(module, "sceNpTrophy2SystemDebugUnlockTrophy", &a.unlock2) &
        find(module, "sceNpTrophy2SystemDebugLockTrophy", &a.lock2);
    a.ready = found != 0;
    find(module, "sceNpTrophy2SystemListPlayedTitles", &a.played2);
    find(module, "sceNpTrophy2SystemGetTrophyData", &a.trophy_data);
    find(module, "sceNpTrophy2SystemBuildTitleIconUri", &a.title_icon_uri);
    find(module, "sceNpTrophy2SystemBuildTrophyIconUri", &a.trophy_icon_uri);
    find(module, "sceNpTrophy2SystemGetTrpIconByUri", &a.icon_by_uri);
  }
  module = 0;
  if (kernel_dynlib_handle(getpid(), "libSceNpTrophy.sprx", &module) == 0) {
    Api &a = s_ps4;
    const int found =
        find(module, "sceNpTrophySystemCreateHandle", &a.create_handle) &
        find(module, "sceNpTrophySystemDestroyHandle", &a.destroy_handle) &
        find(module, "sceNpTrophySystemCreateContext", &a.create_context) &
        find(module, "sceNpTrophySystemDestroyContext", &a.destroy_context) &
        find(module, "sceNpTrophySystemWrapGetTrophyTitleIdsByNpTitleId",
             &a.titles_by_np_title1) &
        find(module, "sceNpTrophySystemWrapGetTitleDetails", &a.title_details) &
        find(module, "sceNpTrophySystemWrapGetTrophyDetails",
             &a.trophy_details) &
        find(module, "sceNpTrophySystemWrapDebugUnlockTrophy", &a.unlock1) &
        find(module, "sceNpTrophySystemWrapDebugLockTrophy", &a.lock1);
    a.ready = found != 0;
    find(module, "sceNpTrophySystemWrapGetPlayedTrophyTitles", &a.played1);
    find(module, "sceNpTrophySystemWrapGetTrophyData", &a.trophy_data);
    find(module, "sceNpTrophyIntCreateHandle", &a.int_create);
    find(module, "sceNpTrophyIntDestroyHandle", &a.int_destroy);
    find(module, "sceNpTrophyIntGetTrpIconByUri", &a.icon_by_uri);
  }
  LOG_INFO("[TROPHY] calls ps5=%d ps4=%d", s_ps5.ready ? 1 : 0,
           s_ps4.ready ? 1 : 0);
  if (!s_ps5.ready && !s_ps4.ready)
    X5Guard::Diag::FeatureOff("TrophyTools",
                              "no complete libSceNpTrophy2/libSceNpTrophy "
                              "system call set");
}

/* The menus' worker and the web remote's reader thread both get here. */
void resolve() {
  static pthread_once_t once = PTHREAD_ONCE_INIT;
  pthread_once(&once, resolve_once);
}

/* A trophy set: PS5 ("trophy2") or PS4 ("trophy1"), by its NPWR id. */
struct Set {
  bool ps5 = true;
  std::string id; /* NPWR12345_00 */
};

/* NPWR12345_00 as the PS5 calls take it. */
CommId comm_of(const std::string &id) {
  CommId comm{};
  std::memcpy(comm.data, id.data(), std::min<size_t>(9, id.size()));
  const size_t cut = id.find('_');
  comm.num = cut == std::string::npos
                 ? 0
                 : static_cast<uint8_t>(std::atoi(id.c_str() + cut + 1));
  return comm;
}

std::string comm_text(const CommId &comm) {
  char text[16];
  std::snprintf(text, sizeof(text), "%.9s_%02u", comm.data,
                static_cast<unsigned>(comm.num));
  return text;
}

int foreground_user() {
  int user = -1;
  sceUserServiceGetForegroundUser(&user);
  return user;
}

/* A handle and a context for `set`, given back when it goes. */
class Session {
public:
  Session(const Set &set, int user) : api_(set.ps5 ? s_ps5 : s_ps4) {
    if (!api_.ready) {
      error_ = -1;
      return;
    }
    error_ = api_.create_handle(&handle_);
    if (error_ != 0) {
      handle_ = -1;
      return;
    }
    if (set.ps5) {
      const CommId comm = comm_of(set.id);
      error_ = api_.create_context(&context_, user, &comm, 0);
    } else {
      Title1Id title{};
      std::snprintf(title.id, sizeof(title.id), "%s", set.id.c_str());
      error_ = api_.create_context(&context_, user, &title, 0);
    }
    open_ = error_ == 0;
  }
  ~Session() {
    if (open_)
      api_.destroy_context(context_);
    if (handle_ >= 0)
      api_.destroy_handle(handle_);
  }
  Session(const Session &) = delete;
  Session &operator=(const Session &) = delete;
  bool ok() const { return open_; }
  const Api &api() const { return api_; }
  int error() const { return error_; }
  int handle() const { return handle_; }
  int context() const { return context_; }

private:
  const Api &api_;
  int handle_ = -1;
  int context_ = -1;
  int error_ = 0;
  bool open_ = false;
};

/* Big enough for either platform's details; the worker is the only user. */
union DetailsBuffer {
  Game2Details game2;
  Title1Details title1;
  Trophy2Details trophy2;
  Trophy1Details trophy1;
};
DetailsBuffer s_details;

template <size_t N> std::string fixed_text(const char (&text)[N]) {
  return std::string(text, strnlen(text, N));
}

/* The set's name and trophy count; empty when they cannot be read. */
std::string set_name(const Set &set, const Session &session, int *count) {
  std::memset(&s_details, 0, sizeof(s_details));
  if (session.api().title_details(session.handle(), session.context(),
                                  &s_details) != 0)
    return {};
  if (set.ps5) {
    *count = static_cast<int>(s_details.game2.trophies);
    return fixed_text(s_details.game2.title);
  }
  *count = s_details.title1.trophies;
  return fixed_text(s_details.title1.name);
}

std::string trophy_name(const Set &set, const Session &session, int trophy) {
  std::memset(&s_details, 0, sizeof(s_details));
  if (session.api().trophy_details(session.handle(), session.context(), trophy,
                                   &s_details) == 0)
    return set.ps5 ? fixed_text(s_details.trophy2.name)
                   : fixed_text(s_details.trophy1.name);
  return "#" + std::to_string(trophy);
}

/* Unlocks (or locks) one trophy, or the whole set when `trophy` < 0. */
int change(const Set &set, const Session &session, bool unlock, int trophy) {
  const DebugParam param{trophy < 0 ? kOpTitle : kOpTrophy,
                         trophy < 0 ? 0 : trophy};
  if (set.ps5)
    return unlock ? s_ps5.unlock2(session.handle(), session.context(), &param)
                  : s_ps5.lock2(session.handle(), session.context(), &param);
  int32_t platinum = -1;
  return unlock ? s_ps4.unlock1(session.handle(), session.context(), &param,
                                &platinum)
                : s_ps4.lock1(session.handle(), session.context(), &param,
                              &platinum);
}

/* The trophy sets of a game, from its title id (CUSA12345, PPSA01234). */
std::vector<Set> sets_of(const std::string &title_id) {
  std::vector<Set> sets;
  NpTitleId np{};
  std::snprintf(np.id, sizeof(np.id), "%.9s_00", title_id.c_str());
  for (const bool ps5 : {true, false}) {
    const Api &api = ps5 ? s_ps5 : s_ps4;
    if (!api.ready)
      continue;
    int handle = -1;
    if (api.create_handle(&handle) != 0)
      continue;
    uint64_t count = 8;
    if (ps5) {
      CommId ids[16] = {};
      if (api.titles_by_np_title(handle, &np, 0, ids, &count) == 0)
        for (uint64_t i = 0; i < count && i < 8; ++i)
          sets.push_back({true, comm_text(ids[i])});
    } else {
      Title1Id ids[16] = {};
      if (api.titles_by_np_title1(handle, &np, 0, ids, 8, &count) == 0)
        for (uint64_t i = 0; i < count && i < 8; ++i)
          sets.push_back({false, fixed_text(ids[i].id)});
    }
    api.destroy_handle(handle);
  }
  LOG_INFO("[TROPHY] %s: %zu trophy set(s)", np.id, sets.size());
  return sets;
}

enum class Job { Change, PrepareAll, Remote };

struct Work {
  Job job = Job::Change;
  bool unlock = true;
  std::vector<Set> sets;
  int user = -1;
  int trophy = -1;       /* < 0: the whole set */
  std::string title_id;  /* PrepareAll */
  /* Remote: the web's unlock (or lock) of sets.front() (trophies empty: all
     of it) */
  uint32_t remote_job = 0;
  std::vector<int> trophies;
  UnlockListener listener = nullptr;
  std::string name;
};

/* What the UI thread shows once the work is done. */
struct Outcome {
  std::string key;      /* the notification, or empty */
  std::string text;     /* its %s */
  int error = 0;        /* the failure notification's code */
  bool confirm = false; /* PrepareAll: ask before unlocking `work` */
  Work work;
  int count = 0;
};

pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t s_wake = PTHREAD_COND_INITIALIZER;
std::deque<Work> s_work;
std::deque<Outcome> s_outcomes;
bool s_thread_started = false;

void post(Outcome outcome) {
  pthread_mutex_lock(&s_lock);
  s_outcomes.push_back(std::move(outcome));
  pthread_mutex_unlock(&s_lock);
}

Outcome notice(const char *key, const std::string &text, int error = 0) {
  Outcome outcome;
  outcome.key = key;
  outcome.text = text;
  outcome.error = error;
  return outcome;
}

void run_remote(const Work &work);

void run(const Work &work) {
  resolve();
  if (work.job == Job::Remote) {
    run_remote(work);
    return;
  }
  const int user = work.user > 0 ? work.user : foreground_user();
  if (work.job == Job::PrepareAll) {
    Outcome outcome;
    outcome.work.unlock = true;
    outcome.work.user = user;
    outcome.work.sets = sets_of(work.title_id);
    if (outcome.work.sets.empty()) {
      post(notice("notify.trophy.not_found", work.title_id));
      return;
    }
    std::string name;
    {
      Session session(outcome.work.sets.front(), user);
      if (session.ok())
        name = set_name(outcome.work.sets.front(), session, &outcome.count);
    }
    outcome.text = name.empty() ? work.title_id : name;
    outcome.confirm = true;
    post(std::move(outcome));
    return;
  }
  for (const Set &set : work.sets) {
    Session session(set, user);
    if (!session.ok()) {
      LOG_WARN("[TROPHY] %s: no context (0x%x)", set.id.c_str(),
               static_cast<unsigned>(session.error()));
      post(notice("notify.trophy.failed", set.id, session.error()));
      continue;
    }
    int count = 0;
    const std::string name = work.trophy < 0
                                 ? set_name(set, session, &count)
                                 : trophy_name(set, session, work.trophy);
    const int result = change(set, session, work.unlock, work.trophy);
    LOG_INFO("[TROPHY] %s %s %s trophy=%d user=0x%x -> 0x%x",
             work.unlock ? "unlock" : "lock", set.ps5 ? "ps5" : "ps4",
             set.id.c_str(), work.trophy, static_cast<unsigned>(user),
             static_cast<unsigned>(result));
    const std::string shown = name.empty() ? set.id : name;
    if (result != 0) {
      post(notice("notify.trophy.failed", shown, result));
      continue;
    }
    post(notice(work.trophy < 0 ? (work.unlock ? "notify.trophy.unlocked_all"
                                               : "notify.trophy.locked_all")
                                : (work.unlock ? "notify.trophy.unlocked"
                                               : "notify.trophy.locked"),
                shown));
  }
}

void *worker(void *) {
  for (;;) {
    pthread_mutex_lock(&s_lock);
    while (s_work.empty())
      pthread_cond_wait(&s_wake, &s_lock);
    Work work = std::move(s_work.front());
    s_work.pop_front();
    pthread_mutex_unlock(&s_lock);
    run(work);
  }
}

void queue(Work work) {
  pthread_mutex_lock(&s_lock);
  if (!s_thread_started) {
    pthread_t thread{};
    s_thread_started = pthread_create(&thread, nullptr, worker, nullptr) == 0;
    if (s_thread_started)
      pthread_detach(thread);
  }
  s_work.push_back(std::move(work));
  pthread_cond_signal(&s_wake);
  pthread_mutex_unlock(&s_lock);
}

/* ---- the web remote ------------------------------------------------- */

constexpr uint64_t kPage = 32;          /* played sets per call */
constexpr size_t kMaxSets = 2000;
constexpr int kMaxTrophies = 4096;
constexpr size_t kMaxIcon = 512 * 1024; /* its base64 fits a bridge frame */

/* The user's played sets, name and totals not filled yet; with `only`, just
   that one. False: neither platform can list them. */
bool list_played(int user, const std::string *only, std::vector<SetInfo> *out) {
  bool any = false;
  for (const bool ps5 : {true, false}) {
    const Api &api = ps5 ? s_ps5 : s_ps4;
    int handle = -1;
    if (!api.ready || (ps5 ? !api.played2 : !api.played1) ||
        api.create_handle(&handle) != 0)
      continue;
    any = true;
    std::vector<Title2Mini> page2(ps5 ? kPage * 2 : 0);
    std::vector<Title1Mini> page1(ps5 ? 0 : kPage * 2);
    for (uint64_t offset = 0; out->size() < kMaxSets;) {
      uint64_t count = ps5 ? kPage : 0;
      const int result =
          ps5 ? api.played2(handle, user, offset, page2.data(), &count)
              : api.played1(handle, user, offset, page1.data(), kPage, &count);
      if (result != 0) {
        LOG_WARN("[TROPHY] %s played list: 0x%x", ps5 ? "ps5" : "ps4",
                 static_cast<unsigned>(result));
        break;
      }
      count = std::min(count, kPage);
      for (uint64_t i = 0; i < count; ++i) {
        SetInfo set;
        set.ps5 = ps5;
        if (ps5) {
          const Title2Mini &m = page2[i];
          set.id = comm_text(m.comm);
          set.earned = {static_cast<int>(m.unlocked.platinum),
                        static_cast<int>(m.unlocked.gold),
                        static_cast<int>(m.unlocked.silver),
                        static_cast<int>(m.unlocked.bronze)};
          set.updated = m.updated;
        } else {
          const Title1Mini &m = page1[i];
          set.id = fixed_text(m.id.id);
          set.earned = {m.platinum, m.gold, m.silver, m.bronze};
          set.updated = m.updated;
        }
        if (only && set.id != *only)
          continue;
        out->push_back(std::move(set));
        if (only) {
          api.destroy_handle(handle);
          return true;
        }
      }
      if (count < kPage)
        break;
      offset += count;
    }
    api.destroy_handle(handle);
  }
  return any;
}

/* Name, totals and trophy count of an open set. */
bool read_title(const Set &set, const Session &session, SetInfo *info,
                int *count) {
  DetailsBuffer d;
  std::memset(&d, 0, sizeof(d));
  if (session.api().title_details(session.handle(), session.context(), &d) != 0)
    return false;
  if (set.ps5) {
    const Game2Details &g = d.game2;
    info->name = fixed_text(g.title);
    info->total = {static_cast<int>(g.platinum), static_cast<int>(g.gold),
                   static_cast<int>(g.silver), static_cast<int>(g.bronze)};
    *count = static_cast<int>(g.trophies);
  } else {
    const Title1Details &t = d.title1;
    info->name = fixed_text(t.name);
    info->total = {t.platinum, t.gold, t.silver, t.bronze};
    *count = t.trophies;
  }
  return true;
}

bool read_trophy(const Set &set, const Session &session, int id,
                 TrophyInfo *t) {
  DetailsBuffer d;
  std::memset(&d, 0, sizeof(d));
  const Api &api = session.api();
  if (api.trophy_details(session.handle(), session.context(), id, &d) != 0)
    return false;
  t->id = id;
  if (set.ps5) {
    t->grade = d.trophy2.grade;
    t->group = d.trophy2.group_id;
    t->hidden = d.trophy2.hidden;
    t->name = fixed_text(d.trophy2.name);
    t->description = fixed_text(d.trophy2.description);
  } else {
    t->grade = d.trophy1.grade;
    t->group = d.trophy1.group_id;
    t->hidden = d.trophy1.hidden;
    t->name = fixed_text(d.trophy1.name);
    t->description = fixed_text(d.trophy1.description);
  }
  if (!api.trophy_data)
    return true;
  if (set.ps5) {
    Trophy2Data data{};
    if (api.trophy_data(session.handle(), session.context(), id, &data) == 0) {
      t->unlocked = data.unlocked;
      t->unlocked_at = data.unlocked_at;
    }
  } else {
    Trophy1Data data{};
    if (api.trophy_data(session.handle(), session.context(), id, &data) == 0) {
      t->unlocked = data.unlocked;
      t->unlocked_at = data.unlocked_at;
    }
  }
  return true;
}

/* Set names and totals never change: read once per set. */
struct Named {
  std::string name;
  Counts total;
  int count = 0;
};
pthread_mutex_t s_named_lock = PTHREAD_MUTEX_INITIALIZER;
std::map<std::string, Named> s_named; /* "5NPWR12345_00" / "4..." */

std::string named_key(bool ps5, const std::string &id) {
  return (ps5 ? "5" : "4") + id;
}

void name_set(SetInfo *set, int user) {
  const std::string key = named_key(set->ps5, set->id);
  pthread_mutex_lock(&s_named_lock);
  const auto it = s_named.find(key);
  const bool known = it != s_named.end();
  if (known) {
    set->name = it->second.name;
    set->total = it->second.total;
  }
  pthread_mutex_unlock(&s_named_lock);
  if (known)
    return;
  Session session({set->ps5, set->id}, user);
  int count = 0;
  if (!session.ok() || !read_title({set->ps5, set->id}, session, set, &count))
    return;
  pthread_mutex_lock(&s_named_lock);
  s_named[key] = {set->name, set->total, count};
  pthread_mutex_unlock(&s_named_lock);
}

Status remote_user(int *user) {
  resolve();
  if (!s_ps5.ready && !s_ps4.ready)
    return Status::Unsupported;
  *user = foreground_user();
  return *user > 0 ? Status::Ok : Status::NoUser;
}

/* A set the user has played, named. */
Status find_set(const std::string &id, int user, SetInfo *set) {
  std::vector<SetInfo> found;
  if (!list_played(user, &id, &found))
    return Status::Unsupported;
  if (found.empty())
    return Status::NotFound;
  *set = std::move(found.front());
  name_set(set, user);
  return Status::Ok;
}

void run_remote(const Work &work) {
  const Set &set = work.sets.front();
  SetInfo info;
  info.id = set.id;
  info.ps5 = set.ps5;
  info.name = work.name;
  const std::string shown = work.name.empty() ? set.id : work.name;
  const size_t total = work.trophies.empty() ? 1 : work.trophies.size();
  std::vector<UnlockResult> results;
  Session session(set, work.user);
  if (!session.ok()) {
    results.push_back({-1, session.error() != 0 ? session.error() : -1, false});
    post(notice("notify.trophy.failed", shown, results.back().error));
  } else if (work.trophies.empty()) {
    const int result = change(set, session, work.unlock, -1);
    results.push_back({-1, result, false});
    post(result != 0 ? notice("notify.trophy.failed", shown, result)
                     : notice(work.unlock ? "notify.trophy.unlocked_all"
                                          : "notify.trophy.locked_all",
                              shown));
  } else {
    std::vector<int> order = work.trophies;
    remote_trophies::job_order(!work.unlock, &order, [&](int id) {
      TrophyInfo t;
      return read_trophy(set, session, id, &t) && t.grade == 1;
    });
    int changed = 0, failure = 0;
    for (const int id : order) {
      UnlockResult result;
      result.trophy = id;
      TrophyInfo t;
      /* read again: the platinum may have come or gone with the others */
      if (read_trophy(set, session, id, &t) && t.unlocked == work.unlock)
        result.already = true;
      else
        result.error = change(set, session, work.unlock, id);
      changed += result.error == 0 && !result.already ? 1 : 0;
      failure = failure != 0 ? failure : result.error;
      results.push_back(result);
      if (results.size() < total)
        work.listener(work.remote_job, info, results, total, false);
    }
    if (changed > 0)
      post(notice(work.unlock ? "notify.trophy.unlocked_web"
                              : "notify.trophy.locked_web",
                  shown + " (" + std::to_string(changed) + ")"));
    if (failure != 0)
      post(notice("notify.trophy.failed", shown, failure));
  }
  LOG_INFO("[TROPHY] web job %u: %s %s %s, %zu of %zu done",
           static_cast<unsigned>(work.remote_job),
           work.unlock ? "unlock" : "lock", set.ps5 ? "ps5" : "ps4",
           set.id.c_str(), results.size(), total);
  work.listener(work.remote_job, info, results, total, true);
}

/* Every trophy of an open set: what was earned by grade and the newest. */
bool read_progress(const Set &set, int user, TitleProgress *p) {
  *p = {};
  p->set.id = set.id;
  p->set.ps5 = set.ps5;
  Session session(set, user);
  int count = 0;
  if (!session.ok() || !read_title(set, session, &p->set, &count))
    return false;
  Counts &earned = p->set.earned;
  for (int i = 0; i < count && i < kMaxTrophies; ++i) {
    TrophyInfo t;
    if (!read_trophy(set, session, i, &t) || !t.unlocked)
      continue;
    switch (t.grade) {
    case 1: ++earned.platinum; break;
    case 2: ++earned.gold; break;
    case 3: ++earned.silver; break;
    default: ++earned.bronze; break;
    }
    if (p->last_name.empty() || t.unlocked_at >= p->last_at) {
      p->last_at = t.unlocked_at;
      p->last_name = t.name;
    }
  }
  return true;
}

/* ReadProgress's memory of the last title asked for. */
struct ProgressCache {
  std::string title_id;
  int user = -1;
  bool has_set = false;
  Set set;
  bool read = false;
  Counts listed;          /* the played list's counts at the last read */
  uint64_t listed_at = 0; /* and its last change */
  TitleProgress progress;
};
pthread_mutex_t s_progress_lock = PTHREAD_MUTEX_INITIALIZER;
ProgressCache s_progress;

bool s_confirm_open = false;
Work s_confirm_work;

void show(const Outcome &outcome) {
  if (outcome.confirm) {
    if (s_confirm_open)
      return; /* one at a time */
    SystemDialogs::AlertOptions options;
    options.title = tr("trophy.confirm.unlock_all");
    options.message = outcome.text + "\n" + tr("trophy.confirm.count") + " " +
                      std::to_string(outcome.count) + "\n\n" +
                      tr("trophy.confirm.sync_note");
    options.positive = tr("trophy.confirm.unlock");
    options.negative = tr("trophy.confirm.cancel");
    std::string failure;
    if (SystemDialogs::ShowAlert(options, &failure)) {
      s_confirm_open = true;
      s_confirm_work = outcome.work;
    } else {
      LOG_WARN("[TROPHY] confirmation not shown: %s", failure.c_str());
    }
    return;
  }
  if (outcome.error != 0)
    notify(outcome.key.c_str(), outcome.text.c_str(),
           static_cast<unsigned>(outcome.error));
  else
    notify(outcome.key.c_str(), outcome.text.c_str());
}

} // namespace

void Tick() {
  if (s_confirm_open) {
    int button = -1;
    if (SystemDialogs::PollAlert(&button)) {
      s_confirm_open = false;
      if (button == 0)
        queue(s_confirm_work);
    }
  }
  if (!s_thread_started)
    return;
  pthread_mutex_lock(&s_lock);
  if (s_outcomes.empty()) {
    pthread_mutex_unlock(&s_lock);
    return;
  }
  Outcome outcome = std::move(s_outcomes.front());
  s_outcomes.pop_front();
  pthread_mutex_unlock(&s_lock);
  show(outcome);
}

void RequestUnlockAll(const std::string &title_id) {
  if (title_id.size() < 9) {
    LOG_WARN("[TROPHY] unlock all: no title id ('%s')", title_id.c_str());
    return;
  }
  Work work;
  work.job = Job::PrepareAll;
  work.title_id = title_id;
  queue(std::move(work));
}

void HandleScriptMessage(const std::string &message) {
  /* op|type|id|user|trophy */
  std::vector<std::string> parts;
  size_t from = 0;
  for (;;) {
    const size_t bar = message.find('|', from);
    parts.push_back(message.substr(from, bar == std::string::npos
                                             ? std::string::npos
                                             : bar - from));
    if (bar == std::string::npos)
      break;
    from = bar + 1;
  }
  if (parts.size() < 5 || (parts[1] != "trophy1" && parts[1] != "trophy2") ||
      parts[2].size() < 9 || parts[2].size() > 32) {
    LOG_WARN("[TROPHY] request not understood: %s", message.c_str());
    return;
  }
  const std::string &op = parts[0];
  Work work;
  work.job = Job::Change;
  work.sets.push_back({parts[1] == "trophy2", parts[2]});
  work.user = std::atoi(parts[3].c_str());
  if (op == "unlock" || op == "lock") {
    work.unlock = op == "unlock";
    work.trophy = std::atoi(parts[4].c_str());
    if (work.trophy < 0)
      return;
  } else if (op == "unlockall" || op == "lockall") {
    work.unlock = op == "unlockall";
    work.trophy = -1;
  } else {
    LOG_WARN("[TROPHY] unknown request '%s'", op.c_str());
    return;
  }
  queue(std::move(work));
}

const char *InjectedScript() {
  static const char script[] =
#include "../rn_scripts/trophy_inject_js.inc"
      ;
  return script;
}

std::string ScriptConfig() {
  const auto text = [](const char *key) { return JsString(tr(key)); };
  return "globalThis.__aniketosTrophy = {unlock: " + text("trophy.unlock") +
         ", lock: " + text("trophy.lock") +
         ", unlockAll: " + text("trophy.unlock_all") +
         ", lockAll: " + text("trophy.lock_all") +
         ", unlockAllTitle: " + text("trophy.confirm.unlock_all") +
         ", lockAllTitle: " + text("trophy.confirm.lock_all") +
         ", unlockYes: " + text("trophy.confirm.unlock") +
         ", lockYes: " + text("trophy.confirm.lock") +
         ", cancel: " + text("trophy.confirm.cancel") +
         ", syncNote: " + text("trophy.confirm.sync_note") + "};";
}


Status ListSets(std::vector<SetInfo> *sets) {
  int user = -1;
  const Status status = remote_user(&user);
  sets->clear();
  if (status != Status::Ok)
    return status;
  if (!list_played(user, nullptr, sets))
    return Status::Unsupported;
  for (SetInfo &set : *sets)
    name_set(&set, user);
  return Status::Ok;
}

Status ReadSet(const std::string &id, SetInfo *set,
               std::vector<TrophyInfo> *trophies) {
  int user = -1;
  Status status = remote_user(&user);
  if (status == Status::Ok)
    status = find_set(id, user, set);
  if (status != Status::Ok)
    return status;
  const Set which{set->ps5, set->id};
  Session session(which, user);
  int count = 0;
  if (!session.ok() || !read_title(which, session, set, &count))
    return Status::Failed;
  trophies->clear();
  for (int i = 0; i < count && i < kMaxTrophies; ++i) {
    TrophyInfo t;
    if (read_trophy(which, session, i, &t))
      trophies->push_back(std::move(t));
  }
  return Status::Ok;
}

Status ReadIcon(const std::string &id, int trophy, std::string *png) {
  png->clear();
  int user = -1;
  Status status = remote_user(&user);
  if (status != Status::Ok)
    return status;
  /* a set named before keeps its platform: no list walk per icon */
  bool ps5 = true;
  pthread_mutex_lock(&s_named_lock);
  const bool named5 = s_named.count(named_key(true, id)) != 0;
  const bool named4 = !named5 && s_named.count(named_key(false, id)) != 0;
  pthread_mutex_unlock(&s_named_lock);
  if (named4) {
    ps5 = false;
  } else if (!named5) {
    SetInfo set;
    if ((status = find_set(id, user, &set)) != Status::Ok)
      return status;
    ps5 = set.ps5;
  }
  const Api &api = ps5 ? s_ps5 : s_ps4;
  if (!api.icon_by_uri || (!ps5 && (!api.int_create || !api.int_destroy)))
    return Status::Unsupported;
  char uri[512] = {};
  if (ps5) {
    const CommId comm = comm_of(id);
    const int result =
        trophy < 0 ? (api.title_icon_uri ? api.title_icon_uri(&comm, uri, sizeof(uri)) : -1)
                   : (api.trophy_icon_uri ? api.trophy_icon_uri(&comm, trophy, uri, sizeof(uri)) : -1);
    if (result != 0)
      return Status::NotFound;
  } else {
    Session session({false, id}, user);
    DetailsBuffer d;
    std::memset(&d, 0, sizeof(d));
    if (!session.ok() ||
        (trophy < 0 ? api.title_details(session.handle(), session.context(), &d)
                    : api.trophy_details(session.handle(), session.context(),
                                         trophy, &d)) != 0)
      return Status::NotFound;
    std::snprintf(uri, sizeof(uri), "%s",
                  fixed_text(trophy < 0 ? d.title1.icon : d.trophy1.icon).c_str());
  }
  if (!uri[0])
    return Status::NotFound;
  int handle = -1;
  if ((ps5 ? api.create_handle(&handle) : api.int_create(&handle)) != 0)
    return Status::Failed;
  png->assign(kMaxIcon, '\0');
  size_t written = 0;
  const int result = api.icon_by_uri(handle, uri, &(*png)[0], png->size(), &written);
  if (ps5)
    api.destroy_handle(handle);
  else
    api.int_destroy(handle);
  if (result != 0 || written == 0 || written > kMaxIcon) {
    LOG_WARN("[TROPHY] icon %s/%d: 0x%x (%zu bytes)", id.c_str(), trophy,
             static_cast<unsigned>(result), written);
    png->clear();
    return Status::NotFound;
  }
  png->resize(written);
  return Status::Ok;
}

Status ReadProgress(const std::string &title_id, TitleProgress *progress) {
  int user = -1;
  const Status status = remote_user(&user);
  if (status != Status::Ok)
    return status;
  pthread_mutex_lock(&s_progress_lock);
  ProgressCache &c = s_progress;
  if (c.title_id != title_id || c.user != user) {
    c = ProgressCache{};
    c.title_id = title_id;
    c.user = user;
    const std::vector<Set> sets = sets_of(title_id);
    c.has_set = !sets.empty();
    if (c.has_set)
      c.set = sets.front();
  }
  Status result = Status::NotFound;
  if (c.has_set) {
    /* not played yet: zero counts, read once; a change shows in the list */
    std::vector<SetInfo> played;
    const bool listed = list_played(user, &c.set.id, &played) && !played.empty();
    const Counts counts = listed ? played.front().earned : Counts{};
    const uint64_t at = listed ? played.front().updated : 0;
    const bool same = c.read && at == c.listed_at && counts.all() == c.listed.all() &&
                      counts.platinum == c.listed.platinum;
    if (same || read_progress(c.set, user, &c.progress)) {
      c.read = true;
      c.listed = counts;
      c.listed_at = at;
      *progress = c.progress;
      result = Status::Ok;
    } else {
      result = Status::Failed;
    }
  }
  pthread_mutex_unlock(&s_progress_lock);
  return result;
}

Status RequestUnlock(uint32_t job, const std::string &id,
                     std::vector<int> trophies, UnlockListener listener,
                     bool unlock) {
  int user = -1;
  SetInfo set;
  Status status = remote_user(&user);
  if (status == Status::Ok)
    status = find_set(id, user, &set);
  if (status != Status::Ok)
    return status;
  if (!(set.ps5 ? s_ps5 : s_ps4).ready)
    return Status::Unsupported;
  Work work;
  work.job = Job::Remote;
  work.unlock = unlock;
  work.sets.push_back({set.ps5, set.id});
  work.user = user;
  work.remote_job = job;
  work.trophies = std::move(trophies);
  work.listener = listener;
  work.name = set.name;
  queue(std::move(work));
  return Status::Ok;
}

} // namespace TrophyTools
