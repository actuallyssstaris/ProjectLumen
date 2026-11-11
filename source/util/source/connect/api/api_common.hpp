/* Helpers shared by the /api/v1 handlers (private to connect/api). */
#pragma once

#include "connect/http.hpp"

#include "onion_cjson.hpp"
#include <onion/distribution.h>
#include "payload_center/payload_center_service.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace onion::update {
struct Status;
}
namespace onion::launcher {
struct Status;
}
namespace onion::cheats::sync {
struct CheatSyncStatus;
}
namespace remote_apps {
struct Meta;
}

namespace web::api {

/* The daemon's per-game plugin folders, <root>/<TITLEID>/ and <root>/all/
   (daemon sprx_plugin_manager_runtime.hpp kPluginLoaderRoot). */
constexpr const char *kPluginFolders = ONION_DIST_DATA_ROOT "/pluginloader";

using Json = std::unique_ptr<cJSON, void (*)(cJSON *)>;

inline Json json(cJSON *node) { return Json(node, cJSON_Delete); }

/* The request body as a JSON object; on anything else answers 400
   invalid_json and returns null. */
Json json_body(const Request &req, Response &res);

/* Calls a ShellUI op over the bridge. True with the reply's data in *out
   (caller owns it); false after answering the error (503 shellui_unavailable,
   504 shellui_timeout, or the op's own code via bridge_fail). Takes @args. */
bool bridge_json(Response &res, const char *op, cJSON *args, int timeout_ms,
                 cJSON **out);

/* Answers a bridge_call error code with its HTTP status. */
void bridge_fail(Response &res, const std::string &code);

/* bridge_json, then answers 200 with the reply. */
void bridge_answer(Response &res, const char *op, cJSON *args, int timeout_ms);

/* A PIN protects the server or this session was approved on the TV. */
bool trusted(const Request &req);

/* trusted(), else answers 403 approval_required: for changes that make code
   start later (autostart, SPRX enable), as their Toolbox rows require. */
bool require_trusted(const Request &req, Response &res);

/* SSE "changed" {"domain":...}: tells every open page to re-fetch. */
void changed(const char *domain);

/* A decoded {name} path parameter: non-empty, at most @max_len bytes, no
   control characters, no slashes, not "." or ".."; false answers 400. */
bool text_param(const Request &req, Response &res, const char *name,
                std::string *out, size_t max_len = 128);

/* The gate of GET /console/identity (console.cpp): Access without approval
   on, or a live TV approval of this session; else answers 403
   approval_required / approval_pending. For everything identifying. */
bool identity_allowed(const Request &req, Response &res);

/* ShellUI's telemetry without identity fields: the fixed hardware keys go
   into @statics (dropped when null), the live ones are returned; nullptr
   when ShellUI does not answer (console.cpp). */
cJSON *read_telemetry(cJSON *statics, int timeout_ms);

/* Payload Center job status, the Toolbox IPC's shape (catalog.cpp). */
cJSON *task_json(const onion::payload_center::Status &status);
/* HEN update job status (update.cpp) and cheat download status (cheats.cpp). */
cJSON *update_json(const onion::update::Status &status);
cJSON *launcher_json(const onion::launcher::Status &status);
cJSON *cheats_json(const onion::cheats::sync::CheatSyncStatus &status);

/* The {id} path parameter when it names @current (the only job a service
   keeps); else answers 404 not_found. */
bool task_param(const Request &req, Response &res, uint32_t current,
                uint32_t *out);

/* SSE `telemetry` and `task` once a second while a stream is open (live.cpp). */
void start_live_events();

/* Payloads (payloads.cpp / payload_upload.cpp). ?save=0 = send only. */
void upload_payload(Request &req, Response &res);
/* POST /plugins (ELF plugin) and POST /sprx (.sprx/.prx into a plugin
   folder), payload_upload.cpp. */
void upload_plugin(Request &req, Response &res);
void upload_sprx(Request &req, Response &res);
/* Large uploads (packages.cpp, Streamed|Large routes): the body into
   @folder/@name through a hidden temp file there (made after a free-space
   check, size + 1 GiB; removed on any failure), one at a time. @head_ok, when
   given, checks the first 4 bytes. X-Replace: 1 replaces a file of that name.
   False after answering; *replaced says whether a file was replaced. A head
   refusal is 415 not_pkg, or 415 bad_type with @bad_head as the message. */
bool receive_large_file(Request &req, Response &res, const std::string &folder,
                        const std::string &name,
                        bool (*head_ok)(const uint8_t *, size_t), bool *replaced,
                        const char *bad_head = nullptr);
/* Creates @path and its parents under /data (0777 like the HEN's folders). */
bool make_folders(const std::string &path);

/* The run guards for a payload file name (two kstuffs panic the console,
   one ShadowMountPlus at a time); false after answering 409. */
bool may_start(const std::string &name, Response &res);
/* GET /payloads/{id}'s object, or nullptr when no payload has the id. */
cJSON *payload_item(const std::string &id);

/* The running game or app (apps.cpp): its title id, "" when none; ShellUI's
   answer, util's own lookup without it. Blocks up to 1.5 s. */
std::string running_title();
/* A title's name, platform and category from its own param file; false when
   it has none. @id must already be a safe title id (no path characters). */
bool title_meta(const std::string &id, remote_apps::Meta *meta);
/* The installed titles (apps.cpp's library, rescanned when a title folder
   changed), sorted by name. */
std::vector<std::pair<std::string, remote_apps::Meta>> installed_titles();

} // namespace web::api
