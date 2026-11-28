/* The Apps store. It reads a catalog in ProsperoStore's API format and
 * installs zip apps into /data/homebrew. One install runs at a time. */
#pragma once

#include <string>

namespace lumen::app_store {

/* The featured apps first, then the rest. {"apps": [...], "error"} */
std::string list_json();
/* id is the catalog id. False when an install already runs. */
bool install(const std::string &id);
/* {"state": idle|running|ok|error, "id", "progress", "error"} */
std::string status_json();
/* Puts back the copy an update replaced. */
bool rollback(const std::string &titleid);

} // namespace lumen::app_store
