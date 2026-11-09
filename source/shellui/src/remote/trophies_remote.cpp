/* Remote ops for the web's trophy pages: the foreground user's played trophy
   sets, their trophies and icons, and unlocking or locking them. The trophy
   work is TrophyTools' (the same calls as the menus on the TV): reads run here
   on the bridge reader thread (native calls, no Mono), unlocks and locks on
   TrophyTools' worker, which reports each step to the job below and as SSE
   `trophies`. */
#include "remote_internal.hpp"

#include "aniketos_shell/games/trophy_tools.hpp"
#include "onion_cjson.hpp"
#include "remote_apps.hpp"
#include "remote_trophies.hpp"

#include <onion/log.h>

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace RemoteBridge::detail {
namespace {

namespace tt = TrophyTools;

/* The web's unlock or lock job: one at a time; the last one is kept for
   polling. */
struct Job {
  std::mutex mu;
  uint32_t id = 0;
  bool finished = true;
  bool all = false;
  bool lock = false;
  std::string set, name;
  size_t total = 0;
  std::vector<tt::UnlockResult> results;
};
Job job;

bool fail(tt::Status status, std::string &code) {
  switch (status) {
  case tt::Status::NoUser:
    code = "no_user";
    break;
  case tt::Status::Unsupported:
    code = "unsupported";
    break;
  case tt::Status::NotFound:
    code = "not_found";
    break;
  default:
    code = "failed";
    break;
  }
  return false;
}

cJSON *counts_json(const tt::Counts &c) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "platinum", c.platinum);
  cJSON_AddNumberToObject(o, "gold", c.gold);
  cJSON_AddNumberToObject(o, "silver", c.silver);
  cJSON_AddNumberToObject(o, "bronze", c.bronze);
  cJSON_AddNumberToObject(o, "all", c.all());
  return o;
}

void add_time(cJSON *o, const char *key, uint64_t tick) {
  const long long t = remote_trophies::unix_time(tick);
  if (t > 0)
    cJSON_AddNumberToObject(o, key, static_cast<double>(t));
  else
    cJSON_AddNullToObject(o, key);
}

cJSON *set_json(const tt::SetInfo &s) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "id", s.id.c_str());
  cJSON_AddStringToObject(o, "platform", s.ps5 ? "ps5" : "ps4");
  cJSON_AddStringToObject(o, "name", s.name.c_str());
  cJSON_AddItemToObject(o, "total", counts_json(s.total));
  cJSON_AddItemToObject(o, "earned", counts_json(s.earned));
  add_time(o, "updated", s.updated);
  return o;
}

cJSON *result_json(const tt::UnlockResult &r) {
  cJSON *o = cJSON_CreateObject();
  if (r.trophy < 0)
    cJSON_AddNullToObject(o, "id");
  else
    cJSON_AddNumberToObject(o, "id", r.trophy);
  cJSON_AddBoolToObject(o, "ok", r.error == 0);
  cJSON_AddBoolToObject(o, "already", r.already);
  if (r.error == 0) {
    cJSON_AddNullToObject(o, "error");
  } else {
    char hex[16];
    std::snprintf(hex, sizeof(hex), "0x%08X", static_cast<unsigned>(r.error));
    cJSON_AddStringToObject(o, "error", hex);
  }
  return o;
}

/* job.mu held. */
cJSON *job_json() {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "job", job.id);
  cJSON_AddStringToObject(o, "id", job.set.c_str());
  cJSON_AddStringToObject(o, "name", job.name.c_str());
  cJSON_AddBoolToObject(o, "all", job.all);
  cJSON_AddBoolToObject(o, "lock", job.lock);
  cJSON_AddBoolToObject(o, "finished", job.finished);
  cJSON_AddNumberToObject(o, "done", static_cast<double>(job.results.size()));
  cJSON_AddNumberToObject(o, "total", static_cast<double>(job.total));
  cJSON *list = cJSON_AddArrayToObject(o, "results");
  for (const tt::UnlockResult &r : job.results)
    cJSON_AddItemToArray(list, result_json(r));
  return o;
}

