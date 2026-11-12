#include "glue/glue.hpp"

#include "core/core.hpp"
#include "search/search.hpp"
#include "table/table.hpp"
#include "view/view.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <dirent.h>
#include <mutex>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <thread>

namespace memdbg {
namespace {

using api::JobControl;
using api::JobResult;

/* Runs an engine call on this thread while a second one carries cancel in and progress out. */
template <typename Control, typename Work>
auto run_job(JobControl &job, Control &engine, Work work) {
  std::mutex mutex;
  std::condition_variable wake;
  bool done = false;
  const auto relay = [&] {
    if (job.cancelled()) engine.cancel = true;
    job.report(engine.progress.load(), engine.hits.load());
  };
  std::thread pump([&] {
    std::unique_lock<std::mutex> lock(mutex);
    while (!wake.wait_for(lock, std::chrono::milliseconds(20), [&] { return done; })) relay();
  });
  relay(); /* a cancel that came before the start must not be missed */
  auto result = work();
  {
    std::lock_guard<std::mutex> lock(mutex);
    done = true;
  }
  wake.notify_all();
  pump.join();
  job.report(engine.progress.load(), engine.hits.load());
  return result;
}

SearchFilter search_filter(const api::RegionFilter &regions) {
  return {regions.writable, regions.executable, regions.start, regions.end, "", regions.graphics,
          regions.system ? nullptr : is_system_region};
}

bool is_blob(ValueType type) { return value_size(type) == 0; }

/* Scans for bytes and text: core/ handles numbers only. Hits are found by search/ and narrowed here. */
class BlobScan {
public:
  BlobScan(MemoryAccess &memory, uint64_t max_hits) : memory_(memory), max_hits_(max_hits) {}

  JobResult first(const api::ScanRequest &request, JobControl &job) {
    if (request.compare != api::Compare::Exact || request.value.empty())
      return {false, "bytes and text scans start with an exact value"};
    BytePattern pattern{request.value, std::vector<uint8_t>(request.value.size(), 0xFF)};
    SearchOptions options;
    options.filter = search_filter(request.regions);
    options.max_hits = max_hits_;
    SearchControl control;
    SearchResult found = run_job(job, control, [&] { return search_pattern(memory_, pattern, options, control); });
    reset();
    if (!found.error.empty()) return {false, found.error};
    if (found.cancelled) return {};
    const uint32_t alignment = std::max<uint32_t>(request.alignment, 1);
    for (const Address address : found.hits)
      if (address % alignment == 0) hits_.push_back({address, request.value});
    truncated_ = found.truncated;
    job.report(1, hits_.size());
    return {};
  }

  JobResult next(const api::ScanRequest &request, JobControl &job) {
    const api::Compare compare = request.compare;
    if (compare != api::Compare::Exact && compare != api::Compare::Not && compare != api::Compare::Changed &&
        compare != api::Compare::Unchanged)
      return {false, "bytes and text scans narrow with exact, not, changed or unchanged"};
    std::vector<api::ScanHit> kept;
    std::vector<uint8_t> now;
    for (size_t i = 0; i < hits_.size(); i++) {
      if ((i & 255) == 0) {
        if (job.cancelled()) return {};
        job.report(static_cast<double>(i) / static_cast<double>(hits_.size()), kept.size());
      }
      const api::ScanHit &hit = hits_[i];
      now.resize(hit.previous.size());
      if (!memory_.read(hit.address, now.data(), now.size())) continue; /* memory gone: the hit is dropped */
      const bool same = now == (compare == api::Compare::Exact || compare == api::Compare::Not ? request.value
                                                                                                 : hit.previous);
      if (same == (compare == api::Compare::Exact || compare == api::Compare::Unchanged)) kept.push_back({hit.address, now});
    }
    undo_ = std::move(hits_);
    hits_ = std::move(kept);
    job.report(1, hits_.size());
    return {};
  }

