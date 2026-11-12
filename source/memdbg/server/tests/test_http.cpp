#include "memdbg/test.hpp"
#include "server/http.hpp"

#include <vector>

using namespace memdbg::http;

/* Parses from a heap copy of exactly the bytes: a read past them trips ASan. */
static ParseResult parse(const std::string &wire, Request &out, Limits limits = {}) {
  const std::vector<char> copy(wire.begin(), wire.end());
  return parse_request(std::string_view(copy.data(), copy.size()), limits, out);
}
static int status_of(const std::string &wire, Limits limits = {}) {
  Request request;
  const ParseResult result = parse(wire, request, limits);
  return result.state == ParseState::Error ? result.status : result.state == ParseState::Complete ? 200 : 0;
}

static void test_parser() {
  Request r;
  const std::string good = "POST /api/v1/table/7?session=s1&x=a%20b+c&flag&e= HTTP/1.1\r\n"
                           "Host: ps5:9050\r\nContent-Type: application/json\r\n"
                           "Content-Length:  5 \r\n\r\nhelloEXTRA";
  CHECK(parse(good, r).state == ParseState::Complete);
  CHECK(r.method == "POST" && r.path == "/api/v1/table/7" && r.body == "hello");
  CHECK(r.query.size() == 4 && *r.query_value("session") == "s1" && *r.query_value("x") == "a b c");
  CHECK(*r.query_value("flag") == "" && *r.query_value("e") == "" && !r.query_value("nope"));
  CHECK(*r.header("content-type") == "application/json" && *r.header("host") == "ps5:9050");

  CHECK(parse("GET /a%2Fb%41 HTTP/1.0\r\n\r\n", r).state == ParseState::Complete && r.path == "/a/bA");
  CHECK(parse("OPTIONS * HTTP/1.1\r\n\r\n", r).state == ParseState::Complete && r.path == "*");
  CHECK(parse("GET /x?a=1#frag HTTP/1.1\r\n\r\n", r).state == ParseState::Complete && *r.query_value("a") == "1");

  /* every cut of a valid request waits for more, and never reads past the cut */
  const std::string whole = good.substr(0, good.size() - 5);
  for (size_t cut = 0; cut < whole.size(); cut++) CHECK(status_of(whole.substr(0, cut)) == 0);

  for (const char *bad : {
           "\r\n\r\n",
           "GET\r\n\r\n",
           "GET /\r\n\r\n",
           "GET / HTTP/1.1 extra\r\n\r\n",
           " GET / HTTP/1.1\r\n\r\n",
           "get / HTTP/1.1\r\n\r\n",
           "G\x01T / HTTP/1.1\r\n\r\n",
           "ABCDEFGHIJKLMNOPQRS / HTTP/1.1\r\n\r\n",
           "GET x HTTP/1.1\r\n\r\n",
           "GET http://host/ HTTP/1.1\r\n\r\n",
           "GET /a\tb HTTP/1.1\r\n\r\n",
           "GET /%zz HTTP/1.1\r\n\r\n",
           "GET /% HTTP/1.1\r\n\r\n",
           "GET /%4 HTTP/1.1\r\n\r\n",
           "GET /%00 HTTP/1.1\r\n\r\n",
           "GET /?a=%0 HTTP/1.1\r\n\r\n",
           "GET /?%=1 HTTP/1.1\r\n\r\n",
           "GET / FTP/1.1\r\n\r\n",
           "GET / HTTP/1.1\r\nNoColon\r\n\r\n",
           "GET / HTTP/1.1\r\n: empty\r\n\r\n",
           "GET / HTTP/1.1\r\nBad Name: x\r\n\r\n",
           "GET / HTTP/1.1\r\n folded: x\r\n\r\n",
           "GET / HTTP/1.1\r\nA: b\x01\r\n\r\n",
           "GET / HTTP/1.1\r\nA: b\nC: d\r\n\r\n",
           "POST / HTTP/1.1\r\nContent-Length: -1\r\n\r\n",
           "POST / HTTP/1.1\r\nContent-Length: 1x\r\n\r\n",
           "POST / HTTP/1.1\r\nContent-Length:\r\n\r\n",
           "POST / HTTP/1.1\r\nContent-Length: 0x10\r\n\r\n",
           "POST / HTTP/1.1\r\nContent-Length: 99999999999999999999999999\r\n\r\n",
           "POST / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\nab",
       })
    CHECK(status_of(bad) == 400);
  CHECK(status_of(std::string("GET /a\0b HTTP/1.1\r\n\r\n", 22)) == 400);
  CHECK(status_of("GET / HTTP/2.0\r\n\r\n") == 505);
  CHECK(status_of("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n") == 501);
  CHECK(status_of("POST / HTTP/1.1\r\nContent-Length: 2\r\nContent-Length: 2\r\n\r\nab") == 200);

  /* size limits: answered before the body or the rest of the headers arrive */
  CHECK(status_of("POST / HTTP/1.1\r\nContent-Length: 1048577\r\n\r\n") == 413);
  CHECK(status_of("POST / HTTP/1.1\r\nContent-Length: 999999999999999999\r\n\r\n") == 413);
  CHECK(status_of("POST / HTTP/1.1\r\nContent-Length: 1048576\r\n\r\n") == 0);
  CHECK(status_of("GET /" + std::string(9000, 'a')) == 431);
  CHECK(status_of("GET /" + std::string(9000, 'a') + " HTTP/1.1\r\n\r\n") == 431);
  CHECK(status_of("GET / HTTP/1.1\r\nA: " + std::string(8000, 'b')) == 0);
  CHECK(status_of(std::string(100000, '\n')) == 431);
  std::string many = "GET / HTTP/1.1\r\n";
  for (int i = 0; i < 65; i++) many += "H: v\r\n";
  CHECK(status_of(many + "\r\n") == 431);
  Limits tiny;
  tiny.max_body_bytes = 4;
  tiny.max_header_bytes = 64;
  CHECK(status_of("POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\nhello", tiny) == 413);
  CHECK(status_of("POST / HTTP/1.1\r\nContent-Length: 4\r\n\r\nhell", tiny) == 200);

  /* garbage: mutate a valid request many ways; any outcome but a crash is fine */
  uint32_t seed = 12345;
  const auto next = [&seed] { return seed = seed * 1664525u + 1013904223u; };
  int outcomes[3] = {0, 0, 0};
  for (int round = 0; round < 20000; round++) {
    std::string wire = good;
    const int edits = 1 + static_cast<int>(next() % 4);
    for (int i = 0; i < edits; i++) {
      const size_t at = next() % wire.size();
      switch (next() % 4) {
      case 0: wire[at] = static_cast<char>(next()); break;
      case 1: wire.erase(at, 1 + next() % 8); break;
      case 2: wire.insert(at, 1 + next() % 3, "\r\n%: ?&=\0 "[next() % 10]); break;
      default: wire.resize(at); break;
      }
      if (wire.empty()) wire = "G";
    }
    Request request;
    outcomes[static_cast<int>(parse(wire, request).state)]++;
  }
  CHECK(outcomes[0] > 0 && outcomes[1] > 0 && outcomes[2] > 0);
  for (int round = 0; round < 2000; round++) {
    std::string noise(next() % 300, ' ');
    for (char &c : noise) c = static_cast<char>(next() >> 8);
    Request request;
    parse(noise, request);
    parse(noise + "\r\n\r\n", request);
  }
}