/* TrophyTools' worker: each step as a small event, the whole job at the end. */
void on_step(uint32_t id, const tt::SetInfo &set,
             const std::vector<tt::UnlockResult> &results, size_t total,
             bool finished) {
  std::string event;
  {
    std::lock_guard<std::mutex> lock(job.mu);
    if (id != job.id)
      return;
    job.name = set.name;
    job.results = results;
    job.total = total;
    job.finished = finished;
    if (finished) {
      event = onion_cjson::print_owned(job_json());
    } else {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "job", id);
      cJSON_AddStringToObject(o, "id", job.set.c_str());
      cJSON_AddBoolToObject(o, "lock", job.lock);
      cJSON_AddBoolToObject(o, "finished", false);
      cJSON_AddNumberToObject(o, "done", static_cast<double>(results.size()));
      cJSON_AddNumberToObject(o, "total", static_cast<double>(total));
      if (!results.empty())
        cJSON_AddItemToObject(o, "last", result_json(results.back()));
      event = onion_cjson::print_owned(o);
    }
  }
  remote_emit("trophies", event);
}

/* {"id"} from the args, checked again here (util checked it first). */
bool set_arg(const onion_cjson::Root &root, std::string &id, std::string &code) {
  id = onion_cjson::string_item(root.get(), "id", "");
  if (remote_trophies::valid_set_id(id))
    return true;
  code = "bad_request";
  return false;
}

/* {} -> {"items":[set...]}, the latest played first. */
bool op_titles(const std::string &, std::string &result, std::string &code) {
  std::vector<tt::SetInfo> sets;
  const tt::Status status = tt::ListSets(&sets);
  if (status != tt::Status::Ok)
    return fail(status, code);
  std::stable_sort(sets.begin(), sets.end(),
                   [](const tt::SetInfo &a, const tt::SetInfo &b) {
                     return a.updated > b.updated;
                   });
  cJSON *o = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(o, "items");
  for (const tt::SetInfo &s : sets)
    cJSON_AddItemToArray(items, set_json(s));
  result = onion_cjson::print_owned(o);
  return true;
}

/* {"id"} -> set + "trophies":[...]. */
bool op_title(const std::string &args, std::string &result, std::string &code) {
  onion_cjson::Root root(args);
  std::string id;
  if (!set_arg(root, id, code))
    return false;
  tt::SetInfo set;
  std::vector<tt::TrophyInfo> trophies;
  const tt::Status status = tt::ReadSet(id, &set, &trophies);
  if (status != tt::Status::Ok)
    return fail(status, code);
  cJSON *o = set_json(set);
  cJSON *list = cJSON_AddArrayToObject(o, "trophies");
  for (const tt::TrophyInfo &t : trophies) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddNumberToObject(item, "id", t.id);
    cJSON_AddStringToObject(item, "name", t.name.c_str());
    cJSON_AddStringToObject(item, "description", t.description.c_str());
    cJSON_AddStringToObject(item, "grade", remote_trophies::grade_name(t.grade));
    cJSON_AddNumberToObject(item, "group", t.group);
    cJSON_AddBoolToObject(item, "hidden", t.hidden);
    cJSON_AddBoolToObject(item, "unlocked", t.unlocked);
    add_time(item, "unlocked_at", t.unlocked ? t.unlocked_at : 0);
    cJSON_AddItemToArray(list, item);
  }
  result = onion_cjson::print_owned(o);
  return true;
}

/* {"id","trophy"?} -> {"png": base64}; no "trophy" = the set's icon. */
bool op_icon(const std::string &args, std::string &result, std::string &code) {
  onion_cjson::Root root(args);
  std::string id;
  if (!set_arg(root, id, code))
    return false;
  const cJSON *trophy = onion_cjson::item(root.get(), "trophy");
  const double n = cJSON_IsNumber(trophy) ? trophy->valuedouble : -1;
  if (trophy && (n < 0 || n > remote_trophies::kMaxTrophyId || n != static_cast<int>(n))) {
    code = "bad_request";
    return false;
  }
  std::string png;
  const tt::Status status = tt::ReadIcon(id, trophy ? static_cast<int>(n) : -1, &png);
  if (status != tt::Status::Ok)
    return fail(status, code);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(
      o, "png",
      remote_trophies::base64(reinterpret_cast<const uint8_t *>(png.data()), png.size())
          .c_str());
  result = onion_cjson::print_owned(o);
  return true;
}