  void reset() {
    hits_.clear();
    undo_.reset();
    truncated_ = false;
  }
  bool undo() {
    if (!undo_) return false;
    hits_ = std::move(*undo_);
    undo_.reset();
    return true;
  }
  uint64_t count() const { return hits_.size(); }
  bool truncated() const { return truncated_; }
  std::vector<api::ScanHit> results(uint64_t offset, size_t limit) const {
    if (offset >= hits_.size()) return {};
    const auto from = hits_.begin() + static_cast<std::ptrdiff_t>(offset);
    return {from, from + static_cast<std::ptrdiff_t>(std::min<uint64_t>(limit, hits_.size() - offset))};
  }

private:
  MemoryAccess &memory_;
  uint64_t max_hits_;
  std::vector<api::ScanHit> hits_;
  std::optional<std::vector<api::ScanHit>> undo_;
  bool truncated_ = false;
};

Want want(const std::optional<bool> &flag) { return !flag ? Want::Any : *flag ? Want::Yes : Want::No; }

Compare engine_compare(api::Compare compare) {
  switch (compare) {
  case api::Compare::Exact: return Compare::Exact;
  case api::Compare::Not: return Compare::Not;
  case api::Compare::Greater: return Compare::Greater;
  case api::Compare::Less: return Compare::Less;
  case api::Compare::Between: return Compare::Between;
  case api::Compare::Unknown: return Compare::Unknown;
  case api::Compare::Changed: return Compare::Changed;
  case api::Compare::Unchanged: return Compare::Unchanged;
  case api::Compare::Increased: return Compare::Increased;
  case api::Compare::Decreased: return Compare::Decreased;
  case api::Compare::IncreasedBy: return Compare::IncreasedBy;
  case api::Compare::DecreasedBy: return Compare::DecreasedBy;
  }
  return Compare::Exact;
}

ScanQuery engine_query(ValueType type, const api::ScanRequest &request) {
  ScanQuery query;
  query.compare = engine_compare(request.compare);
  std::memcpy(query.value.data(), request.value.data(), std::min(request.value.size(), query.value.size()));
  std::memcpy(query.value2.data(), request.value2.data(), std::min(request.value2.size(), query.value2.size()));
  /* "1.5" matches 1.45..1.55: half a unit of the last digit typed, as Cheat Engine's rounded default */
  if (type == ValueType::F32 || type == ValueType::F64)
    query.tolerance = request.tolerance ? *request.tolerance : 0.5 * std::pow(10.0, -request.decimals);
  return query;
}

JobResult scan_result(ScanStatus status) {
  switch (status) {
  case ScanStatus::Done:
  case ScanStatus::Cancelled: return {};
  case ScanStatus::Invalid: return {false, "this compare cannot be used at this point of the scan"};
  case ScanStatus::Failed: return {false, "the scan's work file could not be written or read"};
  }
  return {};
}

class Scan final : public api::ScanService {
public:
  Scan(MemoryAccess &memory, const GlueOptions &options, std::string spill_path)
      : memory_(memory), options_(options), spill_path_(std::move(spill_path)), blob_(memory, options.max_blob_hits) {}

  JobResult first(const api::ScanRequest &request, JobControl &job) override {
    scanner_.reset(); /* the old result set and its files go first: never three alive */
    blob_.reset();
    blob_active_ = is_blob(request.type);
    if (blob_active_) return blob_.first(request, job);
    /* A new engine per first scan: the hit cap depends on the value size. */
    scanner_ = std::make_unique<Scanner>(memory_, limits(value_size(request.type)));
    FirstScan scan;
    scan.type = request.type;
    scan.query = engine_query(request.type, request);
    scan.alignment = request.alignment;
    scan.regions = {want(request.regions.writable), want(request.regions.executable), request.regions.start,
                    request.regions.end, want(request.regions.graphics),
                    request.regions.system ? nullptr : is_system_region};
    ScanControl control;
    return scan_result(run_job(job, control, [&] { return scanner_->first_scan(scan, control); }));
  }

  JobResult next(const api::ScanRequest &request, JobControl &job) override {
    if (blob_active_) return blob_.next(request, job);
    if (!scanner_) return {false, "no first scan to narrow"};
    const ScanQuery query = engine_query(scanner_->type(), request);
    ScanControl control;
    return scan_result(run_job(job, control, [&] { return scanner_->next_scan(query, control); }));
  }

  bool undo() override { return blob_active_ ? blob_.undo() : scanner_ && scanner_->undo(); }
  void reset() override {
    scanner_.reset();
    blob_.reset();
    blob_active_ = false;
  }
  uint64_t count() override { return blob_active_ ? blob_.count() : scanner_ ? scanner_->count() : 0; }
  bool truncated() override { return blob_active_ ? blob_.truncated() : scanner_ && scanner_->truncated(); }
  std::vector<api::ScanHit> results(uint64_t offset, size_t limit) override {
    if (blob_active_) return blob_.results(offset, limit);
    std::vector<api::ScanHit> out;
    if (!scanner_) return out;
    const size_t size = value_size(scanner_->type());
    for (const Hit &hit : scanner_->page(offset, limit))
      out.push_back({hit.address, std::vector<uint8_t>(hit.previous.begin(), hit.previous.begin() + size)});
    return out;
  }

private:
  ScanLimits limits(size_t size) const {
    ScanLimits limits;
    limits.max_ram_bytes = options_.max_ram_bytes;
    if (spill_path_.empty()) return limits;
    uint64_t cap = options_.spill_cap_bytes;
    struct statvfs disk {};
    if (statvfs(options_.spill_dir.c_str(), &disk) == 0)
      cap = std::min<uint64_t>(cap, static_cast<uint64_t>(disk.f_bavail) * disk.f_frsize / 4);
    limits.spill_path = spill_path_;
    limits.max_hits = std::max<uint64_t>(cap / size, 1);
    return limits;
  }

