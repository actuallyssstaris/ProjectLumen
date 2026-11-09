/* Discord Rich Presence: what the console plays, for PC companion apps.
   GET /api/v1/presence + SSE `presence` (our own client), and while the
   Toolbox setting is on the etaHEN-compatible TCP port 8000 (one text line
   per title, read by existing PS5 Discord clients). The running title comes
   from apps.cpp, polled every 5 s here while the setting is on and every
   second by the apps ticker while a page listens. Trophy progress comes from
   ShellUI (op trophies.progress) when the title changes and every 15 s
   after, which ShellUI answers from its cache unless a trophy unlocked. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "connect/presence.hpp"
#include "remote_presence.hpp"

#include <onion/log.h>
#include <onion/version.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

extern "C" int sceKernelGetHwModelName(char *name);

namespace web {
namespace {

constexpr uint16_t kPort = 8000; /* etaHEN's discord_rpc port: clients expect it */
constexpr size_t kMaxClients = 4;
constexpr int kTickMs = 5000;
constexpr int kTrophyMs = 15000; /* a new trophy shows within this */
constexpr int kTrophyReplyMs = 10000; /* the first read walks the whole set */

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL | MSG_DONTWAIT;
#else
constexpr int kSendFlags = MSG_DONTWAIT;
#endif

struct Presence {
  std::mutex mu; /* guards state and wake */
  remote_presence::State state;
  int wake[2] = {-1, -1}; /* pipe: a byte = push the line now (or stop) */
  std::atomic<bool> enabled{false};
  std::atomic<bool> stop{false};
  pthread_t thread{};
};
Presence presence;

std::string snapshot_json() {
  std::lock_guard<std::mutex> g(presence.mu);
  return onion_cjson::print_owned(remote_presence::to_json(presence.state));
}

void wake_server() {
  std::lock_guard<std::mutex> g(presence.mu);
  if (presence.wake[1] >= 0)
    (void)write(presence.wake[1], "x", 1);
}

int open_listener() {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return -1;
  const int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(kPort);
  if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 || listen(fd, 4) != 0) {
    close(fd);
    return -1;
  }
  return fd;
}

/* A client that cannot take ~20 bytes at once is gone: drop it. */
bool send_line(int fd, const std::string &line) {
  return send(fd, line.data(), line.size(), kSendFlags) == static_cast<ssize_t>(line.size());
}

/* A hidden game (or Show: just playing) is "No game running" here: these
   clients only know title ids. */
std::string current_line() {
  std::lock_guard<std::mutex> g(presence.mu);
  const remote_presence::State &s = presence.state;
  const bool minimal = std::string(remote_presence::privacy(s)) == "minimal";
  return remote_presence::line(minimal ? std::string() : s.title_id);
}

/* The running game's trophy progress, from ShellUI. Server thread only:
   @read_title / @next_read are its own. Nothing is read while the privacy
   setting would not show trophies. */
void refresh_trophies(std::string &read_title,
                      std::chrono::steady_clock::time_point &next_read) {
  std::string title;
  {
    std::lock_guard<std::mutex> g(presence.mu);
    const remote_presence::State &s = presence.state;
    if (std::string(remote_presence::privacy(s)) == "full" &&
        remote_apps::valid_title_id(s.title_id))
      title = s.title_id;
  }
  const auto now = std::chrono::steady_clock::now();
  if (title.empty() || (title == read_title && now < next_read) || !bridge_connected())
    return;
  read_title = title;
  next_read = now + std::chrono::milliseconds(kTrophyMs);
  std::string reply;
  remote_presence::Trophies t; /* not known: no trophy set, or nobody signed in */
  if (bridge_call("trophies.progress", "{\"title_id\":\"" + title + "\"}", reply,
                  kTrophyReplyMs)) {
    api::Json root = api::json(onion_cjson::parse_exact(reply.data(), reply.size()));
    t = remote_presence::trophies_from(root.get());
  } else if (reply != "not_found" && reply != "no_user") {
    return; /* ShellUI busy or gone: keep what is shown, try again later */
  }
  {
    std::lock_guard<std::mutex> g(presence.mu);
    if (presence.state.title_id != title || presence.state.trophies == t)
      return;
    presence.state.trophies = t;
  }
  LOG_INFO("[presence] trophies %d/%d", t.earned, t.total);
  sse_broadcast("presence", snapshot_json());
}

