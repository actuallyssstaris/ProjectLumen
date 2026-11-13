/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
/* Themes r2: the personal Home layout in /data/AniketosHEN/themes/layout.json
   (folders, game order, cover choices), shared by ShellUI, util and the host
   tests (themes contract r2, 3.1-3.3). The reading of Zhi's `folders`,
   `customTileChoice` and `customBgChoice` text follows his editor's
   foldParse / kChoices (theme/editor.html); the JSON file, its rules, the
   atomic writes and the folder edit helpers are AniketosHEN's. */
#include "aniketos_themes/layout.hpp"
#include "aniketos_themes/ztheme.hpp"

#include "onion_cjson.hpp"
#include <onion/fs.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace AkThemes::Layout {
namespace {

constexpr size_t kMaxFolders = 64, kMaxFolderTitles = 256, kMaxOrder = 512;
constexpr size_t kMaxCoverFiles = 4096;
constexpr const char *kCoverFormats[] = {"1x1", "2x3", "92x43", "logo"}; /* choices */
constexpr const char *kFileFormats[] = {"1x1", "2x3", "92x43", "16x9", "logo"};

std::atomic<unsigned> temp_counter{0};

bool fail(std::string *error, const std::string &why) {
  if (error)
    *error = why;
  return false;
}

void drop(Report *report, const std::string &path, const std::string &why) {
  if (!report)
    return;
  ++report->dropped;
  if (report->notes.size() < 64)
    report->notes.push_back(path + ": " + why);
}

/* Length of the UTF-8 sequence at text[i] (1..4), 0 when it is not one. */
size_t utf8_seq(std::string_view text, size_t i) {
  const unsigned char c = static_cast<unsigned char>(text[i]);
  size_t n = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
  if (!n || i + n > text.size())
    return 0;
  for (size_t k = 1; k < n; ++k)
    if ((static_cast<unsigned char>(text[i + k]) & 0xc0) != 0x80)
      return 0;
  if (n == 2 && c < 0xc2)
    return 0; /* overlong */
  if (n == 3) {
    const unsigned char d = static_cast<unsigned char>(text[i + 1]);
    if ((c == 0xe0 && d < 0xa0) || (c == 0xed && d >= 0xa0))
      return 0; /* overlong or a surrogate */
  }
  if (n == 4) {
    const unsigned char d = static_cast<unsigned char>(text[i + 1]);
    if ((c == 0xf0 && d < 0x90) || c > 0xf4 || (c == 0xf4 && d >= 0x90))
      return 0;
  }
  return n;
}

/* One quoted JS string: ASCII only, \uXXXX for everything else and for the
   characters that could end the string or a script (as ztheme.cpp's). */
void js_string(std::string &out, std::string_view text) {
  static const char kHex[] = "0123456789abcdef";
  auto unit = [&out](unsigned v) {
    out += "\\u";
    for (int shift = 12; shift >= 0; shift -= 4)
      out += kHex[(v >> shift) & 15];
  };
  out += '\'';
  for (size_t i = 0; i < text.size();) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    const size_t n = utf8_seq(text, i);
    if (!n) {
      unit(0xfffd);
      ++i;
      continue;
    }
    if (n == 1) {
      if (c < 0x20 || c == 0x7f || c == '\'' || c == '\\' || c == '<' || c == '>' || c == '"')
        unit(c);
      else
        out += char(c);
      ++i;
      continue;
    }
    unsigned cp = n == 2 ? (c & 0x1f) : n == 3 ? (c & 0x0f) : (c & 0x07);
    for (size_t k = 1; k < n; ++k)
      cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3f);
    if (cp >= 0x10000) {
      cp -= 0x10000;
      unit(0xd800 + (cp >> 10));
      unit(0xdc00 + (cp & 0x3ff));
    } else {
      unit(cp);
    }
    i += n;
  }
  out += '\'';
}

bool digit(char c) { return c >= '0' && c <= '9'; }

bool valid_color(std::string_view c) {
  if (c.size() != 7 || c[0] != '#')
    return false;
  for (size_t i = 1; i < 7; ++i)
    if (!(digit(c[i]) || (c[i] >= 'a' && c[i] <= 'f') || (c[i] >= 'A' && c[i] <= 'F')))
      return false;
  return true;
}

