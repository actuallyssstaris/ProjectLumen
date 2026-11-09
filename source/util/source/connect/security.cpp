/* Who may talk to the API: Host check against DNS rebinding, X-AK + Origin on
   writes (a custom header forces a CORS preflight we never approve), guards,
   and a per-IP limit for logins. */
#include "connect/server_internal.hpp"

#include <strings.h>

namespace web {
namespace {

std::string lower(std::string_view s) {
  std::string out(s);
  for (char &c : out)
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  return out;
}

bool ends_with(const std::string &s, std::string_view tail) {
  return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

bool is_ipv4(const std::string &h) {
  int parts = 0, digits = 0;
  for (char c : h) {
    if (c == '.') {
      if (!digits)
        return false;
      ++parts;
      digits = 0;
    } else if (c >= '0' && c <= '9' && digits < 3) {
      ++digits;
    } else {
      return false;
    }
  }
  return digits && parts == 3;
}

} // namespace

bool host_allowed(std::string_view host) {
  if (host.empty())
    return true; /* HTTP/1.0 without Host: no browser, no rebinding */
  if (host.front() == '[')
    return host.find(']') != std::string_view::npos; /* IPv6 literal */
  const size_t colon = host.find(':');
  if (colon != std::string_view::npos) {
    const std::string_view port = host.substr(colon + 1);
    if (port.empty() || port.size() > 5 || port.find_first_not_of("0123456789") != std::string_view::npos)
      return false;
    host = host.substr(0, colon);
  }
  std::string h = lower(host);
  if (!h.empty() && h.back() == '.')
    h.pop_back();
  if (h.empty() || h.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-.") != std::string::npos)
    return false;
  if (is_ipv4(h) || h.find('.') == std::string::npos)
    return true;
  for (const char *tail : {".localhost", ".local", ".lan", ".home", ".home.arpa", ".internal"})
    if (ends_with(h, tail))
      return true;
  return false;
}

bool origin_matches(std::string_view origin, std::string_view host) {
  constexpr std::string_view kScheme = "http://";
  return origin.size() > kScheme.size() && lower(origin.substr(0, kScheme.size())) == kScheme &&
         lower(origin.substr(kScheme.size())) == lower(host);
}

int check_guards(const Request &req, unsigned guards, bool pin_is_set, const char **code) {
  if (guards & Dangerous)
    guards |= Authed | Mutating;
  const auto header = [&req](const char *name) -> const std::string * {
    const auto it = req.headers.find(name);
    return it == req.headers.end() ? nullptr : &it->second;
  };
  const std::string *host = header("host");
  if (!host_allowed(host ? *host : std::string_view{})) {
    *code = "forbidden_host";
    return 403;
  }
  /* Any web page can fire GETs here (<img>, EventSource): without a PIN they
     pass Authed and each queues ShellUI work on the UI thread. */
  if (const std::string *site = header("sec-fetch-site"); site && *site == "cross-site") {
    *code = "forbidden";
    return 403;
  }
  if ((guards & Authed) && pin_is_set && !req.authed) {
    *code = "unauthorized";
    return 401;
  }
  if ((guards & Mutating) || (req.method != Method::Get && req.method != Method::Head)) {
    const std::string *ak = header("x-ak");
    const std::string *origin = header("origin");
    if (!ak || *ak != "1" || (origin && !origin_matches(*origin, host ? *host : ""))) {
      *code = "forbidden";
      return 403;
    }
  }
  if ((guards & Dangerous) && !pin_is_set && !req.approved) {
    *code = "approval_required";
    return 403;
  }
  return 0;
}

bool RateLimiter::allow(const std::string &ip, time_t now, int &retry_in) {
  std::lock_guard<std::mutex> g(mu_);
  Entry *slot = nullptr;
  for (Entry &e : entries_)
    if (!e.ip.empty() && e.ip == ip)
      slot = &e;
  if (!slot) {
    slot = &entries_[0];
    for (Entry &e : entries_)
      if (e.start < slot->start)
        slot = &e;
    *slot = Entry{ip, now, 0};
  }
  if (now - slot->start >= window_)
    *slot = Entry{ip, now, 0};
  if (++slot->hits <= max_)
    return true;
  retry_in = static_cast<int>(slot->start + window_ - now);
  if (retry_in < 1)
    retry_in = 1;
  return false;
}

} // namespace web
