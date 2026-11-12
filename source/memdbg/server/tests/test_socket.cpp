/* The whole server over real sockets on 127.0.0.1, on a port the system picks. */
#include "support.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <netinet/in.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

using namespace memdbg;
using namespace memdbg_test;

static int dial(uint16_t port) {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  timeval timeout{5, 0}; /* a hung server fails the test instead of hanging it */
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
#ifdef SO_NOSIGPIPE
  const int yes = 1;
  setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#endif
  if (connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
    close(fd);
    return -1;
  }
  return fd;
}

static void send_text(int fd, const std::string &text) {
#ifdef MSG_NOSIGNAL
  const int flags = MSG_NOSIGNAL;
#else
  const int flags = 0;
#endif
  size_t sent = 0;
  while (sent < text.size()) {
    const ssize_t n = send(fd, text.data() + sent, text.size() - sent, flags);
    if (n <= 0) return; /* the server may answer and close before we finish */
    sent += static_cast<size_t>(n);
  }
}

static std::string read_all(int fd) {
  std::string out;
  char buffer[4096];
  ssize_t n;
  while ((n = recv(fd, buffer, sizeof(buffer), 0)) > 0) out.append(buffer, static_cast<size_t>(n));
  close(fd);
  return out;
}

/* One raw exchange; "" when the server is not there or said nothing. */
static std::string talk(uint16_t port, const std::string &wire) {
  const int fd = dial(port);
  if (fd < 0) return "";
  send_text(fd, wire);
  return read_all(fd);
}

static std::string request(const std::string &method, const std::string &target, const std::string &body = "") {
  return method + " " + target + " HTTP/1.1\r\nHost: test\r\nContent-Type: application/json\r\nContent-Length: " +
         std::to_string(body.size()) + "\r\n\r\n" + body;
}

static int status_of(const std::string &reply) {
  return reply.rfind("HTTP/1.1 ", 0) == 0 ? std::atoi(reply.c_str() + 9) : 0;
}

static Value body_of(const std::string &reply) {
  Value value;
  std::string error;
  const size_t at = reply.find("\r\n\r\n");
  if (at != std::string::npos) json::parse(std::string_view(reply).substr(at + 4), value, error);
  return value;
}

static std::string member(const std::string &reply, const char *key) {
  const Value body = body_of(reply);
  const Value *value = body.find(key);
  return value ? value->text() : "";
}