bool valid_icon(std::string_view icon) { return icon.empty() || ValidFolderIconName(icon); }

bool in_list(const char *const *list, size_t n, std::string_view value) {
  for (size_t i = 0; i < n; ++i)
    if (value == list[i])
      return true;
  return false;
}

bool choice_format(std::string_view fmt) { return in_list(kCoverFormats, std::size(kCoverFormats), fmt); }

/* A JSON integer in [lo, hi]. */
bool int_in(const cJSON *item, int lo, int hi, int *out) {
  if (!cJSON_IsNumber(item))
    return false;
  const double v = item->valuedouble;
  if (!std::isfinite(v) || v != std::floor(v) || v < lo || v > hi)
    return false;
  *out = static_cast<int>(v);
  return true;
}

Folder *find_folder(Data *d, std::string_view name) {
  for (Folder &f : d->folders)
    if (f.name == name)
      return &f;
  return nullptr;
}

/* Title ids of a JSON array: valid, no duplicates (also not in @taken),
   at most @max; every other entry is dropped with a note. */
std::vector<std::string> title_list(const cJSON *array, const std::string &path, size_t max,
                                    std::vector<std::string> *taken, Report *report) {
  std::vector<std::string> out;
  if (!array || cJSON_IsNull(array))
    return out;
  if (!cJSON_IsArray(array)) {
    drop(report, path, "not a list");
    return out;
  }
  int i = -1;
  const cJSON *item = nullptr;
  cJSON_ArrayForEach(item, array) {
    ++i;
    const std::string at = path + "[" + std::to_string(i) + "]";
    if (!cJSON_IsString(item) || !ValidTitleId(item->valuestring)) {
      drop(report, at, "not a title id");
      continue;
    }
    const std::string id = item->valuestring;
    if (std::find(out.begin(), out.end(), id) != out.end()) {
      drop(report, at, id + " is listed twice");
      continue;
    }
    if (taken && std::find(taken->begin(), taken->end(), id) != taken->end()) {
      drop(report, at, id + " is already in another folder");
      continue;
    }
    if (out.size() >= max) {
      drop(report, at, "more than " + std::to_string(max) + " titles");
      continue;
    }
    out.push_back(id);
    if (taken)
      taken->push_back(id);
  }
  return out;
}

void parse_folders(const cJSON *array, Data *d, Report *report) {
  if (!array || cJSON_IsNull(array))
    return;
  if (!cJSON_IsArray(array)) {
    drop(report, "folders", "not a list");
    return;
  }
  std::vector<std::string> taken;
  int i = -1;
  const cJSON *item = nullptr;
  cJSON_ArrayForEach(item, array) {
    ++i;
    const std::string at = "folders[" + std::to_string(i) + "]";
    if (!cJSON_IsObject(item)) {
      drop(report, at, "not an object");
      continue;
    }
    if (d->folders.size() >= kMaxFolders) {
      drop(report, at, "more than 64 folders");
      continue;
    }
    Folder f;
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(item, "name");
    if (!cJSON_IsString(name) || !ValidFolderName(name->valuestring)) {
      drop(report, at + ".name", "1 to 40 bytes, no control characters and none of ; : | , ' \" \\");
      continue;
    }
    f.name = name->valuestring;
    if (find_folder(d, f.name)) {
      drop(report, at + ".name", "another folder has this name");
      continue;
    }
    const cJSON *space = cJSON_GetObjectItemCaseSensitive(item, "space");
    if (space && !cJSON_IsNull(space)) {
      if (!cJSON_IsString(space) || (std::strcmp(space->valuestring, "game") != 0 &&
                                     std::strcmp(space->valuestring, "media") != 0)) {
        drop(report, at + ".space", "game or media");
        continue;
      }
      f.space = space->valuestring;
    }
    const cJSON *pos = cJSON_GetObjectItemCaseSensitive(item, "pos");
    if (pos && !cJSON_IsNull(pos) && !int_in(pos, 0, 100, &f.pos)) {
      drop(report, at + ".pos", "a whole number 0 to 100");
      continue;
    }
    const cJSON *icon = cJSON_GetObjectItemCaseSensitive(item, "icon");
    if (icon && !cJSON_IsNull(icon)) {
      if (!cJSON_IsString(icon) || !valid_icon(icon->valuestring)) {
        drop(report, at + ".icon", "empty or a .png name");
        continue;
      }
      f.icon = icon->valuestring;
    }
    const cJSON *color = cJSON_GetObjectItemCaseSensitive(item, "color");
    if (color && !cJSON_IsNull(color)) {
      if (!cJSON_IsString(color) || (*color->valuestring && !valid_color(color->valuestring))) {
        drop(report, at + ".color", "empty or #rrggbb");
        continue;
      }
      f.color = color->valuestring;
    }
    const cJSON *alpha = cJSON_GetObjectItemCaseSensitive(item, "alpha");
    if (alpha && !cJSON_IsNull(alpha)) {
      if (!cJSON_IsNumber(alpha) || !(alpha->valuedouble >= 0 && alpha->valuedouble <= 1)) {
        drop(report, at + ".alpha", "null or 0 to 1");
        continue;
      }
      f.alpha = alpha->valuedouble;
    }
    f.titles = title_list(cJSON_GetObjectItemCaseSensitive(item, "titles"), at + ".titles",
                          kMaxFolderTitles, &taken, report);
    d->folders.push_back(std::move(f));
  }
}

