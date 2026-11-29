#include "lumen_tools/tailscale.hpp"

#include "onion_cjson.hpp"

#include <onion/log.h>

#include <tailnet.h>

#include <cstdio>
#include <dirent.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace lumen::tailscale {
namespace {

constexpr const char *kStateDir = "/data/lumen/tailnet";
constexpr const char *kControl = "https://controlplane.tailscale.com";
constexpr uint8_t kTcp = 6, kUdp = 17;

struct Config {
  bool enabled = false, ftp = false, payloads = false, web = false;
  int web_port = 0;
  bool operator==(const Config &o) const {
    return enabled == o.enabled && ftp == o.ftp && payloads == o.payloads &&
           web == o.web && web_port == o.web_port;
  }
};

std::mutex s_mutex;   /* the node and the config */
tn_ctx *s_ctx = nullptr;
Config s_config;
std::string s_auth_key; /* only until the node has registered */

std::mutex s_msg_mutex; /* the event callback runs on the node's threads */
std::string s_error;

void on_event(void *, const tn_event *ev) {
  if (ev->type == TN_EV_ERROR || ev->type == TN_EV_WARN) {
    std::lock_guard<std::mutex> lock(s_msg_mutex);
    s_error = ev->text ? ev->text : "";
    LOG_WARN("tailscale: %s", s_error.c_str());
  } else if (ev->type == TN_EV_STATE) {
    LOG_INFO("tailscale: %s", tn_state_name(ev->state));
    if (ev->state == TN_ST_RUNNING) {
      std::lock_guard<std::mutex> lock(s_msg_mutex);
      s_error.clear();
    }
  }
}

/* Called with s_mutex held. */
void stop_locked() {
  if (!s_ctx)
    return;
  tn_stop(s_ctx);
  tn_destroy(s_ctx);
  s_ctx = nullptr;
  LOG_INFO("tailscale: stopped");
}

/* The allow-list: nothing else on the console answers the tailnet. */
uint32_t serve_list(const Config &c, tn_serve *out) {
  uint32_t n = 0;
  out[n++] = {kTcp, 9295, 0, 0}; /* Remote Play session */
  out[n++] = {kUdp, 9296, 0, 0}; /* Remote Play stream */
  out[n++] = {kUdp, 9302, 0, 0}; /* Remote Play discovery and wake */
  if (c.web && c.web_port > 0)
    out[n++] = {kTcp, static_cast<uint16_t>(c.web_port), 0, 0};
  if (c.ftp)
    out[n++] = {kTcp, 2121, 0, 0};
  if (c.payloads)
    out[n++] = {kTcp, 9021, 0, 0};
  return n;
}

/* Called with s_mutex held. */
bool start_locked() {
  mkdir("/data/lumen", 0777);
  mkdir(kStateDir, 0700);
  tn_serve serve[TN_SERVE_MAX];
  tn_config cfg{};
  cfg.state_dir = kStateDir;
  cfg.control_url = kControl;
  cfg.auth_key = s_auth_key.empty() ? nullptr : s_auth_key.c_str();
  cfg.hostname = "lumen-ps5";
  cfg.os = "ps5";
  cfg.app = "lumen";
  cfg.cb = on_event;
  cfg.serve = serve;
  cfg.n_serve = serve_list(s_config, serve);
  cfg.thread_stack = 256 * 1024;
  tn_ctx *ctx = nullptr;
  int r = tn_create(&cfg, &ctx);
  if (r == 0)
    r = tn_start(ctx);
  if (r != 0) {
    if (ctx)
      tn_destroy(ctx);
    std::lock_guard<std::mutex> lock(s_msg_mutex);
    s_error = tn_strerror(r);
    LOG_ERROR("tailscale: start failed: %s", s_error.c_str());
    return false;
  }
  s_ctx = ctx;
  LOG_INFO("tailscale: started, %u ports open", cfg.n_serve);
  return true;
}

void clear_state_dir() {
  if (DIR *dir = opendir(kStateDir)) {
    while (const dirent *e = readdir(dir)) {
      if (e->d_name[0] == '.')
        continue;
      unlink((std::string(kStateDir) + "/" + e->d_name).c_str());
    }
    closedir(dir);
  }
}

std::string ip_text(uint32_t addr) {
  if (!addr)
    return {};
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u", (addr >> 24) & 255,
                (addr >> 16) & 255, (addr >> 8) & 255, addr & 255);
  return buf;
}

} // namespace

void apply(bool enabled, bool ftp, bool payloads, int web_port, bool web_pin) {
  Config next;
  next.enabled = enabled;
  next.ftp = ftp;
  next.payloads = payloads;
  next.web = web_pin;
  next.web_port = web_port;
  std::lock_guard<std::mutex> lock(s_mutex);
  if (next == s_config && (s_ctx != nullptr) == enabled)
    return;
  s_config = next;
  stop_locked();
  if (enabled)
    start_locked();
}

bool login(const std::string &auth_key) {
  std::lock_guard<std::mutex> lock(s_mutex);
  if (!s_config.enabled)
    return false;
  s_auth_key = auth_key;
  stop_locked();
  if (auth_key.empty())
    clear_state_dir(); /* a new node, so control hands out a fresh login link */
  const bool ok = start_locked();
  s_auth_key.clear();
  return ok;
}

bool logout() {
  std::lock_guard<std::mutex> lock(s_mutex);
  stop_locked();
  clear_state_dir();
  return s_config.enabled ? start_locked() : true;
}

std::string status_json() {
  tn_status st{};
  bool have = false;
  Config config;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    config = s_config;
    have = s_ctx && tn_get_status(s_ctx, &st, nullptr, 0) == 0;
  }
  std::string error;
  {
    std::lock_guard<std::mutex> lock(s_msg_mutex);
    error = s_error;
  }
  cJSON *out = cJSON_CreateObject();
  cJSON_AddBoolToObject(out, "enabled", config.enabled);
  cJSON_AddStringToObject(out, "state", have ? tn_state_name(st.state) : "stopped");
  cJSON_AddStringToObject(out, "address", have ? ip_text(st.self_addr4).c_str() : "");
  cJSON_AddStringToObject(out, "name", have ? st.self_name : "");
  cJSON_AddStringToObject(out, "login_url",
                          have && st.state == TN_ST_NEEDS_LOGIN ? st.login_url : "");
  cJSON_AddStringToObject(out, "error", error.c_str());
  cJSON_AddBoolToObject(out, "web", config.web);
  cJSON_AddBoolToObject(out, "ftp", config.ftp);
  cJSON_AddBoolToObject(out, "payloads", config.payloads);
  cJSON_AddNumberToObject(out, "peers", have ? st.n_peers : 0);
  return onion_cjson::print_owned(out);
}

} // namespace lumen::tailscale
