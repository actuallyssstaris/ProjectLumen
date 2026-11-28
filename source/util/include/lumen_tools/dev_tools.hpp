/* Data for the Developer Center and Library pages. */
#pragma once

#include <string>

namespace lumen::dev_tools {

/* {"procs": [{"pid", "name", "rss_kb"}]}, biggest first. */
std::string processes_json();
/* which is lumen, util, shellui or crash. {"path", "lines": [...]} */
std::string log_tail_json(const std::string &which, int lines);
/* {"apps": [{"id", "title", "version", "platform"}]}, sorted by title. */
std::string library_json();

} // namespace lumen::dev_tools