  MemoryAccess &memory_;
  const GlueOptions &options_;
  std::string spill_path_;
  std::unique_ptr<Scanner> scanner_;
  BlobScan blob_;
  bool blob_active_ = false;
};

/* The one thread that keeps frozen entries written, for every attached session. */
class Freezer {
public:
  explicit Freezer(int tick_ms) : tick_ms_(std::max(tick_ms, 10)), thread_([this] { loop(); }) {}
  ~Freezer() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stop_ = true;
    }
    wake_.notify_all();
    thread_.join();
  }
  void add(AddressTable *table) {
    std::lock_guard<std::mutex> lock(mutex_);
    tables_.push_back(table);
  }
  /* Returns after a tick in progress: the table is not touched afterwards. */
  void remove(AddressTable *table) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::erase(tables_, table);
  }

private:
  void loop() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!wake_.wait_for(lock, std::chrono::milliseconds(tick_ms_), [this] { return stop_; }))
      for (AddressTable *table : tables_) table->tick();
  }
  const int tick_ms_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::vector<AddressTable *> tables_;
  bool stop_ = false;
  std::thread thread_; /* last: it starts in the constructor */
};

class Table final : public api::TableService {
public:
  Table(MemoryAccess &memory, Freezer &freezer) : freezer_(freezer) {
    table_.set_memory(&memory);
    freezer_.add(&table_);
  }
  ~Table() override {
    freezer_.remove(&table_);
    table_.set_memory(nullptr);
  }

  std::vector<api::TableEntry> list() override {
    const std::vector<TableEntry> entries = table_.entries();
    const std::vector<LiveValue> live = table_.read_all();
    std::vector<api::TableEntry> out;
    for (const TableEntry &entry : entries) {
      api::TableEntry item;
      item.id = entry.id;
      item.label = entry.label;
      item.type = entry.type;
      item.length = entry.length;
      item.address = entry.address;
      if (entry.pointer) {
        item.has_pointer = true;
        item.module = entry.pointer->module;
        item.base = entry.pointer->base;
        item.offsets = entry.pointer->offsets;
        const auto now = std::find_if(live.begin(), live.end(), [&](const LiveValue &v) { return v.id == entry.id; });
        item.resolved = now != live.end() && now->broken_step < 0;
        item.address = item.resolved ? now->address : 0;
      }
      item.frozen = entry.active;
      item.freeze_mode = static_cast<api::FreezeMode>(entry.mode);
      if (entry.active && entry.frozen_value)
        table_parse_value(entry.type, entry.length, *entry.frozen_value, item.frozen_value);
      out.push_back(std::move(item));
    }
    return out;
  }

  uint64_t add(const api::TableEntry &entry, std::string &error) override {
    TableEntry item;
    item.label = entry.label;
    item.type = entry.type;
    item.length = entry.length;
    item.address = entry.address;
    if (entry.has_pointer) item.pointer = PointerPath{entry.module, entry.base, entry.offsets};
    item.active = entry.frozen;
    item.mode = static_cast<FreezeMode>(entry.freeze_mode);
    if (entry.frozen && !entry.frozen_value.empty())
      item.frozen_value = table_format_value(entry.type, entry.frozen_value.data(), entry.frozen_value.size());
    return table_.add(std::move(item), &error);
  }

  bool update(uint64_t id, const api::TablePatch &patch) override {
    if (id > UINT32_MAX) return false;
    return table_.edit(static_cast<uint32_t>(id), [&](TableEntry &entry) {
      if (patch.label) entry.label = *patch.label;
      if (patch.type) entry.type = *patch.type;
      if (patch.length) entry.length = *patch.length;
      if (patch.frozen) entry.active = *patch.frozen;
      if (patch.freeze_mode) entry.mode = static_cast<FreezeMode>(*patch.freeze_mode);
      if (patch.frozen_value)
        entry.frozen_value = table_format_value(entry.type, patch.frozen_value->data(), patch.frozen_value->size());
      /* a value kept from before a type change would not fit the new type */
      if (!entry.active) entry.frozen_value.reset();
    });
  }

