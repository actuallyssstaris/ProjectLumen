#pragma once
/* Themes: helpers shared by ztheme.cpp and theme_store.cpp only. */
#include "aniketos_themes/ztheme.hpp"

#include <string>
#include <string_view>

namespace AkThemes::Internal {

/* The ZhiThemes import reads absolute values that point into the ZhiThemes
   folder (`zhi_prefix`, e.g. "/data/ZhiThemes/"), so it can copy those files
   and rewrite the values to bare names. Everyone else uses Parse(). */
bool ParseWith(std::string_view text, Theme *out, ParseReport *report,
               std::string *error, std::string_view zhi_prefix);

/* `'text'` -> text; anything else is returned as it is. */
std::string Unquote(std::string_view raw);

/* The last path component of a File value ("" when it has none). */
std::string_view BaseName(std::string_view value);

/* Themes r2 (contract r2 3.4, F1): a file name whose extension fits the
   kind (wallpapers .mp4 .m4v .png .jpg .jpeg; icons .png; fonts .ttf .otf;
   avatars .png .jpg .jpeg .gif), case-insensitive. */
bool MediaExtension(Asset kind, std::string_view name);

/* Themes r2: for an absolute "/data/AniketosHEN/<folder>/<file>" value, the
   <folder> when it is one of the kind's media folders and <file> has a
   fitting extension; "" otherwise. Pure text: the caller still confines the
   resolved path (links) to that folder. */
std::string MediaFolder(Asset kind, std::string_view value);

} // namespace AkThemes::Internal
