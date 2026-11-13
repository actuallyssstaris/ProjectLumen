#pragma once
/* Themes: the .ztheme model shared by ShellUI and util. Format by Zhi
   (ZhiThemes); see docs/themes.md. */
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace AkThemes {

enum class Type : uint8_t { Bool, Num, Color, Choice, Text, File };
enum class Asset : uint8_t { None, Wallpapers, Icons, Fonts, Avatars };
enum Flag : uint32_t {
  kSupported = 1u << 0, /* applied by AniketosHEN this round */
  kOurs = 1u << 1,      /* aniketos_*: not in ZhiThemes, shown with the mark */
  kPersonal = 1u << 2,  /* blanked in packs */
  kNative = 1u << 3,    /* applied by ThemeLook */
  kJs = 1u << 4,        /* sent to the page scripts */
};
struct Field {
  const char *key;
  Type type;
  const char *stock;   /* as written in a file: "106", "true", "''", "'#ffffff'" */
  const char *group;   /* Zhi's section ("row", "tabs", ...) or "aniketos" */
  double min, max;     /* Num only */
  uint32_t flags;
  Asset asset;         /* File only */
  const char *choices; /* Choice only: "|left|center|right" ("" first = empty allowed) */
};
const std::vector<Field> &Fields();
const Field *FindField(std::string_view key);

struct Entry {
  std::string key;
  std::string raw; /* the value as written: 150, true, 'text' */
};
struct ParseReport {
  int taken = 0, unsafe = 0, clamped = 0, unknown = 0, bad_tokens = 0;
  /* "key: why" for the first refused values (at most 16), for the log */
  std::vector<std::string> notes;
};

struct Theme {
  std::string name;           /* file name without .ztheme */
  std::vector<Entry> values;  /* catalog fields present in the file + kept unknown keys */
  std::vector<Entry> tokens;  /* TOKENS: key without quotes, raw value */

  const std::string *Raw(std::string_view key) const; /* nullptr when missing */
  bool Bool(std::string_view key) const;              /* stock when missing */
  double Num(std::string_view key) const;
  std::string Str(std::string_view key) const;        /* unquoted UTF-8 */
  /* typed check of one value (raw as in a file); false + *error leaves the theme unchanged */
  bool Set(std::string_view key, std::string_view raw, std::string *error);
  void Reset(std::string_view key); /* back to stock (removes the entry) */
};

constexpr size_t kMaxThemeFile = 2u << 20;
extern const char kCredit[];   /* "ZhiThemes by Zhi - modified for AniketosHEN" */
extern const char kZhiUrl[];   /* "https://github.com/itsRealZhi/ZhiThemes" */

bool Parse(std::string_view text, Theme *out, ParseReport *report, std::string *error);
std::string Serialize(const Theme &theme, bool pack);
/* "{tileSize:150,tabsColor:'#2fd0e6',...}": every kSupported|kJs field with its
   effective value, strings JS-escaped (\uXXXX), the result pure ASCII. */
std::string JsValues(const Theme &theme);
/* 'text' for a Text/File/Color value from user input: drops ' \ and control
   characters, cuts at 80 bytes on a UTF-8 boundary. */
std::string Quote(std::string_view text);
bool ValidThemeName(std::string_view name);
/* Names a fixed Connect route uses (/themes/fields, /themes/layout, ...):
   no theme may have them (contract r2, F11c). */
bool ReservedThemeName(std::string_view name);
bool ValidAssetName(std::string_view name);
bool ValidTitleId(std::string_view id);

} // namespace AkThemes