void *server_thread(void *) {
  using Clock = std::chrono::steady_clock;
  std::vector<int> clients; /* oldest first */
  int listen_fd = -1;
  Clock::time_point next_poll = Clock::now();
  std::string sent; /* the line all clients got last */
  bool warned = false;
  std::string trophy_title;
  Clock::time_point next_trophies = Clock::now();
  const auto push_all = [&] {
    sent = current_line();
    clients.erase(std::remove_if(clients.begin(), clients.end(),
                                 [&](int fd) {
                                   if (send_line(fd, sent))
                                     return false;
                                   close(fd);
                                   return true;
                                 }),
                  clients.end());
  };
  while (!presence.stop.load()) {
    if (Clock::now() >= next_poll) {
      presence_seen(api::running_title());
      if (listen_fd < 0 && (listen_fd = open_listener()) < 0 && !warned) {
        LOG_WARN("[presence] TCP %u is in use; retrying every 5 s", kPort);
        warned = true;
      }
      next_poll = Clock::now() + std::chrono::milliseconds(kTickMs);
      push_all();
    }
    refresh_trophies(trophy_title, next_trophies);

    std::vector<pollfd> fds{{presence.wake[0], POLLIN, 0}, {listen_fd, POLLIN, 0}};
    for (int fd : clients)
      fds.push_back({fd, POLLIN, 0});
    const auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(
        next_poll - Clock::now());
    if (poll(fds.data(), fds.size(), std::max<int>(0, static_cast<int>(wait.count()))) <= 0)
      continue;
    if (fds[0].revents & POLLIN) {
      char buf[16];
      while (read(presence.wake[0], buf, sizeof(buf)) > 0) {
      }
      /* a change seen by the apps ticker; old clients read whatever has
         arrived as one string, so never send the same line twice in a row */
      if (current_line() != sent)
        push_all();
    }
    for (size_t i = 2; i < fds.size(); ++i)
      if (fds[i].revents) {
        char buf[256]; /* clients send nothing we use; EOF or error = gone */
        if (recv(fds[i].fd, buf, sizeof(buf), MSG_DONTWAIT) <= 0) {
          close(fds[i].fd);
          clients.erase(std::find(clients.begin(), clients.end(), fds[i].fd));
        }
      }
    if (listen_fd >= 0 && (fds[1].revents & POLLIN)) {
      const int fd = accept(listen_fd, nullptr, nullptr);
      if (fd < 0)
        continue;
#ifdef SO_NOSIGPIPE
      const int one = 1;
      setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
      if (clients.size() >= kMaxClients) { /* a PC that slept keeps its slot: newest wins */
        close(clients.front());
        clients.erase(clients.begin());
      }
      if (send_line(fd, current_line())) /* clients read right after connecting */
        clients.push_back(fd);
      else
        close(fd);
    }
  }
  for (int fd : clients)
    close(fd);
  if (listen_fd >= 0)
    close(listen_fd);
  return nullptr;
}

bool start_server() {
  int fds[2];
  if (pipe(fds) != 0)
    return false;
  fcntl(fds[0], F_SETFL, O_NONBLOCK);
  fcntl(fds[1], F_SETFL, O_NONBLOCK);
  {
    std::lock_guard<std::mutex> g(presence.mu);
    presence.wake[0] = fds[0];
    presence.wake[1] = fds[1];
  }
  presence.stop = false;
  if (pthread_create(&presence.thread, nullptr, server_thread, nullptr) == 0)
    return true;
  std::lock_guard<std::mutex> g(presence.mu);
  close(fds[0]);
  close(fds[1]);
  presence.wake[0] = presence.wake[1] = -1;
  return false;
}

void stop_server() {
  presence.stop = true;
  wake_server();
  pthread_join(presence.thread, nullptr);
  std::lock_guard<std::mutex> g(presence.mu);
  close(presence.wake[0]);
  close(presence.wake[1]);
  presence.wake[0] = presence.wake[1] = -1;
}

void get_presence(Request &, Response &res) {
  presence_seen(api::running_title());
  cJSON *data = nullptr;
  {
    std::lock_guard<std::mutex> g(presence.mu);
    data = remote_presence::to_json(presence.state);
  }
  ok(res, data);
}

} // namespace

bool presence_enabled() { return presence.enabled.load(); }

