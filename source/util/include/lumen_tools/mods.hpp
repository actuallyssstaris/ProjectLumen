/* The mods engine. Like the cheats engine, but for game files.
 *
 *   /data/lumen/mods/<TITLEID>/<mod>/mod.json    name, version, author, about
 *   /data/lumen/mods/<TITLEID>/<mod>/files/...   files laid out like app0
 *   /data/lumen/mods/<TITLEID>/enabled.json      the mods that are on, in order
 *
 * Applying a game stages the files of its enabled mods, later ones winning. */
#pragma once

#include <string>

namespace lumen::mods {

/* {"games": [{"id", "mods": [{"id", "name", "version", "author", "about",
 *  "files", "enabled"}]}]} */
std::string list_json();
/* argument is "<TITLEID>/<mod>". Applies the game again. */
bool toggle(const std::string &argument);
/* Stages the files for one game. False on a bad title id. */
bool apply(const std::string &titleid);

} // namespace lumen::mods
