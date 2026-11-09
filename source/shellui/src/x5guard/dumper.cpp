/* x5Guard System UI Dumper (see x5guard/dumper.hpp). The system decrypts each React
   Native app bundle through one ioctl when it loads the app; with the dumper
   on, that output is written as it is, once per app and size, into
   /data/AniketosHEN/dumps/rnps/<firmware>/, named after the app's manifest
   (name, title id, version) when it can be read. Each file also gets a line
   in index.txt (time, app, version, container and payload layout, format,
   SHA-1), the same line in the ShellUI log and a debug toast. Off, it costs
   one flag read per decrypt. */
#include "x5guard/dumper.hpp"

#include "aniketos_shell/hardware/firmware_version.hpp"
#include "aniketos_ui/small_file.hpp"
#include "x5guard/diag.hpp"
#include "x5guard/guard_banner.hpp"
#include "toolbox_i18n.hpp"
#include <onion/distribution.h>
#include <onion/fs.h>
#include <onion/log.h>
#include <onion/settings.hpp>
#include <sha1.hpp>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <set>
#include <sys/stat.h>

extern onion::Settings g_settings;

namespace X5Guard::Dumper {
namespace {

/* the sandbox view of Folder(), where ShellUI writes */
constexpr const char *kRoot = ONION_DIST_USER_DATA_ROOT "/dumps/rnps";

std::atomic<int> s_saved{0};
std::mutex s_mutex;
std::set<std::string> s_seen; /* "<name>|<size>" handled this session */
/* trivial thread_local only: the injected module has static TLS but no
   dynamic TLS init/destruction (a thread_local std::string crashed ShellUI
   at its first RunScript); the caller's string outlives the original call */
thread_local const std::string *t_loading_app = nullptr;

/* "<root>/<firmware>", made once */
const std::string &firmware_folder() {
  static const std::string folder = [] {
    OrbisKernelSwVersion version{};
    std::string fw = AniketosShell::Firmware::Read(version)
                         ? AniketosShell::Firmware::Short(version)
                         : std::string();
    return std::string(kRoot) + "/" + (fw.empty() ? "unknown" : fw);
  }();
  return folder;
}

std::string sha1_hex(const unsigned char *data, size_t size) {
  SHA1_CTX ctx;
  unsigned char digest[20];
  SHA1Init(&ctx);
  /* SHA1Update takes 32-bit lengths */
  for (size_t done = 0; done < size;) {
    const uint32_t step =
        static_cast<uint32_t>(size - done > 0x10000000 ? 0x10000000 : size - done);
    SHA1Update(&ctx, data + done, step);
    done += step;
  }
  SHA1Final(digest, &ctx);
  char hex[41];
  for (int i = 0; i < 20; i++)
    snprintf(hex + i * 2, 3, "%02x", digest[i]);
  return hex;
}

/* a manifest value as one index field: printable ASCII, no spaces, bounded */
std::string field(const std::string &value) {
  if (value.empty())
    return "?";
  std::string out = value.substr(0, 48);
  for (char &c : out)
    if (c <= ' ' || c > '~' || c == '"')
      c = '_';
  return out;
}

/* What the next x5Guard banner says: the saves since the last one (UI thread
   shows it, ShowPendingBanner), so a burst of apps is one banner. */
struct Pending {
  int saved = 0;
  std::string last;   /* "rnps-home 13.0.0" */
  std::string detail; /* "1.8 MB, Hermes" */
  std::string failed; /* "rnps-home (write)" */
};
std::mutex s_banner_mutex;
Pending s_pending;

std::string megabytes(size_t bytes) {
  char text[32];
  snprintf(text, sizeof(text), "%.1f MB", bytes / (1024.0 * 1024.0));
  return text;
}

const char *format_label(const char *format) {
  if (!strcmp(format, "hermes")) return "Hermes";
  if (!strcmp(format, "ram-bundle")) return "RAM bundle";
  if (!strcmp(format, "js")) return "JS";
  return format;
}

void note_failed(const std::string &name, const char *step) {
  std::lock_guard<std::mutex> hold(s_banner_mutex);
  s_pending.failed = name + " (" + step + ")";
}

std::string now_text() {
  char when[32] = "?";
  const time_t now = time(nullptr);
  struct tm local {};
  if (localtime_r(&now, &local))
    strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &local);
  return when;
}

bool same_size_on_disk(const std::string &path, size_t size) {
  struct stat st {};
  return stat(path.c_str(), &st) == 0 && static_cast<size_t>(st.st_size) == size;
}

void append_index(const std::string &line) {
  const std::string path = firmware_folder() + "/index.txt";
  FILE *f = fopen(path.c_str(), "a");
  if (!f)
    return;
  fputs(line.c_str(), f);
  fputc('\n', f);
  fclose(f);
  chmod(path.c_str(), 0644);
}

/* The app's manifest.json; false (silently) when the title id is unknown or
   the file cannot be read from ShellUI. */
bool read_manifest(const std::string &title, Manifest *out) {
  std::string text;
  return !title.empty() &&
         AniketosUI::ReadSmallFile("/system_ex/rnps/apps/" + title +
                                       "/manifest.json",
                                   16 * 1024, text) &&
         ParseManifest(text.data(), text.size(), out);
}

} // namespace

