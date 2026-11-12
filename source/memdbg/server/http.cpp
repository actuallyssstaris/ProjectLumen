#include "server/http.hpp"

#include "server/json.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace memdbg::http {

namespace {

const std::string *find_pair(const Pairs &pairs, std::string_view name) {
  for (const auto &pair : pairs)
    if (pair.first == name) return &pair.second;
  return nullptr;
}

int hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

/* false for a broken escape or a decoded NUL (it would cut C strings later). */
bool percent_decode(std::string_view in, bool plus_is_space, std::string &out) {
  out.clear();
  for (size_t i = 0; i < in.size(); i++) {
    char c = in[i];
    if (c == '%') {
      if (i + 2 >= in.size()) return false;
      const int high = hex_digit(in[i + 1]), low = hex_digit(in[i + 2]);
      if (high < 0 || low < 0) return false;
      c = static_cast<char>(high * 16 + low);
      if (c == 0) return false;
      i += 2;
    } else if (c == '+' && plus_is_space) {
      c = ' ';
    }
    out += c;
  }
  return true;
}

bool is_token_char(char c) {
  if (c >= 'a' && c <= 'z') return true;
  if (c >= 'A' && c <= 'Z') return true;
  if (c >= '0' && c <= '9') return true;
  return c != 0 && std::strchr("!#$%&'*+-.^_`|~", c) != nullptr;
}

ParseResult fail(int status, const char *reason) { return {ParseState::Error, status, reason}; }

std::string_view trim(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
  return text;
}

bool parse_target(std::string_view target, Request &out) {
  if (target == "*") {
    out.path = "*";
    return true;
  }
  if (target.empty() || target[0] != '/') return false;
  for (const char c : target)
    if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7f) return false;
  const size_t mark = target.find('?');
  if (!percent_decode(target.substr(0, mark), false, out.path)) return false;
  if (mark == std::string_view::npos) return true;
  std::string_view rest = target.substr(mark + 1);
  if (const size_t hash = rest.find('#'); hash != std::string_view::npos) rest = rest.substr(0, hash);
  while (!rest.empty()) {
    const size_t amp = rest.find('&');
    const std::string_view item = rest.substr(0, amp);
    rest = amp == std::string_view::npos ? std::string_view() : rest.substr(amp + 1);
    if (item.empty()) continue;
    const size_t equals = item.find('=');
    std::string name, value;
    if (!percent_decode(item.substr(0, equals), true, name)) return false;
    if (equals != std::string_view::npos &&
        !percent_decode(item.substr(equals + 1), true, value))
      return false;
    out.query.emplace_back(std::move(name), std::move(value));
  }
  return true;
}

} // namespace

const std::string *Request::query_value(std::string_view name) const { return find_pair(query, name); }
const std::string *Request::header(std::string_view name) const { return find_pair(headers, name); }
const std::string *Request::param(std::string_view name) const { return find_pair(params, name); }

