/* x5Guard App Dumper (see x5guard/dumper.hpp). The system decrypts each React
   Native app bundle through one ioctl when it loads the app; with the dumper
   on, that output is written as it is, once per app and size, into
   /data/AniketosHEN/dumps/rnps/<firmware>/. Each file also gets a line in
   index.txt (time, app, container and payload layout, format, SHA-1), the
   same line in the ShellUI log and a debug toast. Off, it costs one flag
   read per decrypt. */
#include "x5guard/dumper.hpp"

#include "aniketos_shell/hardware/firmware_version.hpp"
#include "x5guard/diag.hpp"
#include <onion/distribution.h>
#include <onion/fs.h>
#include <onion/log.h>
#include <onion/notify.h>
#include <onion/settings.hpp>
#include <sha1.hpp>

#include <atomic>
#include <cstdio>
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
std::set<std::string> s_seen; /* file names handled this session */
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
  FILE *f = fopen((firmware_folder() + "/index.txt").c_str(), "a");
  if (!f)
    return;
  fputs(line.c_str(), f);
  fputc('\n', f);
  fclose(f);
}

} // namespace

const char *Folder() { return ONION_DIST_DATA_ROOT "/dumps/rnps"; }

int SavedCount() { return s_saved.load(std::memory_order_relaxed); }

void SetLoadingApp(const std::string *app) { t_loading_app = app; }

void OnDecrypted(const unsigned char *data, size_t size) {
  if (!g_settings.x5guard_dumper || !data || !size)
    return;
  const Payload payload = Inspect(data, size);
  const std::string app = t_loading_app ? *t_loading_app : std::string();
  const std::string name = FileName(app) + "_" + std::to_string(payload.size);
  const std::string folder = firmware_folder();
  const std::string path = folder + "/" + name + payload.extension;

  std::lock_guard<std::mutex> lock(s_mutex);
  if (!s_seen.insert(name).second)
    return; /* this session has it already (a reload decrypts again) */
  if (same_size_on_disk(path, payload.size)) {
    LOG_INFO("[X5GUARD:DUMP] %s%s already in %s", name.c_str(),
             payload.extension, folder.c_str());
    return;
  }
  if (!Diag::Note(Diag::Kind::File, "dump folder", mkdir_tree(folder.c_str()),
                  folder, "Dumper")) {
    onion_notify_debug("notify.x5guard.dump.failed_fmt", name.c_str(),
                       "mkdir");
    return;
  }
  const unsigned char *bytes = data + payload.offset;
  if (!write_file_atomic(path.c_str(), bytes, payload.size)) {
    LOG_WARN("[X5GUARD:DUMP] %s: writing %zu bytes to %s failed", name.c_str(),
             payload.size, path.c_str());
    onion_notify_debug("notify.x5guard.dump.failed_fmt", name.c_str(),
                       "write");
    return;
  }
  const int count = s_saved.fetch_add(1, std::memory_order_relaxed) + 1;
  char line[512];
  snprintf(line, sizeof(line),
           "%s app=\"%s\" file=%s%s format=%s container=%zu payload@0x%zx "
           "size=%zu sha1=%s",
           now_text().c_str(), app.empty() ? "?" : app.c_str(), name.c_str(),
           payload.extension, payload.format, size, payload.offset,
           payload.size, sha1_hex(bytes, payload.size).c_str());
  append_index(line);
  LOG_INFO("[X5GUARD:DUMP] #%d %s", count, line);
  onion_notify_debug("notify.x5guard.dump.saved_fmt", name.c_str(),
                     static_cast<unsigned>((payload.size + 1023) / 1024),
                     payload.format);
}

} // namespace X5Guard::Dumper