void parse_choices(const cJSON *obj, Data *d, Report *report) {
  if (!obj || cJSON_IsNull(obj))
    return;
  if (!cJSON_IsObject(obj)) {
    drop(report, "covers", "not an object");
    return;
  }
  const cJSON *title = nullptr;
  cJSON_ArrayForEach(title, obj) {
    const std::string at = std::string("covers.") + (title->string ? title->string : "");
    if (!title->string || !ValidTitleId(title->string)) {
      drop(report, at, "not a title id");
      continue;
    }
    if (!cJSON_IsObject(title)) {
      drop(report, at, "not an object");
      continue;
    }
    std::map<std::string, int> fmts;
    const cJSON *fmt = nullptr;
    cJSON_ArrayForEach(fmt, title) {
      int n = 0;
      if (!fmt->string || !choice_format(fmt->string)) {
        drop(report, at + "." + (fmt->string ? fmt->string : ""), "1x1, 2x3, 92x43 or logo");
        continue;
      }
      if (!int_in(fmt, 0, 999, &n)) {
        drop(report, at + "." + fmt->string, "a whole number 0 to 999");
        continue;
      }
      fmts[fmt->string] = n;
    }
    if (!fmts.empty())
      d->covers[title->string] = std::move(fmts);
  }
}

void parse_backgrounds(const cJSON *obj, Data *d, Report *report) {
  if (!obj || cJSON_IsNull(obj))
    return;
  if (!cJSON_IsObject(obj)) {
    drop(report, "backgrounds", "not an object");
    return;
  }
  const cJSON *title = nullptr;
  cJSON_ArrayForEach(title, obj) {
    const std::string at = std::string("backgrounds.") + (title->string ? title->string : "");
    int n = 0;
    if (!title->string || !ValidTitleId(title->string)) {
      drop(report, at, "not a title id");
      continue;
    }
    if (!int_in(title, 0, 999, &n)) {
      drop(report, at, "a whole number 0 to 999");
      continue;
    }
    d->backgrounds[title->string] = n;
  }
}

std::string temp_path(const std::string &dir) {
  return dir + "/layout." + std::to_string(getpid()) + "." +
         std::to_string(temp_counter.fetch_add(1)) + "." + std::to_string(long(time(nullptr)));
}

bool write_all(int fd, const char *data, size_t size) {
  while (size > 0) {
    const ssize_t n = write(fd, data, size);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      return false;
    data += n;
    size -= size_t(n);
  }
  return true;
}

/* Temp file in @tmp, fsync, rename over @path. */
bool write_atomic(const std::string &tmp, const std::string &path, const std::string &data,
                  std::string *error) {
  const std::string temp = temp_path(tmp);
  const int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644);
  if (fd < 0)
    return fail(error, std::string("cannot write a temp file: ") + strerror(errno));
  const bool good = write_all(fd, data.data(), data.size()) && fsync(fd) == 0;
  close(fd);
  if (!good || rename(temp.c_str(), path.c_str()) != 0) {
    unlink(temp.c_str());
    return fail(error, "cannot write " + path + " (disk full?)");
  }
  return true;
}

