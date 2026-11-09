/* HTTP/1.1 request heads in, response heads out. Strict: anything odd is an
   error answer, never a guess. */
#include "connect/server_internal.hpp"

#include <cJSON.hpp>
#include <onion_cjson.hpp>

#include <cstdio>
#include <cstring>
#include <strings.h>

namespace web {
namespace {

constexpr size_t kMaxTarget = 2048;
constexpr int kMaxHeaders = 64;

bool is_tchar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
         std::strchr("!#$%&'*+-.^_`|~", c) != nullptr;
}

HeadResult error(int status, const char *code) {
  HeadResult r;
  r.status = status;
  r.code = code;
  r.keep_alive = false;
  return r;
}

std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
    s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
    s.remove_suffix(1);
  return s;
}

bool parse_method(std::string_view m, Method &out) {
  static const struct {
    const char *name;
    Method method;
  } kMethods[] = {{"GET", Method::Get},     {"POST", Method::Post},
                  {"PUT", Method::Put},     {"PATCH", Method::Patch},
                  {"DELETE", Method::Delete}, {"HEAD", Method::Head}};
  for (const auto &k : kMethods)
    if (m == k.name) {
      out = k.method;
      return true;
    }
  return false;
}

bool parse_query(std::string_view q, std::map<std::string, std::string> &out) {
  while (!q.empty()) {
    const size_t amp = q.find('&');
    const std::string_view pair = q.substr(0, amp);
    q = amp == std::string_view::npos ? std::string_view{} : q.substr(amp + 1);
    if (pair.empty())
      continue;
    const size_t eq = pair.find('=');
    std::string key, value;
    if (!url_decode(pair.substr(0, eq), key, true) ||
        (eq != std::string_view::npos && !url_decode(pair.substr(eq + 1), value, true)))
      return false;
    out[key] = value;
  }
  return true;
}

} // namespace

size_t head_length(const char *buf, size_t len) {
  for (size_t i = 3; i < len; ++i)
    if (buf[i] == '\n' && buf[i - 1] == '\r' && buf[i - 2] == '\n' && buf[i - 3] == '\r')
      return i + 1;
  return 0;
}

bool url_decode(std::string_view in, std::string &out, bool plus_is_space) {
  out.clear();
  for (size_t i = 0; i < in.size(); ++i) {
    char c = in[i];
    if (c == '%') {
      if (i + 2 >= in.size())
        return false;
      const auto hex = [](char h) {
        return h >= '0' && h <= '9' ? h - '0'
               : h >= 'a' && h <= 'f' ? h - 'a' + 10
               : h >= 'A' && h <= 'F' ? h - 'A' + 10
                                      : -1;
      };
      const int hi = hex(in[i + 1]), lo = hex(in[i + 2]);
      if (hi < 0 || lo < 0)
        return false;
      c = static_cast<char>(hi * 16 + lo);
      i += 2;
    } else if (c == '+' && plus_is_space) {
      c = ' ';
    }
    if (c == '\0')
      return false;
    out += c;
  }
  return true;
}

