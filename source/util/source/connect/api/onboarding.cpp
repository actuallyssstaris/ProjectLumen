/* /api/v1/onboarding: the first-run setup page. */
#include "api_common.hpp"
#include "connect/api.hpp"

#include "lumen_tools/onboarding.hpp"

#include <string>

namespace web::api {

void register_onboarding() {
  route(Method::Get, "/api/v1/onboarding", Authed, [](Request &, Response &res) {
    ok(res, cJSON_Parse(lumen::onboarding::status_json().c_str()));
  });
  route(Method::Post, "/api/v1/onboarding/finish", Authed | Mutating,
        [](Request &req, Response &res) {
          Json body = json_body(req, res);
          if (!body)
            return;
          const cJSON *import = onion_cjson::item(body.get(), "import");
          const std::string from = cJSON_IsString(import) ? import->valuestring : "";
          if (!lumen::onboarding::finish(from)) {
            fail(res, 500, "write_failed", "Setup could not be saved.");
            return;
          }
          ok(res, cJSON_Parse(lumen::onboarding::status_json().c_str()));
        });
}

} // namespace web::api
