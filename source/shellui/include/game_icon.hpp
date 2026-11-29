/* A game's own icon for Toolbox rows, or the fallback when it has none. */
#pragma once

#include <string>
#include <unistd.h>

inline std::string game_icon_or(const std::string &title_id,
                                const char *fallback) {
  const std::string icon = "/user/appmeta/" + title_id + "/icon0.png";
  return access(icon.c_str(), R_OK) == 0 ? icon : std::string(fallback);
}