ParseResult parse_request(std::string_view data, const Limits &limits, Request &out) {
  const size_t head_end = data.find("\r\n\r\n");
  if (head_end == std::string_view::npos) {
    if (data.size() > limits.max_header_bytes) return fail(431, "request headers too large");
    return {};
  }
  if (head_end + 4 > limits.max_header_bytes) return fail(431, "request headers too large");
  std::string_view head = data.substr(0, head_end);
  out = Request();

  const size_t line_end = head.find("\r\n");
  const std::string_view line = head.substr(0, line_end);
  head = line_end == std::string_view::npos ? std::string_view() : head.substr(line_end + 2);
  const size_t space1 = line.find(' ');
  const size_t space2 = space1 == std::string_view::npos ? space1 : line.find(' ', space1 + 1);
  if (space2 == std::string_view::npos) return fail(400, "bad request line");
  const std::string_view method = line.substr(0, space1);
  const std::string_view target = line.substr(space1 + 1, space2 - space1 - 1);
  const std::string_view version = line.substr(space2 + 1);
  if (method.empty() || method.size() > 16) return fail(400, "bad method");
  for (const char c : method)
    if (c < 'A' || c > 'Z') return fail(400, "bad method");
  if (version != "HTTP/1.1" && version != "HTTP/1.0") {
    const bool other_http = version.size() == 8 && version.substr(0, 5) == "HTTP/" &&
                            version[6] == '.' && version.find(' ') == std::string_view::npos;
    return other_http ? fail(505, "HTTP version not supported") : fail(400, "bad request line");
  }
  out.method = std::string(method);
  if (!parse_target(target, out)) return fail(400, "bad request target");

  size_t content_length = 0;
  bool has_length = false;
  while (!head.empty()) {
    const size_t end = head.find("\r\n");
    const std::string_view header = head.substr(0, end);
    head = end == std::string_view::npos ? std::string_view() : head.substr(end + 2);
    const size_t colon = header.find(':');
    if (colon == std::string_view::npos || colon == 0) return fail(400, "bad header");
    std::string name(header.substr(0, colon));
    for (char &c : name) {
      if (!is_token_char(c)) return fail(400, "bad header name");
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    const std::string_view value = trim(header.substr(colon + 1));
    for (const char c : value)
      if ((static_cast<unsigned char>(c) < 0x20 && c != '\t') || c == 0x7f)
        return fail(400, "bad header value");
    if (out.headers.size() >= limits.max_headers) return fail(431, "too many headers");
    if (name == "content-length") {
      if (value.empty() || value.size() > 18) return fail(400, "bad Content-Length");
      size_t length = 0;
      for (const char c : value) {
        if (c < '0' || c > '9') return fail(400, "bad Content-Length");
        length = length * 10 + static_cast<size_t>(c - '0');
      }
      if (has_length && length != content_length) return fail(400, "bad Content-Length");
      has_length = true;
      content_length = length;
    }
    if (name == "transfer-encoding") return fail(501, "Transfer-Encoding is not supported");
    out.headers.emplace_back(std::move(name), std::string(value));
  }
  if (content_length > limits.max_body_bytes) return fail(413, "request body too large");
  const std::string_view body = data.substr(head_end + 4);
  if (body.size() < content_length) return {};
  out.body = std::string(body.substr(0, content_length));
  return {ParseState::Complete, 0, ""};
}

const char *status_text(int status) {
  switch (status) {
  case 200: return "OK";
  case 204: return "No Content";
  case 400: return "Bad Request";
  case 404: return "Not Found";
  case 405: return "Method Not Allowed";
  case 408: return "Request Timeout";
  case 409: return "Conflict";
  case 413: return "Content Too Large";
  case 422: return "Unprocessable Content";
  case 429: return "Too Many Requests";
  case 431: return "Request Header Fields Too Large";
  case 500: return "Internal Server Error";
  case 501: return "Not Implemented";
  case 503: return "Service Unavailable";
  case 505: return "HTTP Version Not Supported";
  default: return "Unknown";
  }
}

std::string serialize_response(const Response &response) {
  std::string out = "HTTP/1.1 " + std::to_string(response.status) + " " +
                    status_text(response.status) + "\r\n";
  if (response.status != 204) out += "Content-Type: " + response.content_type + "\r\n";
  out += "Content-Length: " + std::to_string(response.body.size()) + "\r\n";
  /* permissive on purpose: the page is developed from a file or a dev server */
  out += "Access-Control-Allow-Origin: *\r\n"
         "Access-Control-Allow-Methods: GET, POST, PATCH, DELETE, OPTIONS\r\n"
         "Access-Control-Allow-Headers: Content-Type\r\n"
         "Access-Control-Allow-Private-Network: true\r\n"
         "Access-Control-Max-Age: 600\r\n"
         "Cache-Control: no-store\r\n"
         "Connection: close\r\n";
  for (const auto &header : response.headers) out += header.first + ": " + header.second + "\r\n";
  out += "\r\n";
  out += response.body;
  return out;
}

Response error_response(int status, std::string_view text) {
  Response response;
  response.status = status;
  response.body = json::serialize(json::Value::object().set("error", json::Value(text)));
  return response;
}

void Router::add(std::string method, std::string pattern, Handler handler) {
  Route route{std::move(method), {}, std::move(handler)};
  std::string_view rest = pattern;
  while (!rest.empty()) {
    rest.remove_prefix(1); /* the leading slash */
    const size_t slash = rest.find('/');
    route.segments.emplace_back(rest.substr(0, slash));
    rest = slash == std::string_view::npos ? std::string_view() : rest.substr(slash);
  }
  routes_.push_back(std::move(route));
}

Response Router::dispatch(Request request) const {
  std::vector<std::string_view> segments;
  std::string_view rest = request.path;
  bool valid = !rest.empty() && rest[0] == '/';
  while (valid && !rest.empty()) {
    rest.remove_prefix(1);
    const size_t slash = rest.find('/');
    segments.push_back(rest.substr(0, slash));
    rest = slash == std::string_view::npos ? std::string_view() : rest.substr(slash);
  }
  std::string allowed;
  for (const Route &route : routes_) {
    if (!valid || route.segments.size() != segments.size()) continue;
    Pairs params;
    bool match = true;
    for (size_t i = 0; match && i < segments.size(); i++) {
      const std::string &want = route.segments[i];
      if (want.size() > 2 && want.front() == '{' && want.back() == '}') {
        if (segments[i].empty()) match = false;
        else params.emplace_back(want.substr(1, want.size() - 2), std::string(segments[i]));
      } else if (want != segments[i]) {
        match = false;
      }
    }
    if (!match) continue;
    if (route.method == request.method) {
      request.params = std::move(params);
      return route.handler(request);
    }
    if (allowed.find(route.method) == std::string::npos) allowed += route.method + ", ";
  }
  if (request.method == "OPTIONS") {
    Response response;
    response.status = 204;
    return response;
  }
  if (allowed.empty()) return error_response(404, "no such endpoint");
  Response response = error_response(405, "method not allowed");
  response.headers.emplace_back("Allow", allowed + "OPTIONS");
  return response;
}

namespace {

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

using Clock = std::chrono::steady_clock;

int remaining_ms(Clock::time_point deadline) {
  const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
  return left.count() > 0 ? static_cast<int>(left.count()) : 0;
}

/* Waits for the socket; false on a timeout, an error or a hang-up without data. */
bool wait_for(int fd, short events, int timeout_ms) {
  pollfd entry{fd, events, 0};
  int ready;
  do {
    ready = poll(&entry, 1, timeout_ms);
  } while (ready < 0 && errno == EINTR);
  return ready > 0 && (entry.revents & (events | POLLHUP)) != 0;
}

void send_all(int fd, const std::string &data, int timeout_ms) {
  size_t sent = 0;
  while (sent < data.size()) {
    if (!wait_for(fd, POLLOUT, timeout_ms)) return;
    const ssize_t n = send(fd, data.data() + sent, data.size() - sent, kSendFlags);
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
    if (n <= 0) return;
    sent += static_cast<size_t>(n);
  }
}

} // namespace

Server::Server(Handler handler, ServerOptions options)
    : handler_(std::move(handler)), options_(options) {}

Server::~Server() { stop(); }

bool Server::start() {
  if (listen_fd_ >= 0) return false;
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return false;
  const int yes = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(options_.port);
  address.sin_addr.s_addr = htonl(options_.loopback_only ? INADDR_LOOPBACK : INADDR_ANY);
  socklen_t length = sizeof(address);
  if (bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
      listen(fd, 16) != 0 ||
      getsockname(fd, reinterpret_cast<sockaddr *>(&address), &length) != 0) {
    close(fd);
    return false;
  }
  listen_fd_ = fd;
  port_ = ntohs(address.sin_port);
  stopping_ = false;
  accept_thread_ = std::thread([this] { accept_loop(); });
  for (int i = 0; i < options_.workers; i++) workers_.emplace_back([this] { worker_loop(); });
  return true;
}

void Server::stop() {
  if (listen_fd_ < 0) return;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
  }
  wake_.notify_all();
  accept_thread_.join();
  for (std::thread &worker : workers_) worker.join();
  workers_.clear();
  for (const int fd : pending_) close(fd);
  pending_.clear();
  close(listen_fd_);
  listen_fd_ = -1;
}

