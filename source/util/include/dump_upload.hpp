#pragma once

/* Toolbox > x5Guard > System UI Dumper > Send app dumps: util uploads the
   saved app bundles the team's relay does not have yet. The pure parts
   (host-tested in source/util/tests/test_dump_upload.cpp) are here; the run
   itself is dump_upload_start() (dump_upload.cpp). */

#include <cstddef>
#include <set>
#include <string>
#include <vector>

namespace onion::dump_upload {

/* One line of <firmware>/index.txt, as x5guard/dumper.cpp writes it. */
struct Entry {
  std::string file;     /* plain file name in the firmware folder */
  std::string app;      /* manifest name: "rnps-search" */
  std::string title_id; /* "NPXS40015" or "" */
  std::string version;  /* "11.0.0+21163" or "" */
  std::string sha1;     /* 40 lowercase hex digits or "" */
  long long size = -1;  /* bytes of the file, -1 when not written */
};

/* False for lines without a safe file= name. */
bool ParseIndexLine(const std::string &line, Entry *out);
std::vector<Entry> ParseIndex(const std::string &text);

/* "11.40": digits and dots only, as the dumper names the folders. */
bool IsFirmwareName(const std::string &name);
bool IsSha1(const std::string &text);

/* A value safe for one HTTP header line: printable ASCII, bounded,
   "unknown" when empty. */
std::string HeaderValue(const std::string &value);

/* "https://host/aniketoshen/report" -> "https://host": the part before
   "/aniketoshen/", else scheme and host. "" without a usable URL. */
std::string RelayBase(const std::string &report_url);

/* sent.txt: one SHA-1 per line, anything else ignored. */
std::set<std::string> ParseSentList(const std::string &text);

/* GET /aniketoshen/dumps/have */
struct Have {
  bool ok = false;
  bool complete = false;
  std::set<std::string> sha1s;
  long long max_gz_bytes = 0; /* 0: no limit given */
};
Have ParseHave(const std::string &json);

/* POST /aniketoshen/dump reply: "new", "duplicate", "complete" or "". */
std::string ParseStored(const std::string &json);

/* Indexes into @entries to upload, in index order: each SHA-1 once, none
   the relay or sent.txt has, at most @cap. */
std::vector<size_t> ToSend(const std::vector<Entry> &entries,
                           const std::set<std::string> &have,
                           const std::set<std::string> &sent, size_t cap);

} // namespace onion::dump_upload

/* Starts a run on its own thread and returns at once: "queued", "off" (this
   build has no relay), "busy" (a run is going). A toast says how it went. */
const char *dump_upload_start();