bool read_small(const std::string &path, size_t limit, std::string *out, bool *missing) {
  struct stat st {};
  *missing = lstat(path.c_str(), &st) != 0 && errno == ENOENT;
  if (*missing || !S_ISREG(st.st_mode) || size_t(st.st_size) > limit)
    return false;
  const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
  if (fd < 0)
    return false;
  out->assign(size_t(st.st_size), '\0');
  size_t got = 0;
  while (got < out->size()) {
    const ssize_t n = read(fd, &(*out)[got], out->size() - got);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      break;
    got += size_t(n);
  }
  close(fd);
  out->resize(got);
  return got == size_t(st.st_size);
}

std::string trim(std::string_view s) {
  const size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string_view::npos)
    return {};
  const size_t b = s.find_last_not_of(" \t\r\n");
  return std::string(s.substr(a, b - a + 1));
}

std::vector<std::string_view> split(std::string_view s, char sep) {
  std::vector<std::string_view> out;
  for (size_t at = 0;;) {
    const size_t next = s.find(sep, at);
    out.push_back(s.substr(at, next == std::string_view::npos ? std::string_view::npos : next - at));
    if (next == std::string_view::npos)
      return out;
    at = next + 1;
  }
}

std::string upper(std::string s) {
  for (char &c : s)
    if (c >= 'a' && c <= 'z')
      c = char(c - 'a' + 'A');
  return s;
}

/* JS parseInt / parseFloat on a trimmed field; false when it is not a number. */
bool leading_int(const std::string &s, long *out) {
  if (s.empty())
    return false;
  char *end = nullptr;
  const long v = std::strtol(s.c_str(), &end, 10);
  if (end == s.c_str())
    return false;
  *out = v;
  return true;
}
bool leading_double(const std::string &s, double *out) {
  if (s.empty())
    return false;
  char *end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  if (end == s.c_str() || !std::isfinite(v))
    return false;
  *out = v;
  return true;
}

/* A folder name from Zhi's text: his foldText already replaced ; : | , ' " \
   with spaces; control characters go too, cut at 40 bytes on a UTF-8 boundary. */
std::string zhi_folder_name(std::string_view text) {
  const std::string trimmed = trim(text);
  const std::string_view raw = trimmed;
  std::string out;
  for (size_t i = 0; i < raw.size();) {
    const size_t n = utf8_seq(raw, i);
    if (!n) {
      ++i;
      continue;
    }
    const char c = raw[i];
    if (n == 1 && (static_cast<unsigned char>(c) < 0x20 || c == 0x7f ||
                   std::strchr(";:|,'\"\\", c))) {
      out += ' ';
      ++i;
      continue;
    }
    if (out.size() + n > 40)
      break;
    out.append(raw.substr(i, n));
    i += n;
  }
  return trim(out);
}

/* Zhi's own mosaic icons are not copied: our editor makes its own. */
bool zhi_icon_usable(std::string_view icon) {
  return ValidFolderIconName(icon) && icon.substr(0, 10) != "zt_folder_";
}

} // namespace

bool ValidCoverName(std::string_view name) {
  /* ^[A-Z]{4}[0-9]{5}_(1x1|2x3|92x43|16x9|logo)_[1-9][0-9]{0,2}\.(png|jpg|jpeg|mp4)$ */
  if (name.size() < 9 + 1 || !ValidTitleId(name.substr(0, 9)) || name[9] != '_')
    return false;
  std::string_view rest = name.substr(10);
  const size_t us = rest.find('_');
  if (us == std::string_view::npos)
    return false;
  const std::string_view fmt = rest.substr(0, us);
  if (!in_list(kFileFormats, std::size(kFileFormats), fmt))
    return false;
  rest = rest.substr(us + 1);
  const size_t dot = rest.find('.');
  if (dot == std::string_view::npos || dot == 0 || dot > 3 || rest[0] == '0')
    return false;
  for (size_t i = 0; i < dot; ++i)
    if (!digit(rest[i]))
      return false;
  const std::string_view ext = rest.substr(dot + 1);
  if (ext == "png" || ext == "jpg" || ext == "jpeg")
    return true;
  return ext == "mp4" && fmt != "logo" && fmt != "92x43";
}