const char *Folder() { return ONION_DIST_DATA_ROOT "/dumps/rnps"; }

int SavedCount() { return s_saved.load(std::memory_order_relaxed); }

void SetLoadingApp(const std::string *app) { t_loading_app = app; }

void ForgetSaved() {
  std::lock_guard<std::mutex> lock(s_mutex);
  s_seen.clear(); /* SavedCount() keeps counting since ShellUI started */
}

void OnDecrypted(const unsigned char *data, size_t size) {
  if (!g_settings.x5guard_dumper || !data || !size)
    return;
  const Payload payload = Inspect(data, size);
  const std::string app = t_loading_app ? *t_loading_app : std::string();
  const std::string size_text = std::to_string(payload.size);
  const std::string title = TitleId(app);
  Manifest manifest;
  const bool versioned = read_manifest(title, &manifest);
  std::string name = versioned ? VersionedName(manifest, title)
                               : FileName(app) + "_" + size_text;
  const std::string folder = firmware_folder();
  std::string path = folder + "/" + name + payload.extension;

  std::lock_guard<std::mutex> lock(s_mutex);
  if (!s_seen.insert(name + "|" + size_text).second)
    return; /* this session has it already (a reload decrypts again) */
  /* another bundle of the same app version has the plain name: this one
     gets its size appended instead of overwriting it */
  struct stat st {};
  if (versioned && stat(path.c_str(), &st) == 0 &&
      static_cast<size_t>(st.st_size) != payload.size) {
    name += "_" + size_text;
    path = folder + "/" + name + payload.extension;
  }
  if (same_size_on_disk(path, payload.size)) {
    LOG_INFO("[X5GUARD:DUMP] %s%s already in %s", name.c_str(),
             payload.extension, folder.c_str());
    return;
  }
  if (!Diag::Note(Diag::Kind::File, "dump folder", mkdir_tree(folder.c_str()),
                  folder, "Dumper")) {
    note_failed(name, "mkdir");
    return;
  }
  const unsigned char *bytes = data + payload.offset;
  if (!write_file_atomic(path.c_str(), bytes, payload.size)) {
    LOG_WARN("[X5GUARD:DUMP] %s: writing %zu bytes to %s failed", name.c_str(),
             payload.size, path.c_str());
    note_failed(name, "write");
    return;
  }
  chmod(path.c_str(), 0644); /* write_file_atomic makes 0777 */
  const int count = s_saved.fetch_add(1, std::memory_order_relaxed) + 1;
  std::string version;
  if (versioned)
    version = " version=" + field(manifest.version) +
              " rnps=" + field(manifest.rnps) +
              " commit=" + field(manifest.commit.substr(0, 8));
  char line[768];
  snprintf(line, sizeof(line),
           "%s app=\"%s\" file=%s%s%s format=%s container=%zu "
           "payload@0x%zx size=%zu sha1=%s",
           now_text().c_str(), app.empty() ? "?" : app.c_str(), name.c_str(),
           payload.extension, version.c_str(), payload.format, size,
           payload.offset, payload.size,
           sha1_hex(bytes, payload.size).c_str());
  append_index(line);
  LOG_INFO("[X5GUARD:DUMP] #%d %s", count, line);
  {
    std::lock_guard<std::mutex> hold(s_banner_mutex);
    s_pending.saved++;
    s_pending.last = versioned ? manifest.name + " " + field(manifest.version)
                               : name;
    s_pending.detail = megabytes(payload.size) + ", " +
                       format_label(payload.format);
  }
}

void ShowPendingBanner() {
  Pending shown;
  {
    std::lock_guard<std::mutex> hold(s_banner_mutex);
    if (!s_pending.saved && s_pending.failed.empty())
      return;
    shown = s_pending;
    s_pending = Pending();
  }
  /* the guard's own prefix (yellow warning sign, "x5Guard™" painted yellow
     by the overlay script), as on the PSN Blocker's banners */
  const std::string head = BannerPrefix() + " " +
                           toolbox_i18n::tr("x5guard.dump.title") + ": ";
  std::string body;
  if (!shown.failed.empty())
    body = toolbox_i18n::format("x5guard.dump.banner_failed_fmt",
                                shown.failed.c_str());
  else if (shown.saved == 1)
    body = toolbox_i18n::format("x5guard.dump.banner_one_fmt",
                                shown.last.c_str(), shown.detail.c_str());
  else
    body = toolbox_i18n::format("x5guard.dump.banner_many_fmt",
                                std::to_string(shown.saved).c_str(),
                                shown.last.c_str(), shown.detail.c_str());
  if (!ShowBanner(head + body))
    LOG_WARN("[X5GUARD:DUMP] banner not taken: %s", body.c_str());
}

} // namespace X5Guard::Dumper