HeadResult parse_head(std::string_view head, Request &out) {
  const size_t line_end = head.find("\r\n");
  const std::string_view line = head.substr(0, line_end);
  std::string_view rest =
      line_end == std::string_view::npos ? std::string_view{} : head.substr(line_end + 2);

  /* METHOD SP target SP HTTP/1.x */
  const size_t sp1 = line.find(' ');
  const size_t sp2 = sp1 == std::string_view::npos ? sp1 : line.find(' ', sp1 + 1);
  if (sp1 == std::string_view::npos || sp2 == std::string_view::npos ||
      line.find(' ', sp2 + 1) != std::string_view::npos)
    return error(400, "bad_request");
  const std::string_view method = line.substr(0, sp1);
  const std::string_view target = line.substr(sp1 + 1, sp2 - sp1 - 1);
  const std::string_view version = line.substr(sp2 + 1);
  if (method.empty() || target.empty())
    return error(400, "bad_request");
  if (version != "HTTP/1.1" && version != "HTTP/1.0")
    return version.substr(0, 5) == "HTTP/" ? error(505, "http_version")
                                           : error(400, "bad_request");
  if (!parse_method(method, out.method)) {
    for (char c : method)
      if (!is_tchar(c))
        return error(400, "bad_request");
    return error(501, "not_implemented");
  }
  if (target.size() > kMaxTarget || target[0] != '/')
    return error(400, "bad_request");
  for (char c : target)
    if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7f)
      return error(400, "bad_request");

  const size_t qmark = target.find('?');
  out.path = std::string(target.substr(0, qmark));
  out.query.clear();
  if (qmark != std::string_view::npos && !parse_query(target.substr(qmark + 1), out.query))
    return error(400, "bad_request");
  std::string decoded;
  if (!url_decode(out.path, decoded, false))
    return error(400, "bad_request");
  for (size_t at = 0; at < decoded.size();) { /* no ".." segments */
    const size_t slash = decoded.find('/', at);
    const std::string_view seg = std::string_view(decoded).substr(
        at, slash == std::string::npos ? std::string::npos : slash - at);
    if (seg == "..")
      return error(400, "bad_request");
    if (slash == std::string::npos)
      break;
    at = slash + 1;
  }

  out.headers.clear();
  int count = 0;
  bool have_length = false;
  while (!rest.empty()) {
    const size_t end = rest.find("\r\n");
    const std::string_view h = rest.substr(0, end);
    rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 2);
    if (h.empty())
      break;
    if (++count > kMaxHeaders)
      return error(431, "headers_too_large");
    const size_t colon = h.find(':');
    if (colon == 0 || colon == std::string_view::npos)
      return error(400, "bad_request"); /* also obs-fold lines (start with a space) */
    std::string name(h.substr(0, colon));
    for (char &c : name) {
      if (!is_tchar(c))
        return error(400, "bad_request");
      if (c >= 'A' && c <= 'Z')
        c = static_cast<char>(c - 'A' + 'a');
    }
    const std::string_view value = trim(h.substr(colon + 1));
    for (char c : value)
      if ((static_cast<unsigned char>(c) < 0x20 && c != '\t') || c == 0x7f)
        return error(400, "bad_request");
    auto it = out.headers.find(name);
    if (it == out.headers.end()) {
      out.headers.emplace(name, std::string(value));
    } else if (name == "content-length" || name == "host" || name == "x-ak") {
      return error(400, "bad_request");
    } else {
      it->second += name == "cookie" ? "; " : ", ";
      it->second += value;
    }
    if (name == "content-length")
      have_length = true;
  }

  HeadResult r;
  if (out.headers.count("transfer-encoding"))
    return error(501, "not_implemented"); /* we always want a Content-Length */
  out.content_length = 0;
  if (have_length) {
    const std::string &cl = out.headers["content-length"];
    if (cl.empty() || cl.size() > 18)
      return error(cl.empty() ? 400 : 413, cl.empty() ? "bad_request" : "payload_too_large");
    for (char c : cl) {
      if (c < '0' || c > '9')
        return error(400, "bad_request");
      out.content_length = out.content_length * 10 + (c - '0');
    }
  }
  const bool http10 = version == "HTTP/1.0";
  if (http10 && !out.headers.count("host"))
    out.headers["host"] = "";
  if (!http10 && !out.headers.count("host"))
    return error(400, "bad_request");
  const auto conn = out.headers.find("connection");
  std::string conn_value;
  if (conn != out.headers.end())
    for (char c : conn->second)
      conn_value += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
  r.keep_alive = http10 ? conn_value.find("keep-alive") != std::string::npos
                        : conn_value.find("close") == std::string::npos;
  const auto expect = out.headers.find("expect");
  if (expect != out.headers.end()) {
    if (strcasecmp(expect->second.c_str(), "100-continue") != 0)
      return error(417, "bad_request");
    r.expect_continue = !http10;
  }
  return r;
}

