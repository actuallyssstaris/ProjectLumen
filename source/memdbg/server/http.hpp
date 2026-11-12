/* The transport: an HTTP/1.1 request parser, a router and a small socket
 * server. One request per connection (always "Connection: close"). */
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace memdbg::http {

using Pairs = std::vector<std::pair<std::string, std::string>>;

struct Request {
  std::string method; /* upper case */
  std::string path;   /* percent-decoded, without the query */
  Pairs query;        /* percent-decoded */
  Pairs headers;      /* names in lower case */
  Pairs params;       /* path parameters, filled by the router */
  std::string body;

  /* nullptr when absent; the first one when repeated. */
  const std::string *query_value(std::string_view name) const;
  const std::string *header(std::string_view name) const;
  const std::string *param(std::string_view name) const;
};

struct Response {
  int status = 200;
  std::string content_type = "application/json";
  Pairs headers;
  std::string body;
};

struct Limits {
  size_t max_header_bytes = 8 * 1024;
  size_t max_headers = 64;
  size_t max_body_bytes = 1024 * 1024;
};

enum class ParseState { Incomplete, Complete, Error };

struct ParseResult {
  ParseState state = ParseState::Incomplete;
  int status = 0;       /* the reply for Error: 400, 413, 431, 501, 505 */
  const char *reason = ""; /* for the error body */
};

/* Parses what has arrived so far; never reads outside `data`. Complete fills
 * `out`; Incomplete asks for more bytes; Error names the reply to send. */
ParseResult parse_request(std::string_view data, const Limits &limits, Request &out);

/* The full reply on the wire, with the CORS headers every reply carries. */
std::string serialize_response(const Response &response);

const char *status_text(int status);

using Handler = std::function<Response(const Request &)>;

/* Patterns are literal segments and {name} parameters: "/api/v1/table/{id}". */
class Router {
public:
  void add(std::string method, std::string pattern, Handler handler);
  /* 404 for an unknown path, 405 with Allow for a known one, 204 for OPTIONS. */
  Response dispatch(Request request) const;

private:
  struct Route {
    std::string method;
    std::vector<std::string> segments;
    Handler handler;
  };
  std::vector<Route> routes_;
};

/* An error reply in the API's shape: {"error": "text"}. */
Response error_response(int status, std::string_view text);

struct ServerOptions {
  uint16_t port = 9050;       /* 0: the system picks one, see Server::port() */
  bool loopback_only = false; /* tests listen on 127.0.0.1 only */
  int workers = 4;
  size_t max_pending = 32;     /* accepted connections waiting for a worker */
  int io_timeout_ms = 5000;    /* one read or write */
  int request_timeout_ms = 10000; /* the whole request, against slow senders */
  Limits limits;
};

class Server {
public:
  Server(Handler handler, ServerOptions options = {});
  ~Server();
  Server(const Server &) = delete;
  Server &operator=(const Server &) = delete;

  bool start();
  void stop();
  uint16_t port() const { return port_; }

private:
  void accept_loop();
  void worker_loop();
  void serve(int fd);

  Handler handler_;
  ServerOptions options_;
  int listen_fd_ = -1;
  uint16_t port_ = 0;
  std::atomic<bool> stopping_{false};
  std::thread accept_thread_;
  std::vector<std::thread> workers_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<int> pending_;
};

} // namespace memdbg::http
