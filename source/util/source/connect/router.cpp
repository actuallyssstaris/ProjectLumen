/* Method + path pattern -> handler. Segments are split on the raw path and
   decoded one by one, so an encoded '/' stays inside its parameter. */
#include "connect/server_internal.hpp"

namespace web {
namespace {

std::vector<std::string_view> split(std::string_view path) {
  std::vector<std::string_view> out;
  if (!path.empty() && path.front() == '/')
    path.remove_prefix(1);
  while (true) {
    const size_t slash = path.find('/');
    out.push_back(path.substr(0, slash));
    if (slash == std::string_view::npos)
      break;
    path.remove_prefix(slash + 1);
  }
  return out;
}

bool is_param(const std::string &seg) {
  return seg.size() > 2 && seg.front() == '{' && seg.back() == '}';
}

} // namespace

void Router::add(Method method, const char *pattern, unsigned guards, Handler handler) {
  Route r{method, {}, guards, std::move(handler)};
  for (std::string_view seg : split(pattern))
    r.segments.emplace_back(seg);
  routes_.push_back(std::move(r));
}

Router::Match Router::match(Method method, std::string_view raw_path, const Route **route,
                            std::map<std::string, std::string> &params,
                            std::string &allow) const {
  const std::vector<std::string_view> segs = split(raw_path);
  const Route *best = nullptr;
  int best_literals = -1;
  bool path_known = false;
  allow.clear();
  for (const Route &r : routes_) {
    if (r.segments.size() != segs.size())
      continue;
    int literals = 0;
    bool fits = true;
    for (size_t i = 0; fits && i < segs.size(); ++i) {
      if (is_param(r.segments[i]))
        fits = !segs[i].empty();
      else if ((fits = r.segments[i] == segs[i]))
        ++literals;
    }
    if (!fits)
      continue;
    path_known = true;
    const bool same = r.method == method || (method == Method::Head && r.method == Method::Get);
    if (!same) {
      const char *name = method_name(r.method);
      if (allow.find(name) == std::string::npos)
        allow += (allow.empty() ? "" : ", ") + std::string(name);
      if (r.method == Method::Get && allow.find("HEAD") == std::string::npos)
        allow += ", HEAD";
      continue;
    }
    if (literals > best_literals) {
      best = &r;
      best_literals = literals;
    }
  }
  if (!best)
    return path_known ? Match::WrongMethod : Match::NotFound;
  params.clear();
  for (size_t i = 0; i < segs.size(); ++i) {
    if (!is_param(best->segments[i]))
      continue;
    std::string value;
    if (!url_decode(segs[i], value, false))
      return Match::NotFound;
    params[best->segments[i].substr(1, best->segments[i].size() - 2)] = value;
  }
  *route = best;
  return Match::Found;
}

Router &global_router() {
  static Router router;
  return router;
}

void route(Method method, const char *pattern, unsigned guards, Handler handler) {
  global_router().add(method, pattern, guards, std::move(handler));
}

} // namespace web