void presence_apply(bool enabled, int show, const std::string &hidden) {
  bool privacy_changed = false;
  {
    std::lock_guard<std::mutex> g(presence.mu);
    remote_presence::State &s = presence.state;
    if (s.model.empty()) {
      char hw[128] = {};
      s.hen_version = ONIONHEN_VERSION;
      s.model = remote_presence::model_name(sceKernelGetHwModelName(hw) == 0 ? hw : "");
    }
    privacy_changed = s.show != show || s.hidden != hidden;
    s.show = show;
    s.hidden = hidden;
  }
  if (enabled != presence.enabled.load()) {
    if (enabled && !start_server()) {
      LOG_ERROR("[presence] server thread not started");
      return;
    }
    if (!enabled)
      stop_server();
    presence.enabled = enabled;
    {
      std::lock_guard<std::mutex> g(presence.mu);
      presence.state.enabled = enabled;
    }
    LOG_INFO("[presence] Discord Rich Presence %s", enabled ? "on (TCP 8000)" : "off");
  } else if (!privacy_changed) {
    return;
  }
  sse_broadcast("presence", snapshot_json());
  wake_server(); /* the line hides or shows the title */
}

void presence_seen(const std::string &title_id) {
  {
    std::lock_guard<std::mutex> g(presence.mu);
    if (title_id == presence.state.title_id)
      return;
  }
  remote_apps::Meta meta;
  const bool known = remote_presence::lookup_id(title_id) && api::title_meta(title_id, &meta);
  {
    std::lock_guard<std::mutex> g(presence.mu);
    remote_presence::State &s = presence.state;
    if (title_id == s.title_id)
      return; /* another poller got there first */
    s.title_id = title_id;
    s.name = known ? meta.title : title_id;
    s.content_id = known ? meta.content_id : "";
    s.version = known ? meta.version : "";
    s.category = known ? meta.category : "";
    s.trophies = {};
    s.platform = title_id.empty() ? "" : remote_presence::platform(title_id, known ? &meta : nullptr);
    s.since = time(nullptr);
  }
  LOG_INFO("[presence] %s", title_id.empty() ? "no game running" : title_id.c_str());
  sse_broadcast("presence", snapshot_json());
  wake_server();
}

namespace api {
namespace {

cJSON *hidden_json(const std::string &list) {
  cJSON *o = cJSON_CreateObject();
  cJSON *ids = cJSON_AddArrayToObject(o, "hidden");
  for (const std::string &id : remote_presence::hidden_ids(list))
    cJSON_AddItemToArray(ids, cJSON_CreateString(id.c_str()));
  cJSON_AddNumberToObject(o, "max", static_cast<double>(remote_presence::kMaxHidden));
  return o;
}

void get_hidden(Request &, Response &res) {
  std::lock_guard<std::mutex> g(presence.mu);
  ok(res, hidden_json(presence.state.hidden));
}

/* {"title_id","hidden"}: ShellUI owns the setting (op presence.hidden); it
   saves it and reloads util, which applies it. */
void patch_hidden(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const std::string id = onion_cjson::string_item(body.get(), "title_id", "");
  const cJSON *hidden = onion_cjson::item(body.get(), "hidden");
  if (!remote_apps::valid_title_id(id) || !cJSON_IsBool(hidden)) {
    fail(res, 400, "invalid_value", "Send {\"title_id\": \"PPSA01234\", \"hidden\": true}.");
    return;
  }
  std::string list;
  {
    std::lock_guard<std::mutex> g(presence.mu);
    list = presence.state.hidden;
  }
  if (!remote_presence::set_hidden(&list, id, cJSON_IsTrue(hidden))) {
    fail(res, 409, "full", "At most 20 games can be hidden.");
    return;
  }
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "title_id", id.c_str());
  cJSON_AddBoolToObject(args, "hidden", cJSON_IsTrue(hidden));
  cJSON *data = nullptr;
  if (!bridge_json(res, "presence.hidden", args, 10000, &data))
    return;
  cJSON_Delete(data);
  ok(res, hidden_json(list));
}

} // namespace

void register_presence() {
  /* Authed: open without a PIN like the rest; reveals only the running game,
     as much of it as the privacy setting lets out. */
  route(Method::Get, "/api/v1/presence", Authed, get_presence);
  route(Method::Get, "/api/v1/presence/hidden", Authed, get_hidden);
  route(Method::Patch, "/api/v1/presence/hidden", Authed | Mutating, patch_hidden);
}

} // namespace api
} // namespace web
