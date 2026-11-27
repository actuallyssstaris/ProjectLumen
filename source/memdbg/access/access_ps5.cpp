/* Console side of ProcessSource / MemoryAccess. Primitives and open checks: NOTES.md. */
#include "access/access.hpp"
#include "access/access_logic.hpp"

#include <onion/proc_dmap.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/user.h>

#include <ps5/kernel.h>
#include <ps5/mdbg.h>

extern "C" int sceKernelGetAppInfo(pid_t pid, void *app_info);

namespace memdbg {
namespace {

static_assert(offsetof(kinfo_vmentry, kve_start) == kVmentryStart);
static_assert(offsetof(kinfo_vmentry, kve_end) == kVmentryEnd);
static_assert(offsetof(kinfo_vmentry, kve_protection) == kVmentryProtection);
static_assert(offsetof(kinfo_vmentry, kve_path) == kVmentryPath);

constexpr int kMaxMapEntries = 1 << 14;
constexpr size_t kMaxRun = 64u << 10;       /* bytes of one kernel copy */
constexpr size_t kBulk = 16u << 10;         /* from this size a slow read is handed to mdbg (its fixed cost is ~0.2 ms) */
constexpr int kMdbgStrikes = 3;             /* failures in a row before mdbg is given up for an access */
constexpr int kFreshMs = 20;                /* how long table pages and the "same process" answer are reused: a scan over
                                               gigabytes of unmapped reservations is thousands of failing reads in a row */
constexpr int kMapCacheMs = 1000;           /* mdbg path: how long a fetched map answers "is it mapped" */

bool sysctl_proc(int what, int pid, std::vector<uint8_t> &out) {
  int mib[4] = {CTL_KERN, KERN_PROC, what, pid};
  size_t size = 0;
  if (sysctl(mib, 4, nullptr, &size, nullptr, 0) != 0 || size == 0) return false;
  size += size / 4 + 0x4000; /* the table may grow between the two calls */
  out.resize(size);
  if (sysctl(mib, 4, out.data(), &size, nullptr, 0) != 0) return false;
  out.resize(size);
  return true;
}

/* The start time tells a process from a later one that reuses its pid. */
bool process_start(int pid, timeval *start) {
  alignas(kinfo_proc) uint8_t buffer[4096]; /* the console's record may be longer than the SDK's */
  size_t size = sizeof(buffer);
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, pid};
  if (sysctl(mib, 4, buffer, &size, nullptr, 0) != 0 ||
      size < offsetof(kinfo_proc, ki_start) + sizeof(timeval))
    return false;
  std::memcpy(start, buffer + offsetof(kinfo_proc, ki_start), sizeof(*start));
  return true;
}

/* Reads one page-table page through the direct map. */
struct ReadTable {
  const onion_proc_dmap_ctx *context;
  bool operator()(uint64_t phys, void *to, size_t size) const {
    return onion_proc_copyout_phys(context, phys, to, size) == 0;
  }
};

class ConsoleAccess final : public MemoryAccess {
  auto translate() {
    return [this](Address va, uint64_t *phys, uint64_t *limit) {
      return onion_proc_translate(&context_, va, phys, limit) == 0;
    };
  }

public:
  ConsoleAccess(int pid, timeval start, Backend backend, onion_proc_dmap_ctx context,
                std::shared_ptr<std::mutex> kernel)
      : pid_(pid), start_(start), backend_(backend), context_(context), kernel_(std::move(kernel)),
        walker_(context.cr3, ReadTable{&context_}) {}

  bool read(Address address, void *out, size_t size) override {
    if (!out || !range_ok(address, size)) return false;
    if (backend_ == Backend::Mdbg && !mapped(address, size, kRead)) return false;
    std::lock_guard<std::mutex> lock(*kernel_);
    if (backend_ == Backend::Mdbg)
      return same_process() && mdbg_copyout(pid_, static_cast<intptr_t>(address), out, size) >= 0;
    const auto now = std::chrono::steady_clock::now();
    if (now - fresh_since_ > std::chrono::milliseconds(kFreshMs)) {
      if (!same_process()) return false;
      walker_.forget();
      fresh_since_ = now;
    }
    std::vector<PhysRun> &runs = runs_;
    if (!plan_runs(address, size, kMaxRun,
                   [this](Address va, uint64_t *phys, uint64_t *limit) { return walker_.translate(va, phys, limit); },
                   runs))
      return false;
    auto *to = static_cast<uint8_t *>(out);
    if (size >= kBulk && mdbg_strikes_ < kMdbgStrikes) {
      /* one page through the direct map tells the kind of memory: where that is slow, mdbg reads ten times faster */
      const size_t probe = std::min<size_t>(runs[0].size, 0x1000);
      const auto start = std::chrono::steady_clock::now();
      if (onion_proc_copyout_phys(&context_, runs[0].phys, to, probe) != 0) return false;
      const auto spent = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start);
      runs[0].phys += probe;
      runs[0].size -= probe;
      to += probe;
      if (copy_is_slow(static_cast<uint64_t>(spent.count()), probe)) {
        /* every page was present a moment ago (the plan), so mdbg has nothing to fault in */
        place_marks(to, size - probe);
        if (mdbg_copyout(pid_, static_cast<intptr_t>(address + probe), to, size - probe) >= 0 &&
            marks_gone(to, size - probe)) {
          mdbg_strikes_ = 0;
          return true;
        }
        mdbg_strikes_++;
      }
    }
    for (const PhysRun &run : runs) {
      if (run.size && onion_proc_copyout_phys(&context_, run.phys, to, run.size) != 0) return false;
      to += run.size;
    }
    return true;
  }