bool ValidFolderIconName(std::string_view name) {
  /* ^[A-Za-z0-9_-][A-Za-z0-9._-]{0,79}\.png$ */
  if (name.size() < 5 || name.size() > 84 || name.substr(name.size() - 4) != ".png")
    return false;
  const std::string_view stem = name.substr(0, name.size() - 4);
  auto ok = [](char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || digit(c) || c == '_' || c == '-' ||
           c == '.';
  };
  if (stem[0] == '.')
    return false;
  return std::all_of(stem.begin(), stem.end(), ok);
}

bool ValidFolderName(std::string_view name) {
  if (name.empty() || name.size() > 40 || name.front() == ' ' || name.back() == ' ')
    return false;
  for (size_t i = 0; i < name.size();) {
    const size_t n = utf8_seq(name, i);
    if (!n)
      return false;
    const char c = name[i];
    if (n == 1 && (static_cast<unsigned char>(c) < 0x20 || c == 0x7f || std::strchr(";:|,'\"\\", c)))
      return false;
    i += n;
  }
  return true;
}

bool Parse(std::string_view json, Data *out, Report *report, std::string *error) {
  if (json.size() > kMaxFile)
    return fail(error, "the layout is larger than 256 KiB");
  onion_cjson::Root root(json.data(), json.size());
  if (!cJSON_IsObject(root.get()))
    return fail(error, "not a JSON object");
  int format = 0;
  if (!int_in(cJSON_GetObjectItemCaseSensitive(root.get(), "format"), 1, 1, &format))
    return fail(error, "format: only format 1 is known");
  Data d;
  parse_folders(cJSON_GetObjectItemCaseSensitive(root.get(), "folders"), &d, report);
  const cJSON *icon = cJSON_GetObjectItemCaseSensitive(root.get(), "default_icon");
  if (icon && !cJSON_IsNull(icon)) {
    if (cJSON_IsString(icon) && valid_icon(icon->valuestring))
      d.default_icon = icon->valuestring;
    else
      drop(report, "default_icon", "empty or a .png name");
  }
  const cJSON *order = cJSON_GetObjectItemCaseSensitive(root.get(), "order");
  if (cJSON_IsObject(order)) {
    d.order_game = title_list(cJSON_GetObjectItemCaseSensitive(order, "game"), "order.game",
                              kMaxOrder, nullptr, report);
    d.order_media = title_list(cJSON_GetObjectItemCaseSensitive(order, "media"), "order.media",
                               kMaxOrder, nullptr, report);
  } else if (order && !cJSON_IsNull(order)) {
    drop(report, "order", "not an object");
  }
  parse_choices(cJSON_GetObjectItemCaseSensitive(root.get(), "covers"), &d, report);
  parse_backgrounds(cJSON_GetObjectItemCaseSensitive(root.get(), "backgrounds"), &d, report);
  /* other top-level keys (e.g. the API's "notes") are dropped silently */
  if (out)
    *out = std::move(d);
  return true;
}