static void test_router() {
  Router router;
  const auto reply = [](const char *text) {
    return [text](const Request &request) {
      Response response;
      response.body = text;
      if (const std::string *id = request.param("id")) response.body += ":" + *id;
      return response;
    };
  };
  router.add("GET", "/api/v1/table", reply("list"));
  router.add("POST", "/api/v1/table", reply("add"));
  router.add("GET", "/api/v1/table/export", reply("export"));
  router.add("PATCH", "/api/v1/table/{id}", reply("patch"));
  router.add("DELETE", "/api/v1/table/{id}", reply("delete"));
  const auto go = [&router](const char *method, const char *path) {
    Request request;
    request.method = method;
    request.path = path;
    return router.dispatch(request);
  };
  CHECK(go("GET", "/api/v1/table").body == "list" && go("POST", "/api/v1/table").body == "add");
  CHECK(go("GET", "/api/v1/table/export").body == "export");
  CHECK(go("PATCH", "/api/v1/table/17").body == "patch:17");
  CHECK(go("DELETE", "/api/v1/table/a b").body == "delete:a b");
  CHECK(go("GET", "/api/v1/table/17").status == 405);
  CHECK(go("PUT", "/api/v1/table").status == 405);
  const Response not_allowed = go("PUT", "/api/v1/table/1");
  CHECK(not_allowed.headers.size() == 1 && not_allowed.headers[0].second == "PATCH, DELETE, OPTIONS");
  CHECK(not_allowed.body == "{\"error\":\"method not allowed\"}");
  for (const char *path : {"/", "", "/api", "/api/v1/table/", "/api/v1/table/1/2", "/api/v1/tablex",
                           "//api/v1/table", "/api/v1/table//", "*", "api/v1/table"})
    CHECK(go("GET", path).status == 404);
  CHECK(go("PATCH", "/api/v1/table/").status == 404);
  /* a preflight is answered for any path */
  CHECK(go("OPTIONS", "/api/v1/table/3").status == 204 && go("OPTIONS", "*").status == 204);
  CHECK(go("OPTIONS", "/anything").body.empty());
}

static void test_serialize() {
  const std::string wire = serialize_response(error_response(404, "no \"such\" thing"));
  CHECK(wire.rfind("HTTP/1.1 404 Not Found\r\n", 0) == 0);
  CHECK(wire.find("Content-Type: application/json\r\n") != std::string::npos);
  CHECK(wire.find("Content-Length: 29\r\n") != std::string::npos);
  CHECK(wire.find("Access-Control-Allow-Origin: *\r\n") != std::string::npos);
  CHECK(wire.find("Access-Control-Allow-Methods: GET, POST, PATCH, DELETE, OPTIONS\r\n") != std::string::npos);
  CHECK(wire.find("Access-Control-Allow-Headers: Content-Type\r\n") != std::string::npos);
  CHECK(wire.find("Connection: close\r\n") != std::string::npos);
  CHECK(wire.substr(wire.size() - 33) == "\r\n\r\n{\"error\":\"no \\\"such\\\" thing\"}");
  Response empty;
  empty.status = 204;
  const std::string preflight = serialize_response(empty);
  CHECK(preflight.find("Content-Type: ") == std::string::npos);
  CHECK(preflight.find("Content-Length: 0\r\n") != std::string::npos);
  CHECK(std::string(status_text(999)) == "Unknown");
}

TEST_MAIN({
  test_parser();
  test_router();
  test_serialize();
})