  bool remove(uint64_t id) override { return id <= UINT32_MAX && table_.remove(static_cast<uint32_t>(id)); }

private:
  Freezer &freezer_;
  AddressTable table_;
};

class Search final : public api::SearchService {
public:
  Search(MemoryAccess &memory, uint64_t max_hits) : memory_(memory), max_hits_(max_hits) {}

  JobResult pattern(const std::vector<uint8_t> &bytes, const std::vector<uint8_t> &mask,
                    const api::RegionFilter &regions, JobControl &job) override {
    BytePattern pattern{bytes, mask};
    for (size_t i = 0; i < pattern.bytes.size() && i < mask.size(); i++) pattern.bytes[i] &= mask[i];
    const SearchOptions search = options(regions);
    SearchControl control;
    return keep(run_job(job, control, [&] { return search_pattern(memory_, pattern, search, control); }));
  }

  JobResult text(const std::string &text, bool utf16, bool case_sensitive, const api::RegionFilter &regions,
                 JobControl &job) override {
    const TextQuery query{text, utf16 ? TextEncoding::Utf16LE : TextEncoding::Utf8, case_sensitive, false};
    const SearchOptions search = options(regions);
    SearchControl control;
    return keep(run_job(job, control, [&] { return search_text(memory_, query, search, control); }));
  }

  JobResult pointers(Address target, uint64_t max_offset, const api::RegionFilter &regions,
                     JobControl &job) override {
    const SearchOptions search = options(regions);
    const uint32_t reach = static_cast<uint32_t>(std::min<uint64_t>(max_offset, UINT32_MAX));
    SearchControl control;
    PointerResult found = run_job(job, control, [&] { return search_pointers(memory_, target, reach, search, control); });
    if (found.cancelled) return {};
    hits_.clear();
    paths_ = {};
    for (const PointerHit &hit : found.hits) hits_.push_back({hit.slot, target - hit.offset, {}, 0, {}});
    truncated_ = found.truncated;
    job.report(1, hits_.size());
    return {};
  }

  JobResult paths(Address target, uint64_t max_offset, int depth, const api::RegionFilter &regions,
                  JobControl &job) override {
    PointerPathOptions search;
    search.filter = search_filter(regions);
    search.max_offset = static_cast<uint32_t>(std::min<uint64_t>(max_offset, UINT32_MAX));
    search.depth = depth;
    search.max_candidates_per_level = max_hits_;
    search.max_paths = std::min<uint64_t>(max_hits_, 10000);
    const std::vector<Region> map = memory_.regions();
    if (std::none_of(map.begin(), map.end(), is_static_region))
      return {false, "the memory map names no executable or library here: a pointer path needs one to start from"};
    SearchControl control;
    PointerPathResult found = run_job(job, control, [&] { return search_pointer_paths(memory_, target, search, control); });
    if (found.cancelled) return {};
    hits_.clear();
    paths_ = std::move(found);
    truncated_ = paths_.truncated;
    job.report(1, paths_.paths.size());
    return {};
  }

  void reset() override {
    hits_.clear();
    paths_ = {};
    truncated_ = false;
  }
  uint64_t count() override { return hits_.size() + paths_.paths.size(); }
  bool truncated() override { return truncated_; }
  std::vector<api::SearchHit> results(uint64_t offset, size_t limit) override {
    /* paths stay in the engine's compact form: only the page asked for is spelled out */
    std::vector<api::SearchHit> out;
    for (uint64_t i = offset; i < paths_.paths.size() && out.size() < limit; i++) {
      const PointerChain &path = paths_.paths[i];
      const PointerModule &module = paths_.modules[path.module];
      out.push_back({module.base + path.module_offset, 0, module.name, path.module_offset,
                     std::vector<uint32_t>(path.offsets, path.offsets + path.depth)});
    }
    if (!paths_.paths.empty() || offset >= hits_.size()) return out;
    const auto from = hits_.begin() + static_cast<std::ptrdiff_t>(offset);
    return {from, from + static_cast<std::ptrdiff_t>(std::min<uint64_t>(limit, hits_.size() - offset))};
  }

private:
  SearchOptions options(const api::RegionFilter &regions) const {
    SearchOptions out;
    out.filter = search_filter(regions);
    out.max_hits = max_hits_;
    return out;
  }
  /* A cancelled or refused search leaves the last results in place. */
  JobResult keep(SearchResult found) {
    if (!found.error.empty()) return {false, found.error};
    if (found.cancelled) return {};
    hits_.clear();
    paths_ = {};
    for (const Address address : found.hits) hits_.push_back({address, 0, {}, 0, {}});
    truncated_ = found.truncated;
    return {};
  }