static void test_round_trip(Server &server) {
  const uint16_t port = server.port();
  std::string reply = talk(port, request("GET", "/api/v1/info"));
  CHECK(status_of(reply) == 200 && member(reply, "version") == "1");
  CHECK(reply.find("Content-Type: application/json\r\n") != std::string::npos);
  CHECK(reply.find("Access-Control-Allow-Origin: *\r\n") != std::string::npos);
  CHECK(reply.find("Connection: close\r\n") != std::string::npos);
  const size_t head = reply.find("\r\n\r\n");
  CHECK(reply.find("Content-Length: " + std::to_string(reply.size() - head - 4) + "\r\n") != std::string::npos);

  /* the preflight a browser sends before a POST or PATCH from another origin */
  reply = talk(port, "OPTIONS /api/v1/table/3 HTTP/1.1\r\nOrigin: null\r\n"
                         "Access-Control-Request-Method: PATCH\r\nAccess-Control-Request-Headers: content-type\r\n\r\n");
  CHECK(status_of(reply) == 204 && reply.find("Access-Control-Allow-Methods: GET, POST, PATCH, DELETE, OPTIONS") != std::string::npos);
  CHECK(reply.find("Access-Control-Allow-Headers: Content-Type") != std::string::npos);
  CHECK(reply.substr(reply.size() - 4) == "\r\n\r\n");

  reply = talk(port, request("POST", "/api/v1/attach", "{\"pid\":42}"));
  const std::string session = member(reply, "session");
  CHECK(status_of(reply) == 200 && !session.empty());

  /* a request that arrives in pieces */
  const std::string wire = request("POST", "/api/v1/write", "{\"session\":\"" + session + "\",\"address\":\"0x10000\",\"hex\":\"2a\"}");
  const int fd = dial(port);
  for (size_t at = 0; at < wire.size(); at += 7) {
    send_text(fd, wire.substr(at, 7));
    if (at % 5 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  reply = read_all(fd);
  CHECK(status_of(reply) == 200 && member(reply, "written") == "1");
  reply = talk(port, request("GET", "/api/v1/view/inspect?session=" + session + "&address=65536"));
  CHECK(status_of(reply) == 200 && body_of(reply).find("values")->find("u8")->text() == "42");

  reply = talk(port, request("PATCH", "/api/v1/table/1?session=" + session, "{\"label\":\"x\"}"));
  CHECK(status_of(reply) == 404 && member(reply, "error") == "no such entry");
  reply = talk(port, request("DELETE", "/api/v1/table/1?session=" + session));
  CHECK(status_of(reply) == 404);
  reply = talk(port, request("PUT", "/api/v1/table?session=" + session));
  CHECK(status_of(reply) == 405 && reply.find("Allow: GET, POST, OPTIONS\r\n") != std::string::npos);
  CHECK(status_of(talk(port, request("POST", "/api/v1/detach", "{\"session\":\"" + session + "\"}"))) == 200);
}

static void test_hostile(Server &server) {
  const uint16_t port = server.port();
  std::string reply = talk(port, "garbage\r\n\r\n");
  CHECK(status_of(reply) == 400 && !member(reply, "error").empty());
  CHECK(status_of(talk(port, "GET /api/v1/info HTTP/3.0\r\n\r\n")) == 505);
  CHECK(status_of(talk(port, "POST /api/v1/attach HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n0\r\n\r\n")) == 501);
  /* too large is refused from the headers alone, without waiting for the body */
  CHECK(status_of(talk(port, "POST /api/v1/attach HTTP/1.1\r\nContent-Length: 50000000\r\n\r\n")) == 413);
  CHECK(status_of(talk(port, "GET /" + std::string(20000, 'a') + " HTTP/1.1\r\n\r\n")) == 431);
  CHECK(status_of(talk(port, std::string(100000, 'x'))) == 431);
  std::string binary(3000, '\0');
  for (size_t i = 0; i < binary.size(); i++) binary[i] = static_cast<char>(i * 131);
  talk(port, binary); /* any answer will do */
  CHECK(status_of(talk(port, request("POST", "/api/v1/attach", std::string(4000, '[')))) == 400);
  /* a body shorter than promised and a client that just leaves */
  int fd = dial(port);
  send_text(fd, "POST /api/v1/attach HTTP/1.1\r\nContent-Length: 100\r\n\r\n{\"pid\":");
  close(fd);
  close(dial(port));
  /* a client that stops talking gets a timeout, not a worker forever */
  fd = dial(port);
  send_text(fd, "GET /api/v1/info HTTP/1.1\r\nHost:");
  const auto before = std::chrono::steady_clock::now();
  reply = read_all(fd);
  CHECK(status_of(reply) == 408 && std::chrono::steady_clock::now() - before < std::chrono::seconds(3));
  /* a trickle of bytes cannot stretch a request past its deadline either */
  fd = dial(port);
  std::atomic<bool> done{false};
  std::thread trickle([fd, &done] {
    for (int i = 0; i < 100 && !done; i++) {
      send_text(fd, i == 0 ? "GET /api/v1/info HTTP/1.1\r\nX: " : "a");
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
  });
  reply = read_all(dup(fd));
  done = true;
  trickle.join();
  close(fd);
  CHECK(status_of(reply) == 408);
  /* idle connections on every worker: a real request still gets through */
  std::vector<int> idle;
  for (int i = 0; i < 12; i++) idle.push_back(dial(port));
  CHECK(status_of(talk(port, request("GET", "/api/v1/info"))) == 200);
  for (const int connection : idle) close(connection);
  CHECK(status_of(talk(port, request("GET", "/api/v1/info"))) == 200);
}

static void test_concurrent(Server &server, Game &game) {
  const uint16_t port = server.port();
  const std::string session = member(talk(port, request("POST", "/api/v1/attach", "{\"pid\":42}")), "session");
  const std::string s = "{\"session\":\"" + session + "\"";
  game.put32(0, 100);
  game.backend.knobs.steps = 100000;
  game.backend.knobs.step_ms = 2;
  CHECK(status_of(talk(port, request("POST", "/api/v1/scan/first", s + ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":100}"))) == 200);

  std::atomic<int> good{0}, running{0};
  std::vector<std::thread> clients;
  for (int t = 0; t < 8; t++)
    clients.emplace_back([&, t] {
      for (int i = 0; i < 25; i++) {
        std::string reply;
        switch ((t + i) % 5) {
        case 0: reply = talk(port, request("GET", "/api/v1/scan/status?session=" + session)); break;
        case 1: reply = talk(port, request("POST", "/api/v1/read", s + ",\"address\":\"0x10000\",\"size\":64}")); break;
        case 2: reply = talk(port, request("GET", "/api/v1/table?session=" + session)); break;
        case 3: reply = talk(port, request("POST", "/api/v1/write", s + ",\"address\":\"0x10080\",\"type\":\"u8\",\"value\":1}")); break;
        default: reply = talk(port, request("GET", "/api/v1/view/changes?session=" + session + "&address=0x10000&size=32")); break;
        }
        if (status_of(reply) == 200) good++;
        if (member(reply, "state") == "running") running++;
      }
    });
  for (std::thread &client : clients) client.join();
  CHECK(good == 200 && running == 40);

  std::string reply = talk(port, request("POST", "/api/v1/scan/cancel", s + "}"));
  CHECK(status_of(reply) == 200);
  std::string state = "running";
  for (int i = 0; i < 500 && state == "running"; i++) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    state = member(talk(port, request("GET", "/api/v1/scan/status?session=" + session)), "state");
  }
  CHECK(state == "cancelled" && game.backend.knobs.running == 0);
  game.backend.knobs.steps = 1;
  game.backend.knobs.step_ms = 0;
}

static void run() {
  Game game;
  ServerOptions options;
  options.http.port = 0;
  options.http.loopback_only = true;
  options.http.io_timeout_ms = 300;
  options.http.request_timeout_ms = 1000;
  Server server(game.processes, game.backend, options);
  CHECK(server.port() == 0 && server.start() && server.port() != 0 && !server.start());

  test_round_trip(server);
  test_hostile(server);
  test_concurrent(server, game);

  /* the port is ours while we run, and free again after stop() */
  ServerOptions same = options;
  same.http.port = server.port();
  Server second(game.processes, game.backend, same);
  CHECK(!second.start());
  const uint16_t port = server.port();
  server.stop();
  CHECK(dial(port) < 0 && server.port() == 0);
  CHECK(second.start() && second.port() == port);
  CHECK(status_of(talk(port, request("GET", "/api/v1/info"))) == 200);
}

TEST_MAIN(run())