  bool write(Address address, const void *data, size_t size) override {
    if (!data || !range_ok(address, size)) return false;
    if (backend_ == Backend::Mdbg && !mapped(address, size, 0)) return false;
    std::lock_guard<std::mutex> lock(*kernel_);
    if (!same_process()) return false;
    if (backend_ == Backend::Mdbg)
      return mdbg_copyin(pid_, data, static_cast<intptr_t>(address), size) >= 0;
    /* every page must be there first: onion_proc_copyin stops half way otherwise */
    if (!copy_by_pages(address, nullptr, size, translate(),
                       [](uint64_t, uint8_t *, size_t) { return true; }))
      return false;
    return onion_proc_copyin(pid_, address, data, size) == 0;
  }

  std::vector<Region> regions() override {
    std::vector<uint64_t> offsets;
    std::vector<Region> map, kernel;
    /* The two readings (the sysctl, then the kernel's list) are not one moment: a game that is still
     * loading maps, frees and re-protects memory between them, and one entry that differs has the names
     * refused or the walk broken (seen: no name at all right after a game start, 369 names later). Both are
     * read again then, twice at most. A process whose maps never agree (SceShellUI) stops being asked three
     * times after three calls without names, until one call has them again. */
    for (int attempt = 0;; attempt++) {
      offsets.clear();
      map = sysctl_map(&offsets);
      const auto by_start = [](const Region &a, const Region &b) { return a.start < b.start; };
      if (!std::is_sorted(map.begin(), map.end(), by_start)) {
        std::sort(map.begin(), map.end(), by_start);
        offsets.clear(); /* no longer parallel to the map */
      }
      kernel = kernel_map(map);
      if (!plausible_map(kernel)) kernel.clear();
      if (map.empty()) break;
      const bool named = names_agree(map, kernel);
      if (named) apply_names(map, kernel);
      if (named || attempt >= 2 || nameless_calls_ >= 3) {
        nameless_calls_ = named ? 0 : nameless_calls_ + 1;
        break;
      }
    }
    if (map.empty()) map = std::move(kernel);
    if (backend_ == Backend::Dmap) mark_graphics(map, offsets);
    return normalize_regions(std::move(map));
  }

private:
  bool same_process() const {
    timeval now{};
    return process_start(pid_, &now) && now.tv_sec == start_.tv_sec && now.tv_usec == start_.tv_usec;
  }

  std::vector<Region> sysctl_map(std::vector<uint64_t> *offsets = nullptr) {
    std::vector<uint8_t> buffer;
    if (!sysctl_proc(KERN_PROC_VMMAP, pid_, buffer)) return {};
    return parse_vmmap(buffer.data(), buffer.size(), offsets);
  }

  /* fresh table pages: the walker of read() may hold ones up to kFreshMs old */
  void mark_graphics(std::vector<Region> &map, const std::vector<uint64_t> &offsets) {
    std::lock_guard<std::mutex> lock(*kernel_);
    if (!same_process()) return;
    PageWalker walker(context_.cr3, ReadTable{&context_});
    graphics_.mark(map, offsets, [&walker](Address va) {
      uint64_t phys = 0, limit = 0;
      return walker.translate(va, &phys, &limit) ? walker.last_entry() : uint64_t{0};
    });
  }

  /* mdbg reports no error for a hole (it returns zeros): the map decides. One sysctl per second at most. */
  bool mapped(Address address, size_t size, uint32_t needed) {
    std::lock_guard<std::mutex> lock(map_mutex_);
    const auto now = std::chrono::steady_clock::now();
    if (map_.empty() || now - map_time_ > std::chrono::milliseconds(kMapCacheMs)) {
      map_ = normalize_regions(sysctl_map());
      map_time_ = now;
    }
    return covered(map_, address, size, needed);
  }