std::string cookie_value(const std::string &cookie_header, std::string_view name) {
  std::string_view rest = cookie_header;
  while (!rest.empty()) {
    const size_t semi = rest.find(';');
    const std::string_view pair = trim(rest.substr(0, semi));
    rest = semi == std::string_view::npos ? std::string_view{} : rest.substr(semi + 1);
    const size_t eq = pair.find('=');
    if (eq != std::string_view::npos && trim(pair.substr(0, eq)) == name)
      return std::string(trim(pair.substr(eq + 1)));
  }
  return {};
}

const char *status_text(int status) {
  switch (status) {
  case 100: return "Continue";
  case 200: return "OK";
  case 201: return "Created";
  case 202: return "Accepted";
  case 204: return "No Content";
  case 206: return "Partial Content";
  case 304: return "Not Modified";
  case 400: return "Bad Request";
  case 401: return "Unauthorized";
  case 403: return "Forbidden";
  case 404: return "Not Found";
  case 405: return "Method Not Allowed";
  case 408: return "Request Timeout";
  case 409: return "Conflict";
  case 410: return "Gone";
  case 411: return "Length Required";
  case 413: return "Content Too Large";
  case 415: return "Unsupported Media Type";
  case 416: return "Range Not Satisfiable";
  case 417: return "Expectation Failed";
  case 422: return "Unprocessable Content";
  case 423: return "Locked";
  case 429: return "Too Many Requests";
  case 431: return "Request Header Fields Too Large";
  case 500: return "Internal Server Error";
  case 501: return "Not Implemented";
  case 503: return "Service Unavailable";
  case 504: return "Gateway Timeout";
  case 505: return "HTTP Version Not Supported";
  default: return status >= 500 ? "Error" : status >= 400 ? "Client Error" : "OK";
  }
}

const char *method_name(Method m) {
  switch (m) {
  case Method::Get: return "GET";
  case Method::Post: return "POST";
  case Method::Put: return "PUT";
  case Method::Patch: return "PATCH";
  case Method::Delete: return "DELETE";
  case Method::Head: return "HEAD";
  }
  return "GET";
}

std::string serialize_head(const Response &res, long long content_length, bool keep_alive) {
  char line[96];
  std::snprintf(line, sizeof(line), "HTTP/1.1 %d %s\r\n", res.status, status_text(res.status));
  std::string out = line;
  bool has_cache = false;
  for (const auto &h : res.headers) {
    /* a handler's header must not split the response */
    if (h.first.find_first_of("\r\n:") != std::string::npos ||
        h.second.find_first_of("\r\n") != std::string::npos)
      continue;
    if (strcasecmp(h.first.c_str(), "cache-control") == 0)
      has_cache = true;
    out += h.first + ": " + h.second + "\r\n";
  }
  if (!res.content_type.empty() && res.content_type.find_first_of("\r\n") == std::string::npos)
    out += "Content-Type: " + res.content_type + "\r\n";
  if (content_length >= 0)
    out += "Content-Length: " + std::to_string(content_length) + "\r\n";
  if (!has_cache)
    out += "Cache-Control: no-store\r\n";
  out += "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n"
         "Referrer-Policy: no-referrer\r\n";
  out += keep_alive ? "Connection: keep-alive\r\n\r\n" : "Connection: close\r\n\r\n";
  return out;
}

std::string error_json(const char *code, const char *message) {
  cJSON *root = cJSON_CreateObject();
  cJSON *err = cJSON_AddObjectToObject(root, "error");
  cJSON_AddStringToObject(err, "code", code ? code : "error");
  cJSON_AddStringToObject(err, "message", message ? message : "");
  return onion_cjson::print_owned(root);
}

void ok(Response &res, cJSON *data, int status) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddItemToObject(root, "data", data ? data : cJSON_CreateNull());
  res.status = status;
  res.content_type = "application/json";
  res.body = onion_cjson::print_owned(root);
}

void fail(Response &res, int status, const char *code, const char *message) {
  res.status = status;
  res.content_type = "application/json";
  res.body = error_json(code, message);
}

} // namespace web