  MemoryAccess &memory_;
  uint64_t max_hits_;
  std::vector<api::SearchHit> hits_;
  PointerPathResult paths_; /* the last search was for paths: hits_ is empty then */
  bool truncated_ = false;
};

void append_range(std::vector<api::ByteRange> &ranges, uint32_t offset, uint32_t length) {
  if (!length) return;
  if (!ranges.empty() && ranges.back().offset + ranges.back().length == offset)
    ranges.back().length += length;
  else
    ranges.push_back({offset, length});
}

class View final : public api::ViewService {
public:
  explicit View(MemoryAccess &memory) : memory_(memory) {}

  api::MemoryWindow read(Address address, uint32_t size) override {
    api::MemoryWindow out;
    out.bytes.resize(size);
    /* view/ serves one screen at a time (64 KiB): a larger request is read in slices */
    for (uint32_t done = 0; done < size; done += kViewMaxWindow)
      place(out, done, read_window(memory_, address + done, std::min<size_t>(kViewMaxWindow, size - done)));
    return out;
  }

  api::WindowChanges changes(Address address, uint32_t size) override {
    api::WindowChanges out;
    out.window.bytes.resize(size);
    /* nothing of the last window in this one: there is nothing to compare with */
    out.first = !seen_ || address >= last_end_ || address + size <= last_start_;
    const size_t slices = (size + kViewMaxWindow - 1) / kViewMaxWindow;
    if (out.first)
      watchers_.clear();
    watchers_.resize(slices);
    for (size_t i = 0; i < slices; i++) {
      const uint32_t done = static_cast<uint32_t>(i * kViewMaxWindow);
      ChangeReport report = watchers_[i].poll(memory_, address + done, std::min<size_t>(kViewMaxWindow, size - done));
      place(out.window, done, report.window);
      if (!out.first)
        for (const ChangeRange &range : report.changed)
          append_range(out.changed, done + static_cast<uint32_t>(range.offset), static_cast<uint32_t>(range.length));
    }
    seen_ = true;
    last_start_ = address;
    last_end_ = address + size;
    return out;
  }

private:
  static void place(api::MemoryWindow &out, uint32_t at, const ViewWindow &window) {
    std::copy(window.bytes.begin(), window.bytes.begin() + std::min(window.bytes.size(), out.bytes.size() - at),
              out.bytes.begin() + at);
    for (const ViewSpan &span : window.spans)
      if (span.readable) append_range(out.readable, at + static_cast<uint32_t>(span.offset), static_cast<uint32_t>(span.length));
  }

  MemoryAccess &memory_;
  std::vector<ChangeWatcher> watchers_;
  bool seen_ = false;
  Address last_start_ = 0, last_end_ = 0;
};

class RealBackend final : public api::Backend {
public:
  explicit RealBackend(GlueOptions options) : options_(std::move(options)), freezer_(options_.tick_ms) {
    if (options_.spill_dir.empty()) return;
    mkdir(options_.spill_dir.c_str(), 0777);
    /* files of an instance that was killed: nobody else will remove them */
    if (DIR *dir = opendir(options_.spill_dir.c_str())) {
      while (const dirent *entry = readdir(dir))
        if (std::strncmp(entry->d_name, "scan-", 5) == 0)
          std::remove((options_.spill_dir + "/" + entry->d_name).c_str());
      closedir(dir);
    }
  }

  std::unique_ptr<api::ScanService> make_scan(MemoryAccess &memory) override {
    std::string path;
    if (!options_.spill_dir.empty()) path = options_.spill_dir + "/scan-" + std::to_string(next_scan_++);
    return std::make_unique<Scan>(memory, options_, std::move(path));
  }
  std::unique_ptr<api::TableService> make_table(MemoryAccess &memory) override {
    return std::make_unique<Table>(memory, freezer_);
  }
  std::unique_ptr<api::SearchService> make_search(MemoryAccess &memory) override {
    return std::make_unique<Search>(memory, options_.max_blob_hits);
  }
  std::unique_ptr<api::ViewService> make_view(MemoryAccess &memory) override {
    return std::make_unique<View>(memory);
  }

private:
  const GlueOptions options_;
  std::atomic<unsigned> next_scan_{1};
  Freezer freezer_;
};

} // namespace

std::unique_ptr<api::Backend> make_backend(GlueOptions options) {
  return std::make_unique<RealBackend>(std::move(options));
}

} // namespace memdbg