std::string Serialize(const Data &data) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "format", 1);
  cJSON *folders = cJSON_AddArrayToObject(root, "folders");
  for (const Folder &f : data.folders) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "name", f.name.c_str());
    cJSON_AddStringToObject(o, "space", f.space.c_str());
    if (f.pos >= 0)
      cJSON_AddNumberToObject(o, "pos", f.pos);
    else
      cJSON_AddNullToObject(o, "pos");
    cJSON_AddStringToObject(o, "icon", f.icon.c_str());
    cJSON_AddStringToObject(o, "color", f.color.c_str());
    if (f.alpha >= 0)
      cJSON_AddNumberToObject(o, "alpha", f.alpha);
    else
      cJSON_AddNullToObject(o, "alpha");
    cJSON *titles = cJSON_AddArrayToObject(o, "titles");
    for (const std::string &t : f.titles)
      cJSON_AddItemToArray(titles, cJSON_CreateString(t.c_str()));
    cJSON_AddItemToArray(folders, o);
  }
  cJSON_AddStringToObject(root, "default_icon", data.default_icon.c_str());
  cJSON *order = cJSON_AddObjectToObject(root, "order");
  cJSON *game = cJSON_AddArrayToObject(order, "game");
  for (const std::string &t : data.order_game)
    cJSON_AddItemToArray(game, cJSON_CreateString(t.c_str()));
  cJSON *media = cJSON_AddArrayToObject(order, "media");
  for (const std::string &t : data.order_media)
    cJSON_AddItemToArray(media, cJSON_CreateString(t.c_str()));
  cJSON *covers = cJSON_AddObjectToObject(root, "covers");
  for (const auto &[title, fmts] : data.covers) {
    cJSON *o = cJSON_AddObjectToObject(covers, title.c_str());
    for (const auto &[fmt, n] : fmts)
      cJSON_AddNumberToObject(o, fmt.c_str(), n);
  }
  cJSON *bgs = cJSON_AddObjectToObject(root, "backgrounds");
  for (const auto &[title, n] : data.backgrounds)
    cJSON_AddNumberToObject(bgs, title.c_str(), n);
  return onion_cjson::print_owned(root, true) + "\n";
}

bool Read(const std::string &root, Data *out, Report *report, std::string *error) {
  std::string text;
  bool missing = false;
  if (!read_small(root + "/layout.json", kMaxFile, &text, &missing)) {
    if (missing) {
      if (out)
        *out = Data();
      return true;
    }
    return fail(error, "cannot read layout.json (not a file or larger than 256 KiB)");
  }
  return Parse(text, out, report, error);
}

bool Write(const std::string &root, const std::string &side, const Data &data,
           std::string *error) {
  if (side != "util" && side != "shellui")
    return fail(error, "unknown writer");
  const std::string text = Serialize(data);
  if (text.size() > kMaxFile)
    return fail(error, "the layout is larger than 256 KiB");
  const std::string tmp = root + "/.tmp/" + side;
  if (!mkdir_tree(tmp.c_str()))
    return fail(error, "cannot make the themes folder");
  const std::string path = root + "/layout.json";
  std::string previous;
  bool missing = false;
  if (read_small(path, kMaxFile, &previous, &missing)) {
    std::string ignored;
    if (!mkdir_tree((root + "/.backup").c_str()) ||
        !write_atomic(tmp, root + "/.backup/layout.json", previous, &ignored))
      return fail(error, "cannot keep a backup of the previous layout");
  }
  return write_atomic(tmp, path, text, error);
}

std::string ETag(const std::string &root) {
  struct stat st {};
  if (lstat((root + "/layout.json").c_str(), &st) != 0 || !S_ISREG(st.st_mode))
    return {};
  /* the inode too: every write is a rename, so two writes in one second differ */
  char out[96];
  std::snprintf(out, sizeof(out), "\"%lld-%lld-%llu\"", static_cast<long long>(st.st_mtime),
                static_cast<long long>(st.st_size), static_cast<unsigned long long>(st.st_ino));
  return out;
}

