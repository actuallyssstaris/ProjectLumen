#include "site/site.hpp"

#include "server/json.hpp"

namespace memdbg::site {

std::string api_path(std::string_view site_path) {
  if (site_path.substr(0, kPrefix.size()) != kPrefix) return {};
  const std::string_view rest = site_path.substr(kPrefix.size());
  if (!rest.empty() && rest.front() != '/') return {}; /* "/api/v1/memdbgx" */
  return "/api/v1" + std::string(rest);
}

const char *error_code(int status) {
  switch (status) {
  case 400: return "bad_request";
  case 404: return "not_found";
  case 405: return "method_not_allowed";
  case 408: return "timeout";
  case 409: return "conflict";
  case 413: return "too_large";
  case 422: return "memory_unavailable";
  case 429: return "too_many_sessions";
  case 500: return "process_unavailable";
  case 503: return "busy";
  default: return "error";
  }
}

http::Response to_site(const http::Response &reply) {
  http::Response out;
  out.status = reply.status;
  out.content_type = "application/json";
  if (reply.status >= 200 && reply.status < 300) {
    /* the API's JSON as it is: re-parsing would cost time on big pages and nothing else */
    out.body = "{\"data\":" + (reply.body.empty() ? std::string("null") : reply.body) + "}";
    return out;
  }
  std::string message;
  json::Value parsed;
  std::string ignored;
  if (json::parse(reply.body, parsed, ignored))
    if (const json::Value *error = parsed.find("error"); error && error->is_string())
      message = error->text();
  if (message.empty()) message = "The memory debugger could not do that.";
  json::Value error = json::Value::object();
  error.set("code", error_code(reply.status));
  error.set("message", message);
  json::Value root = json::Value::object();
  root.set("error", std::move(error));
  out.body = json::serialize(root);
  return out;
}

} // namespace memdbg::site
