/* /api/v1/memdbg: the Memory Debugger of the Games section (source/memdbg,
   docs/memdbg.md): find a value in the running game's memory, watch it,
   change it, freeze it. The API is source/memdbg's own (server/API.md) under
   this prefix, in the site's envelope. Nothing runs until the page asks:
   the engine and its freeze thread start on the first request. */
#include "api_common.hpp"
#include "connect/api.hpp"

#include "access/access.hpp"
#include "glue/glue.hpp"
#include "server/server.hpp"
#include "site/site.hpp"

#include <onion/distribution.h>
#include <onion/log.h>

#include <mutex>

namespace web::api {
namespace {

constexpr const char *kSpillDir = ONION_DIST_DATA_ROOT "/memdbg";
constexpr const char *kDumpDir = ONION_DIST_DATA_ROOT "/memdbg/dumps"; /* fetched with the file manager */

struct Engine {
  std::unique_ptr<memdbg::ProcessSource> processes;
  std::unique_ptr<memdbg::api::Backend> backend;
  std::unique_ptr<memdbg::Server> server;
};

memdbg::Server &engine() {
  static std::once_flag once;
  /* never destroyed: util ends with the HEN, and joining the freeze thread at exit buys nothing */
  static Engine *made = nullptr;
  std::call_once(once, [] {
    made = new Engine();
    made->processes = memdbg::make_console_process_source();
    memdbg::GlueOptions options;
    options.spill_dir = kSpillDir;
    options.max_ram_bytes = 32ull << 20; /* util shares the console with a game */
    made->backend = memdbg::make_backend(options);
    memdbg::ServerOptions server;
    server.dump_dir = kDumpDir;
    /* one line when a scan, search or dump starts and one when it ends: ties an incident to an operation */
    server.log = [](const std::string &line) { LOG_INFO("[memdbg] %s", line.c_str()); };
    server.running_title = [] { return web::api::running_title(); };
    made->server = std::make_unique<memdbg::Server>(*made->processes, *made->backend, server);
    LOG_INFO("[memdbg] started (spill %s)", kSpillDir);
  });
  return *made->server;
}

const char *method_text(Method method) {
  switch (method) {
  case Method::Post: return "POST";
  case Method::Patch: return "PATCH";
  case Method::Delete: return "DELETE";
  case Method::Put: return "PUT";
  default: return "GET";
  }
}

void forward(Request &req, Response &res) {
  memdbg::http::Request call;
  call.method = method_text(req.method);
  call.path = memdbg::site::api_path(req.path);
  if (call.path.empty()) {
    fail(res, 404, "not_found", "No such memory debugger request.");
    return;
  }
  for (const auto &[name, value] : req.query) call.query.emplace_back(name, value);
  for (const auto &[name, value] : req.headers) call.headers.emplace_back(name, value);
  call.body = req.body;
  const memdbg::http::Response reply = memdbg::site::to_site(engine().handle(call));
  res.status = reply.status;
  res.content_type = reply.content_type;
  res.body = reply.body;
}

} // namespace

void register_memdbg() {
  /* Reading needs a session; anything that changes memory or a job also
     X-AK and Origin. No TV approval: its dialog waits for Home, which the
     game hides (as for cheats). */
  static const char *const reads[] = {
      "/api/v1/memdbg/info",          "/api/v1/memdbg/processes",    "/api/v1/memdbg/regions",
      "/api/v1/memdbg/modules",       "/api/v1/memdbg/dump/status",
      "/api/v1/memdbg/scan/status",   "/api/v1/memdbg/scan/results", "/api/v1/memdbg/table",
      "/api/v1/memdbg/table/export",  "/api/v1/memdbg/search/status", "/api/v1/memdbg/search/results",
      "/api/v1/memdbg/view/inspect",  "/api/v1/memdbg/view/changes"};
  static const char *const changes[] = {
      "/api/v1/memdbg/attach",         "/api/v1/memdbg/detach",         "/api/v1/memdbg/scan/first",
      "/api/v1/memdbg/scan/next",      "/api/v1/memdbg/scan/cancel",    "/api/v1/memdbg/scan/reset",
      "/api/v1/memdbg/scan/undo",      "/api/v1/memdbg/read",           "/api/v1/memdbg/write",
      "/api/v1/memdbg/table",          "/api/v1/memdbg/table/import",   "/api/v1/memdbg/search/pattern",
      "/api/v1/memdbg/search/text",    "/api/v1/memdbg/search/pointers", "/api/v1/memdbg/search/cancel",
      "/api/v1/memdbg/search/paths",   "/api/v1/memdbg/dump",           "/api/v1/memdbg/dump/cancel"};
  for (const char *path : reads) route(Method::Get, path, Authed, forward);
  for (const char *path : changes) route(Method::Post, path, Authed | Mutating, forward);
  route(Method::Patch, "/api/v1/memdbg/table/{id}", Authed | Mutating, forward);
  route(Method::Delete, "/api/v1/memdbg/table/{id}", Authed | Mutating, forward);
}

} // namespace web::api
