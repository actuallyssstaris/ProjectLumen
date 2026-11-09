/* /api/v1/toolbox: Toolbox pages rendered and pressed by ShellUI (B3's
   toolbox.page / toolbox.press), the same code the TV runs. */
#include "api_common.hpp"
#include "connect/api.hpp"

#include <cstring>
#include <string>

namespace web::api {
namespace {

constexpr int kTimeoutMs = 10000; /* UI ops wait for a free frame */
constexpr size_t kMaxValue = 4096;

/* approved: TV approval (account/pairing pages). trusted: PIN or approval,
   needed for rows the page lists as unsafe. */
cJSON *op_args(const Request &req, const std::string &resource) {
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "resource", resource.c_str());
  cJSON_AddBoolToObject(args, "approved", req.approved);
  cJSON_AddBoolToObject(args, "trusted", trusted(req));
  return args;
}

void get_page(Request &req, Response &res) {
  std::string resource;
  if (text_param(req, res, "resource", &resource))
    bridge_answer(res, "toolbox.page", op_args(req, resource), kTimeoutMs);
}

void press_row(Request &req, Response &res) {
  std::string resource, id;
  if (!text_param(req, res, "resource", &resource) || !text_param(req, res, "id", &id))
    return;
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *value = onion_cjson::item(body.get(), "value");
  if (!cJSON_IsString(value) || std::strlen(value->valuestring) > kMaxValue) {
    fail(res, 400, "invalid_value", "Send {\"value\": \"<string>\"}.");
    return;
  }
  cJSON *args = op_args(req, resource);
  cJSON_AddStringToObject(args, "id", id.c_str());
  cJSON_AddStringToObject(args, "value", value->valuestring);
  bridge_answer(res, "toolbox.press", args, kTimeoutMs);
}

} // namespace

void register_toolbox() {
  route(Method::Get, "/api/v1/toolbox/pages/{resource}", Authed, get_page);
  route(Method::Post, "/api/v1/toolbox/pages/{resource}/rows/{id}", Authed | Mutating,
        press_row);
}

} // namespace web::api