void Server::accept_loop() {
  while (!stopping_) {
    /* a short poll instead of a blocking accept: closing the socket from
     * another thread does not wake accept() on every system */
    if (!wait_for(listen_fd_, POLLIN, 100)) continue;
    const int fd = accept(listen_fd_, nullptr, nullptr);
    if (fd < 0) continue;
#ifdef SO_NOSIGPIPE
    const int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#endif
    bool queued = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (pending_.size() < options_.max_pending) {
        pending_.push_back(fd);
        queued = true;
      }
    }
    if (queued) {
      wake_.notify_one();
    } else {
      send_all(fd, serialize_response(error_response(503, "server busy")), 200);
      close(fd);
    }
  }
}

void Server::worker_loop() {
  while (true) {
    int fd;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [this] { return stopping_ || !pending_.empty(); });
      if (stopping_) return;
      fd = pending_.front();
      pending_.pop_front();
    }
    serve(fd);
    close(fd);
  }
}

void Server::serve(int fd) {
  const auto deadline = Clock::now() + std::chrono::milliseconds(options_.request_timeout_ms);
  std::string data;
  Request request;
  ParseResult result;
  char buffer[4096];
  while (true) {
    result = parse_request(data, options_.limits, request);
    if (result.state != ParseState::Incomplete) break;
    const int wait = std::min(options_.io_timeout_ms, remaining_ms(deadline));
    if (stopping_ || wait == 0 || !wait_for(fd, POLLIN, wait)) {
      /* nothing sent at all is a probe or a dropped connection: no reply */
      if (!data.empty()) result = {ParseState::Error, 408, "request timed out"};
      break;
    }
    const ssize_t n = recv(fd, buffer, sizeof(buffer), 0);
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
    if (n <= 0) return; /* the client left before finishing the request */
    data.append(buffer, static_cast<size_t>(n));
  }
  if (result.state == ParseState::Incomplete) return;
  const Response response = result.state == ParseState::Complete
                                ? handler_(request)
                                : error_response(result.status, result.reason);
  send_all(fd, serialize_response(response), options_.io_timeout_ms);
  /* tell the client we are done, then drain what it may still be sending so
   * the close does not reset the connection before it reads the reply */
  shutdown(fd, SHUT_WR);
  for (int i = 0; i < 8 && wait_for(fd, POLLIN, 50); i++)
    if (recv(fd, buffer, sizeof(buffer), 0) <= 0) break;
}

} // namespace memdbg::http
