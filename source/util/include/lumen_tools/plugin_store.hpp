/* A small store of free open-source plugins. */
#pragma once

#include <string>

namespace lumen::plugin_store {

/* {"items":[{"id","name","author","license","kind","title","installed","version","state","error"}]} */
std::string list_json();
/* Downloads one plugin in the background. False when one already runs. */
bool get(const std::string &id);
/* Deletes an installed plugin. */
bool remove(const std::string &id);

} // namespace lumen::plugin_store