/* {"id","all":true | "ids":[...]} -> {"job":N}; the work goes on in the
   background (trophies.job, SSE trophies). */
bool start_job(const std::string &args, std::string &result, std::string &code,
               bool locking) {
  onion_cjson::Root root(args);
  std::string id, error;
  bool all = false;
  std::vector<int> ids;
  if (!set_arg(root, id, code))
    return false;
  if (!remote_trophies::parse_unlock(root.get(), &all, &ids, &error)) {
    code = "bad_request";
    return false;
  }
  uint32_t number = 0;
  {
    std::lock_guard<std::mutex> lock(job.mu);
    if (!job.finished) {
      code = "busy";
      return false;
    }
    number = ++job.id;
    job.finished = false;
    job.all = all;
    job.lock = locking;
    job.set = id;
    job.name.clear();
    job.total = all ? 1 : ids.size();
    job.results.clear();
  }
  const tt::Status status = tt::RequestUnlock(number, id, std::move(ids), on_step, !locking);
  std::lock_guard<std::mutex> lock(job.mu);
  if (status != tt::Status::Ok) {
    job.finished = true;
    return fail(status, code);
  }
  LOG_INFO("[remote] trophy job %u: %s %s %s", static_cast<unsigned>(number),
           locking ? "lock" : "unlock", id.c_str(), all ? "all" : "some");
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "job", number);
  result = onion_cjson::print_owned(o);
  return true;
}

bool op_unlock(const std::string &args, std::string &result, std::string &code) {
  return start_job(args, result, code, false);
}
bool op_lock(const std::string &args, std::string &result, std::string &code) {
  return start_job(args, result, code, true);
}

/* {"job"} -> the job object while it is the latest one. */
bool op_job(const std::string &args, std::string &result, std::string &code) {
  onion_cjson::Root root(args);
  const cJSON *n = onion_cjson::item(root.get(), "job");
  std::lock_guard<std::mutex> lock(job.mu);
  if (!cJSON_IsNumber(n) || job.id == 0 || n->valuedouble != job.id) {
    code = "not_found";
    return false;
  }
  result = onion_cjson::print_owned(job_json());
  return true;
}

/* {"title_id"} -> set + "last":{"name","at"}|null: the running game's
   progress for Discord Rich Presence (util asks every 15 s; TrophyTools
   answers from its cache until the played list changes). */
bool op_progress(const std::string &args, std::string &result, std::string &code) {
  onion_cjson::Root root(args);
  const std::string title = onion_cjson::string_item(root.get(), "title_id", "");
  if (!remote_apps::valid_title_id(title)) {
    code = "bad_request";
    return false;
  }
  tt::TitleProgress progress;
  const tt::Status status = tt::ReadProgress(title, &progress);
  if (status != tt::Status::Ok)
    return fail(status, code);
  cJSON *o = set_json(progress.set);
  if (progress.last_name.empty()) {
    cJSON_AddNullToObject(o, "last");
  } else {
    cJSON *last = cJSON_AddObjectToObject(o, "last");
    cJSON_AddStringToObject(last, "name", progress.last_name.c_str());
    add_time(last, "at", progress.last_at);
  }
  result = onion_cjson::print_owned(o);
  return true;
}

} // namespace

void trophies_register() {
  remote_register("trophies.titles", op_titles, false);
  remote_register("trophies.title", op_title, false);
  remote_register("trophies.icon", op_icon, false);
  remote_register("trophies.unlock", op_unlock, false);
  remote_register("trophies.lock", op_lock, false);
  remote_register("trophies.job", op_job, false);
  remote_register("trophies.progress", op_progress, false);
}

} // namespace RemoteBridge::detail
