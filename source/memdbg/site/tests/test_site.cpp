#include "memdbg/test.hpp"
#include "site/site.hpp"

using namespace memdbg;

TEST_MAIN({
  CHECK(site::api_path("/api/v1/memdbg/scan/first") == "/api/v1/scan/first");
  CHECK(site::api_path("/api/v1/memdbg/table/7") == "/api/v1/table/7");
  CHECK(site::api_path("/api/v1/memdbg") == "/api/v1");
  CHECK(site::api_path("/api/v1/memdbgx/info").empty());
  CHECK(site::api_path("/api/v1/cheats").empty());

  http::Response good;
  good.body = R"({"session":"s1","pid":42})";
  good.headers.push_back({"Access-Control-Allow-Origin", "*"});
  const http::Response wrapped = site::to_site(good);
  CHECK(wrapped.status == 200 && wrapped.body == R"({"data":{"session":"s1","pid":42}})");
  CHECK(wrapped.headers.empty()); /* the standalone server's CORS stays out of the HEN */

  http::Response empty;
  empty.status = 204;
  CHECK(site::to_site(empty).body == R"({"data":null})");

  http::Response bad;
  bad.status = 409;
  bad.body = R"({"error":"a scan is \"running\""})";
  const http::Response failed = site::to_site(bad);
  CHECK(failed.status == 409);
  CHECK(failed.body == R"({"error":{"code":"conflict","message":"a scan is \"running\""}})");

  http::Response junk;
  junk.status = 500;
  junk.body = "not json";
  CHECK(site::to_site(junk).body.find(R"("code":"process_unavailable")") != std::string::npos);
  CHECK(std::string(site::error_code(429)) == "too_many_sessions");
})