  /* The kernel's own list: the only source of Sony's entry names ("executable", "anon:..."). Its layout is
   * detected from the entries and the sysctl map (`map`, sorted) once and kept for the life of the app; only
   * pointers that look like kernel ones are followed. */
  std::vector<Region> kernel_map(const std::vector<Region> &map) {
    std::lock_guard<std::mutex> lock(*kernel_);
    uint64_t header = 0; /* vmspace starts with its vm_map, which starts with the list header */
    const intptr_t proc = same_process() ? kernel_get_proc(pid_) : 0;
    if (!proc || kernel_copyout(proc + KERNEL_OFFSET_PROC_P_VMSPACE, &header, sizeof(header)) != 0 ||
        !kernel_pointer_ok(header))
      return {};
    std::optional<MapEntryLayout> layout = known_layout();
    if (!layout) {
      std::vector<uint64_t> addresses;
      std::vector<std::vector<uint8_t>> records;
      size_t size = 0;
      if (!walk(header, kMapEntryFirstFree, [&](uint64_t at, const std::vector<uint8_t> &) { addresses.push_back(at); }) ||
          !(size = map_entry_size(std::move(addresses))) ||
          !walk(header, size, [&](uint64_t, const std::vector<uint8_t> &record) { records.push_back(record); }) ||
          !(layout = detect_map_entry_layout(records, map)))
        return {};
      known_layout(layout);
    }
    std::vector<Region> out;
    if (!walk(header, layout->bytes(), [&](uint64_t, const std::vector<uint8_t> &record) {
          out.push_back(parse_map_entry(record.data(), *layout).region);
        }))
      return {};
    return out;
  }

  /* Calls each(address, first `bytes` of the entry) for every entry after the header; false when the walk breaks. */
  template <class Each> static bool walk(uint64_t header, size_t bytes, Each &&each) {
    std::vector<uint8_t> record(bytes);
    if (kernel_copyout(static_cast<intptr_t>(header), record.data(), bytes) != 0) return false;
    uint64_t at = access_detail::load<uint64_t>(record.data() + kMapEntryNext);
    for (int count = 0; at != header; count++) {
      if (count >= kMaxMapEntries || !kernel_pointer_ok(at) ||
          kernel_copyout(static_cast<intptr_t>(at), record.data(), bytes) != 0)
        return false;
      each(at, record);
      at = access_detail::load<uint64_t>(record.data() + kMapEntryNext);
    }
    return true;
  }

  /* The kernel's layout does not change while the app runs: once found, it is kept. */
  static std::optional<MapEntryLayout> known_layout(std::optional<MapEntryLayout> found = std::nullopt) {
    static std::mutex mutex;
    static std::optional<MapEntryLayout> layout;
    std::lock_guard<std::mutex> lock(mutex);
    if (found) layout = found;
    return layout;
  }

  const int pid_;
  const timeval start_;
  const Backend backend_;
  const onion_proc_dmap_ctx context_;
  const std::shared_ptr<std::mutex> kernel_;
  /* all under *kernel_ */
  PageWalker<ReadTable> walker_;
  std::chrono::steady_clock::time_point fresh_since_{};
  std::vector<PhysRun> runs_;
  int mdbg_strikes_ = 0;
  GraphicsMarks graphics_;
  std::mutex map_mutex_;
  std::vector<Region> map_;
  std::chrono::steady_clock::time_point map_time_;
  std::atomic<int> nameless_calls_{0}; /* regions() calls in a row that ended without names */
};

class Processes final : public ProcessSource {
public:
  std::vector<ProcessInfo> list() override {
    std::vector<ProcessInfo> out;
    std::vector<uint8_t> table;
    if (!sysctl_proc(KERN_PROC_PROC, 0, table)) return out;
    for (size_t at = 0; table.size() - at >= sizeof(kinfo_proc);) {
      kinfo_proc process;
      std::memcpy(&process, table.data() + at, sizeof(process));
      if (process.ki_structsize <= 0 || static_cast<size_t>(process.ki_structsize) > table.size() - at)
        break;
      at += process.ki_structsize;
      ProcessInfo info;
      info.pid = process.ki_pid;
      info.name.assign(process.ki_comm, strnlen(process.ki_comm, sizeof(process.ki_comm)));
      uint8_t app_info[kAppInfoBytes] = {};
      if (sceKernelGetAppInfo(process.ki_pid, app_info) == 0)
        info.title_id = title_id_from_app_info(app_info);
      if (!is_game(info)) continue;
      out.push_back(std::move(info));
    }
    return out;
  }

  std::unique_ptr<MemoryAccess> open(int pid) override {
    timeval start{};
    if (pid <= 0 || !process_start(pid, &start)) return nullptr;
    uint8_t app_info[kAppInfoBytes] = {};
    if (sceKernelGetAppInfo(pid, app_info) != 0) return nullptr;
    if (!is_game_title(title_id_from_app_info(app_info))) return nullptr;
    const Backend backend = backend_for_firmware(kernel_get_fw_version());
    onion_proc_dmap_ctx context{};
    if (backend == Backend::Dmap) {
      std::lock_guard<std::mutex> lock(*kernel_);
      if (onion_proc_dmap_init(pid, &context) != 0) return nullptr;
    }
    return std::unique_ptr<MemoryAccess>(new ConsoleAccess(pid, start, backend, context, kernel_));
  }

private:
  /* the SDK's kernel read/write is one shared channel: one user at a time */
  const std::shared_ptr<std::mutex> kernel_ = std::make_shared<std::mutex>();
};

} // namespace

std::unique_ptr<ProcessSource> make_console_process_source() {
  return std::make_unique<Processes>();
}

} // namespace memdbg