std::string Js(const Data &data) {
  std::string out = "{folders:[";
  for (size_t i = 0; i < data.folders.size(); ++i) {
    const Folder &f = data.folders[i];
    if (i)
      out += ',';
    out += "{name:";
    js_string(out, f.name);
    out += ",space:";
    js_string(out, f.space);
    out += ",pos:" + (f.pos >= 0 ? std::to_string(f.pos) : std::string("null"));
    out += ",icon:";
    js_string(out, f.icon);
    out += ",color:";
    js_string(out, f.color);
    out += ",alpha:";
    if (f.alpha >= 0) {
      char num[32];
      std::snprintf(num, sizeof(num), "%.4g", f.alpha);
      out += num;
    } else {
      out += "null";
    }
    out += ",titles:[";
    for (size_t k = 0; k < f.titles.size(); ++k) {
      if (k)
        out += ',';
      js_string(out, f.titles[k]);
    }
    out += "]}";
  }
  out += "],defaultIcon:";
  js_string(out, data.default_icon);
  auto list = [&out](const std::vector<std::string> &ids) {
    out += '[';
    for (size_t k = 0; k < ids.size(); ++k) {
      if (k)
        out += ',';
      js_string(out, ids[k]);
    }
    out += ']';
  };
  out += ",order:{game:";
  list(data.order_game);
  out += ",media:";
  list(data.order_media);
  out += "},covers:{";
  bool first = true;
  for (const auto &[title, fmts] : data.covers) {
    if (!first)
      out += ',';
    first = false;
    js_string(out, title);
    out += ":{";
    bool inner = true;
    for (const auto &[fmt, n] : fmts) {
      if (!inner)
        out += ',';
      inner = false;
      js_string(out, fmt);
      out += ':' + std::to_string(n);
    }
    out += '}';
  }
  out += "},backgrounds:{";
  first = true;
  for (const auto &[title, n] : data.backgrounds) {
    if (!first)
      out += ',';
    first = false;
    js_string(out, title);
    out += ':' + std::to_string(n);
  }
  out += "}}";
  return out;
}

void FromZhi(std::string_view folders, std::string_view folders_icon,
             std::string_view tile_choice, std::string_view bg_choice, Data *out, Report *report) {
  Data &d = *out;
  d.folders.clear();
  d.covers.clear();
  d.backgrounds.clear();
  /* folders: 'Name|icon|pos|space|color|alpha: ID, ID; ...' (Zhi's foldParse) */
  std::vector<std::string> taken;
  for (const std::string_view part : split(folders, ';')) {
    const size_t c = part.rfind(':');
    if (c == std::string_view::npos)
      continue;
    std::string head(split(part.substr(0, c), ':').back());
    head.erase(std::remove_if(head.begin(), head.end(), [](char ch) { return ch == '\'' || ch == '"'; }),
               head.end());
    const std::vector<std::string_view> h = split(head, '|');
    Folder f;
    f.name = zhi_folder_name(h[0]);
    if (f.name.empty())
      continue;
    const std::string at = "folder " + f.name;
    if (find_folder(&d, f.name)) {
      drop(report, at, "a second folder of this name was left out");
      continue;
    }
    if (d.folders.size() >= kMaxFolders) {
      drop(report, at, "more than 64 folders");
      continue;
    }
    const std::string icon = h.size() > 1 ? trim(h[1]) : "";
    f.icon = zhi_icon_usable(icon) ? icon : "";
    long pos = 0;
    if (h.size() > 2 && leading_int(trim(h[2]), &pos))
      f.pos = int(std::clamp(pos, 0L, 100L));
    const std::string space = h.size() > 3 ? trim(h[3]) : "";
    f.space = !space.empty() && (space[0] == 'm' || space[0] == 'M') ? "media" : "game";
    const std::string color = h.size() > 4 ? trim(h[4]) : "";
    f.color = valid_color(color) ? color : "";
    double alpha = 0;
    if (h.size() > 5 && leading_double(trim(h[5]), &alpha))
      f.alpha = std::clamp(alpha, 0.0, 1.0);
    for (const std::string_view raw : split(part.substr(c + 1), ',')) {
      const std::string id = upper(trim(raw));
      if (id.empty())
        continue;
      if (!ValidTitleId(id)) {
        drop(report, at, "'" + id.substr(0, 16) + "' is not a title id");
        continue;
      }
      if (std::find(taken.begin(), taken.end(), id) != taken.end()) {
        drop(report, at, id + " is already in another folder");
        continue;
      }
      if (f.titles.size() >= kMaxFolderTitles) {
        drop(report, at, "more than 256 titles");
        continue;
      }
      taken.push_back(id);
      f.titles.push_back(id);
    }
    d.folders.push_back(std::move(f));
  }
  const std::string icon = trim(folders_icon);
  d.default_icon = zhi_icon_usable(icon) ? icon : "";
  /* 'ID:n; ID/2x3:n' (kChoices): ID/fmt wins over the old 'ID:n' (= 1x1 and 2x3) */
  auto choices = [report](std::string_view text, auto &&put) {
    for (const std::string_view raw : split(text, ';')) {
      const std::string t = trim(raw);
      if (t.empty())
        continue;
      const size_t colon = t.find(':');
      long n = -1;
      const std::string key = colon == std::string::npos ? "" : trim(t.substr(0, colon));
      const std::string num = colon == std::string::npos ? "" : trim(t.substr(colon + 1));
      const bool number = !num.empty() && num.size() <= 3 &&
                          std::all_of(num.begin(), num.end(), digit) && leading_int(num, &n);
      const size_t slash = key.find('/');
      const std::string id = upper(key.substr(0, slash));
      const std::string fmt = slash == std::string::npos ? "" : key.substr(slash + 1);
      if (!number || !ValidTitleId(id) || !put(id, fmt, int(n)))
        drop(report, "choice '" + t.substr(0, 32) + "'", "not understood");
    }
  };
  std::map<std::string, int> legacy;
  choices(tile_choice, [&](const std::string &id, const std::string &fmt, int n) {
    if (fmt.empty()) {
      legacy[id] = n;
      return true;
    }
    if (!choice_format(fmt))
      return false;
    d.covers[id][fmt] = n;
    return true;
  });
  for (const auto &[id, n] : legacy) {
    d.covers[id].emplace("1x1", n); /* emplace: an explicit ID/fmt stays */
    d.covers[id].emplace("2x3", n);
  }
  choices(bg_choice, [&](const std::string &id, const std::string &fmt, int n) {
    if (!fmt.empty() && fmt != "16x9")
      return false;
    d.backgrounds[id] = n;
    return true;
  });
}

