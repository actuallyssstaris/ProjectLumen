#pragma once

/* Remote control web server (Toolbox > Connect from PC & Phone): the API the
   handlers in util/source/connect/api use. Core: util/source/connect/. */

#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

struct cJSON;

namespace web {

enum class Method { Get, Post, Put, Patch, Delete, Head };

struct Conn; /* the server's connection state, opaque to handlers */

struct Request {
  Method method = Method::Get;
  std::string path; /* raw path without the query, e.g. "/api/v1/logs/a%20b" */
  std::map<std::string, std::string> params;  /* {name} segments, decoded */
  std::map<std::string, std::string> query;   /* decoded; last value wins */
  std::map<std::string, std::string> headers; /* names lower case */
  std::string body;      /* JSON bodies (<= 64 KiB); empty for Streamed */
  int body_fd = -1;      /* Streamed: the socket; read it with read_body() */
  long long content_length = 0;
  std::string client_ip;
  bool authed = false;   /* no PIN set, or a valid session cookie */
  bool approved = false; /* this session has a fresh TV approval */
  bool device_trusted = false;
  std::string device_id;
  std::string session_id; /* "" = no session; a secret, never log it */
  Conn *conn = nullptr;
};

struct Response {
  int status = 200;
  std::string content_type = "application/json";
  std::string body;
  std::vector<std::pair<std::string, std::string>> headers;
  /* A file sent instead of body: file_length bytes from file_offset of an
     open fd, which the server closes after sending (big videos, Range). */
  int file_fd = -1;
  long long file_offset = 0, file_length = 0;
};

using Handler = std::function<void(Request &, Response &)>;

/* Guards combine. Authed: valid session when a PIN is set (else open).
   Mutating: X-AK: 1 and a matching Origin (the server also demands this on
   every non-GET/HEAD method). Dangerous: implies Authed|Mutating, and needs a
   PIN set or a TV approval of this session, else 403 approval_required.
   Streamed: the body is not read; Content-Length 1..64 MiB, read_body().
   Large (with Streamed): no 64 MiB cap; the handler checks size and space.
   Empty (with Streamed): "Content-Length: 0" is a body too (an empty file). */
enum Guard : unsigned {
  Public = 0, Authed = 1, Mutating = 2, Dangerous = 4, Streamed = 8, Large = 16, Empty = 32
};

/* Register before the server starts (register_api_routes). Pattern segments
   "{name}" match one non-empty segment; literal segments win over {name}.
   GET routes also answer HEAD. */
void route(Method, const char *pattern, unsigned guards, Handler);

/* Defined by the API module; the server calls it once before the first start. */
void register_api_routes();

/* {"data":<data>}; takes ownership of data (nullptr = null). */
void ok(Response &, struct cJSON *data, int status = 200);
/* {"error":{"code","message"}} */
void fail(Response &, int status, const char *code, const char *message);

/* Streamed bodies: reads up to n bytes; *got = 0 at the end of the body.
   false on timeout, disconnect or server stop (then answer and return). */
bool read_body(Request &, void *buf, size_t n, size_t *got);

/* To every open /api/v1/events stream: "event: <event>\ndata: <json>". */
void sse_broadcast(const char *event, const std::string &json);
/* Open event streams right now (live tickers idle at 0). */
int sse_stream_count();

/* Sessions (POST/DELETE/GET /api/v1/session fill the whole response).
   login: body {"pin":"1234"}; no PIN set = always a session.
   200 {"data":{"authed":true,"pin":bool}} + Set-Cookie; 400 bad_request;
   401 wrong_pin; 429 locked / rate_limited + Retry-After + error.retry_in. */
void session_login(Request &, Response &);
void session_logout(Request &, Response &); /* 200 {"data":{"authed":false}} */
/* 200 {"data":{"authed","pin","approved","approval_expires_in"}} */
void session_info(Request &, Response &);
bool pin_set();
/* Toolbox "Access without approval" is on: Request.approved is true for
   every authed request, without a TV dialog. */
bool trust_all();
/* A TV approval for this session (no-op for an unknown id). */
void session_approve(const std::string &session_id, int ttl_seconds);

} // namespace web
