/* The Memory Debugger inside the HEN's Connect server: its requests come in
 * under /api/v1/memdbg/... and leave in the site's envelope ({"data": ...} or
 * {"error": {"code", "message"}}). The pure part, testable on the host;
 * util/source/connect/api/memdbg.cpp does the wiring. */
#pragma once

#include "server/http.hpp"

#include <string>
#include <string_view>

namespace memdbg::site {

constexpr std::string_view kPrefix = "/api/v1/memdbg";

/* "/api/v1/memdbg/scan/first" -> "/api/v1/scan/first"; empty when the path
 * is not under the prefix. */
std::string api_path(std::string_view site_path);

/* The site's error code for a status of the Memory Debugger API. */
const char *error_code(int status);

/* The API's reply in the site's envelope: status kept, body wrapped. */
http::Response to_site(const http::Response &reply);

} // namespace memdbg::site
