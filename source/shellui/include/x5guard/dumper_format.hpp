#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "onion_cjson.hpp"

/* x5Guard System UI Dumper: what a decrypted RNPS buffer holds and the name its
   file gets. Pure, host-tested (util/tests/test_x5guard_dumper.cpp). */
namespace X5Guard::Dumper {

/* The payload of a decrypted bundle: its offset and size in the buffer and
   its format, by its first bytes. A buffer that is not an RNPSHEDR file is
   kept whole as "raw". */
struct Payload {
  size_t offset = 0;
  size_t size = 0;
  const char *format = "raw";
  const char *extension = ".bin";
};

inline uint32_t ReadU32(const unsigned char *p) {
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
         static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}

/* RNPSHEDR container: +0x1c payload offset, +0x24 the payload's plain size
   (+0x20 is the padded one). Every field is checked against the buffer. */
inline Payload Inspect(const unsigned char *data, size_t size) {
  Payload out;
  out.size = size;
  if (data && size >= 0x28 && std::memcmp(data, "RNPSHEDR", 8) == 0) {
    const size_t offset = ReadU32(data + 0x1c), plain = ReadU32(data + 0x24);
    if (offset >= 0x28 && offset < size) {
      out.offset = offset;
      out.size = plain && plain <= size - offset ? plain : size - offset;
    }
  }
  const unsigned char *p = data ? data + out.offset : nullptr;
  static const unsigned char kRam[4] = {0xe5, 0xd1, 0x0b, 0xfb};
  static const unsigned char kHermes[8] = {0xc6, 0x1f, 0xbc, 0x03,
                                           0xc1, 0x03, 0x19, 0x1f};
  if (!p || out.offset == 0) /* not a container: kept whole */
    return out;
  if (out.size >= 4 && std::memcmp(p, kRam, 4) == 0) {
    out.format = "ram-bundle";
    out.extension = ".rambundle";
  } else if (out.size >= 8 && std::memcmp(p, kHermes, 8) == 0) {
    out.format = "hermes";
    out.extension = ".hbc";
  } else {
    out.format = "js";
    out.extension = ".js";
  }
  return out;
}

/* 'rnps-home (NPXS40002) [guid]' -> 'rnps-home_NPXS40002'; only letters,
   digits, '-' and '.' are kept, other runs become one '_'. */
inline std::string FileName(const std::string &app) {
  const std::string name = app.substr(0, app.find(" ["));
  std::string out;
  for (char c : name) {
    const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '-' || c == '.';
    if (keep)
      out += c;
    else if (!out.empty() && out.back() != '_')
      out += '_';
  }
  while (!out.empty() && (out.back() == '_' || out.back() == '.'))
    out.pop_back();
  if (out.size() > 64)
    out.resize(64);
  return out.empty() ? "unknown" : out;
}

/* 'rnps-home (NPXS40002) [guid]' -> 'NPXS40002': four capitals and five
   digits in parentheses before the guid; "" when there are none. */
inline std::string TitleId(const std::string &app) {
  const std::string name = app.substr(0, app.find(" ["));
  for (size_t open = name.find('('); open != std::string::npos;
       open = name.find('(', open + 1)) {
    if (open + 11 > name.size() || name[open + 10] != ')')
      continue;
    bool ok = true;
    for (size_t i = 0; i < 9 && ok; i++) {
      const char c = name[open + 1 + i];
      ok = i < 4 ? (c >= 'A' && c <= 'Z') : (c >= '0' && c <= '9');
    }
    if (ok)
      return name.substr(open + 1, 9);
  }
  return std::string();
}

/* /system_ex/rnps/apps/<title>/manifest.json: the fields the dumper keeps.
   Empty strings for what the file does not say. */
struct Manifest {
  std::string name, version, rnps, commit;
};

/* False unless the text is JSON with applicationName and applicationVersion
   strings. */
inline bool ParseManifest(const char *text, size_t length, Manifest *out) {
  onion_cjson::Root root(text, length);
  const char *name = onion_cjson::string_item(root.get(), "applicationName");
  const char *version =
      onion_cjson::string_item(root.get(), "applicationVersion");
  if (!out || !name || !*name || !version || !*version)
    return false;
  out->name = name;
  out->version = version;
  out->rnps = onion_cjson::string_item(root.get(),
                                       "reactNativePlaystationVersion", "");
  out->commit = onion_cjson::string_item(root.get(), "commitHash", "");
  return true;
}

/* 'rnps-home', 'NPXS40002', '5.1.1+13983' -> 'rnps-home_NPXS40002_5.1.1_13983'
   (FileName's characters: '+' becomes '_'). */
inline std::string VersionedName(const Manifest &manifest,
                                 const std::string &title) {
  return FileName(manifest.name + " " + title + " " + manifest.version);
}

} // namespace X5Guard::Dumper
