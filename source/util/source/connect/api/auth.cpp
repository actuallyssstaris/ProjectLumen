#include "api_common.hpp"
#include "connect/api.hpp"

namespace web::api {

/* The session core (connect/session.cpp) fills these responses itself. */
void register_auth() {
  route(Method::Get, "/api/v1/session", Public, session_info);
  route(Method::Post, "/api/v1/session", Mutating, session_login);
  route(Method::Delete, "/api/v1/session", Mutating, session_logout);
}

} // namespace web::api