bool AddToFolder(Data *d, const std::string &folder, const std::string &title) {
  Folder *f = find_folder(d, folder);
  if (!f || !ValidTitleId(title))
    return false;
  if (std::find(f->titles.begin(), f->titles.end(), title) != f->titles.end())
    return true;
  if (f->titles.size() >= kMaxFolderTitles)
    return false;
  RemoveFromFolders(d, title);
  f->titles.push_back(title);
  return true;
}

bool RemoveFromFolders(Data *d, const std::string &title) {
  bool found = false;
  for (Folder &f : d->folders) {
    const auto it = std::remove(f.titles.begin(), f.titles.end(), title);
    found |= it != f.titles.end();
    f.titles.erase(it, f.titles.end());
  }
  return found;
}

bool NewFolder(Data *d, const std::string &name, const std::string &space,
               const std::string &first_title) {
  if (!ValidFolderName(name) || find_folder(d, name) || d->folders.size() >= kMaxFolders ||
      (space != "game" && space != "media") ||
      (!first_title.empty() && !ValidTitleId(first_title)))
    return false;
  Folder f;
  f.name = name;
  f.space = space;
  d->folders.push_back(std::move(f));
  return first_title.empty() || AddToFolder(d, name, first_title);
}

bool RenameFolder(Data *d, const std::string &from, const std::string &to) {
  Folder *f = find_folder(d, from);
  if (!f || !ValidFolderName(to))
    return false;
  if (from == to)
    return true;
  if (find_folder(d, to))
    return false;
  f->name = to;
  return true;
}

bool DeleteFolder(Data *d, const std::string &name) {
  const auto it = std::find_if(d->folders.begin(), d->folders.end(),
                               [&](const Folder &f) { return f.name == name; });
  if (it == d->folders.end())
    return false;
  d->folders.erase(it);
  return true;
}

std::vector<std::string> CoverFiles(const std::string &data_root) {
  std::vector<std::string> names;
  const std::string dir = data_root + "/covers";
  DIR *d = opendir(dir.c_str());
  if (!d)
    return names;
  while (const dirent *e = readdir(d)) {
    if (!ValidCoverName(e->d_name))
      continue;
    struct stat st {};
    if (lstat((dir + "/" + e->d_name).c_str(), &st) == 0 && S_ISREG(st.st_mode))
      names.emplace_back(e->d_name);
  }
  closedir(d);
  std::sort(names.begin(), names.end());
  if (names.size() > kMaxCoverFiles)
    names.resize(kMaxCoverFiles); /* shortcut: the first 4096 by name, a bigger library needs paging */
  return names;
}

} // namespace AkThemes::Layout
