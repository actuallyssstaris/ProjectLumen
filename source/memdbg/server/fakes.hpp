/* In-memory stand-ins for the interfaces of api.hpp: enough of a scan, table,
 * search and viewer to test the API, and to run the page against FakeMemory.
 * Not the real engines: whole regions are read at once and ordering compares
 * treat every value as an unsigned integer. */
#pragma once

#include "memdbg/fake_memory.hpp"
#include "search/search.hpp"
#include "server/api.hpp"

#include <chrono>
#include <cstring>
#include <map>
#include <thread>

namespace memdbg::api {

/* What the tests turn to make a job slow, fail or overflow. */
struct FakeKnobs {
  std::atomic<int> steps{1};         /* a job reports progress this many times */
  std::atomic<int> step_ms{0};       /* and sleeps this long at each */
  std::atomic<bool> fail{false};     /* the next job fails with "fake failure" */
  std::atomic<uint64_t> max_hits{1000};
  std::atomic<int> running{0};       /* jobs inside a service right now */
};

/* false when cancelled. */
inline bool fake_work(const FakeKnobs &knobs, JobControl &control) {
  const int steps = knobs.steps;
  for (int i = 0; i < steps; i++) {
    if (control.cancelled()) return false;
    control.report(static_cast<double>(i) / steps, 0);
    if (knobs.step_ms) std::this_thread::sleep_for(std::chrono::milliseconds(knobs.step_ms));
  }
  return !control.cancelled();
}

struct FakeRunning {
  explicit FakeRunning(FakeKnobs &knobs) : knobs_(knobs) { knobs_.running++; }
  ~FakeRunning() { knobs_.running--; }
  FakeKnobs &knobs_;
};

inline bool fake_region_wanted(const Region &region, const RegionFilter &filter) {
  if (!(region.protection & kRead)) return false;
  if (filter.writable && *filter.writable != !!(region.protection & kWrite)) return false;
  if (filter.executable && *filter.executable != !!(region.protection & kExecute)) return false;
  if (filter.graphics && *filter.graphics != !!(region.protection & kGraphics)) return false;
  return region.start < filter.end && region.end > filter.start;
}

/* Calls visit(address, bytes left, pointer) at every address of the wanted regions. */
template <typename Visit>
void fake_walk(MemoryAccess &memory, const RegionFilter &filter, size_t step, Visit visit) {
  for (const Region &region : memory.regions()) {
    if (!fake_region_wanted(region, filter)) continue;
    std::vector<uint8_t> bytes(region.end - region.start);
    if (!memory.read(region.start, bytes.data(), bytes.size())) continue;
    for (size_t at = 0; at < bytes.size(); at += step) {
      const Address address = region.start + at;
      if (address >= filter.start && address < filter.end)
        visit(address, bytes.size() - at, bytes.data() + at);
    }
  }
}

inline uint64_t fake_number(const uint8_t *data, size_t size) {
  uint64_t out = 0;
  if (size) std::memcpy(&out, data, size < 8 ? size : 8);
  return out;
}

class FakeScan final : public ScanService {
public:
  FakeScan(MemoryAccess &memory, FakeKnobs &knobs) : memory_(memory), knobs_(knobs) {}

  JobResult first(const ScanRequest &request, JobControl &control) override {
    FakeRunning running(knobs_);
    if (knobs_.fail) return {false, "fake failure"};
    if (!fake_work(knobs_, control)) return {};
    last = request;
    size_ = value_size(request.type) ? value_size(request.type) : request.value.size();
    std::vector<ScanHit> hits;
    bool truncated = false;
    fake_walk(memory_, request.regions, request.alignment, [&](Address address, size_t left, const uint8_t *data) {
      if (left < size_ || !matches(request, data, nullptr)) return;
      if (hits.size() >= knobs_.max_hits) truncated = true;
      else hits.push_back({address, std::vector<uint8_t>(data, data + size_)});
    });
    hits_ = std::move(hits);
    truncated_ = truncated;
    undo_.clear();
    has_undo_ = false;
    control.report(1, hits_.size());
    return {};
  }

  JobResult next(const ScanRequest &request, JobControl &control) override {
    FakeRunning running(knobs_);
    if (knobs_.fail) return {false, "fake failure"};
    if (!fake_work(knobs_, control)) return {};
    last = request;
    std::vector<ScanHit> kept;
    std::vector<uint8_t> now(size_);
    for (const ScanHit &hit : hits_)
      if (memory_.read(hit.address, now.data(), size_) && matches(request, now.data(), hit.previous.data()))
        kept.push_back({hit.address, now});
    undo_ = std::move(hits_);
    has_undo_ = true;
    hits_ = std::move(kept);
    control.report(1, hits_.size());
    return {};
  }

  bool undo() override {
    if (!has_undo_) return false;
    hits_ = std::move(undo_);
    undo_.clear();
    has_undo_ = false;
    return true;
  }
  void reset() override {
    hits_.clear();
    undo_.clear();
    has_undo_ = truncated_ = false;
  }
  uint64_t count() override { return hits_.size(); }
  bool truncated() override { return truncated_; }
  std::vector<ScanHit> results(uint64_t offset, size_t limit) override {
    std::vector<ScanHit> out;
    for (uint64_t i = offset; i < hits_.size() && out.size() < limit; i++) out.push_back(hits_[i]);
    return out;
  }

  ScanRequest last; /* what the server handed over, for the tests to inspect */

private:
  bool matches(const ScanRequest &request, const uint8_t *now, const uint8_t *before) {
    const uint64_t value = fake_number(now, size_);
    const uint64_t wanted = fake_number(request.value.data(), request.value.size());
    const uint64_t old = before ? fake_number(before, size_) : 0;
    const bool same_bytes = request.value.size() == size_ && !std::memcmp(now, request.value.data(), size_);
    switch (request.compare) {
    case Compare::Exact: return same_bytes;
    case Compare::Not: return !same_bytes;
    case Compare::Greater: return value > wanted;
    case Compare::Less: return value < wanted;
    case Compare::Between:
      return value >= wanted && value <= fake_number(request.value2.data(), request.value2.size());
    case Compare::Unknown: return true;
    case Compare::Changed: return std::memcmp(now, before, size_) != 0;
    case Compare::Unchanged: return std::memcmp(now, before, size_) == 0;
    case Compare::Increased: return value > old;
    case Compare::Decreased: return value < old;
    case Compare::IncreasedBy: return value == old + wanted;
    case Compare::DecreasedBy: return value == old - wanted;
    }
    return false;
  }

  MemoryAccess &memory_;
  FakeKnobs &knobs_;
  size_t size_ = 0;
  std::vector<ScanHit> hits_, undo_;
  bool has_undo_ = false, truncated_ = false;
};

/* Frozen entries are written on every list(): the fake has no thread. */
class FakeTable final : public TableService {
public:
  explicit FakeTable(MemoryAccess &memory) : memory_(memory) {}

  std::vector<TableEntry> list() override {
    for (TableEntry &entry : entries_) {
      if (entry.has_pointer) {
        Address at = entry.base;
        entry.resolved = entry.module.empty();
        for (const Region &region : entry.module.empty() ? std::vector<Region>() : memory_.regions())
          if (!entry.resolved && region.name == entry.module) {
            at += region.start;
            entry.resolved = true;
          }
        for (const int64_t offset : entry.offsets) {
          Address pointer = 0;
          entry.resolved = entry.resolved && memory_.read(at, &pointer, 8);
          at = pointer + static_cast<uint64_t>(offset);
        }
        entry.address = entry.resolved ? at : 0;
      }
      if (entry.frozen && entry.resolved)
        memory_.write(entry.address, entry.frozen_value.data(), entry.frozen_value.size());
    }
    return entries_;
  }
  uint64_t add(const TableEntry &entry, std::string &error) override {
    if (entry.label == "refuse") {
      error = "fake refusal";
      return 0;
    }
    entries_.push_back(entry);
    entries_.back().id = next_id_++;
    return entries_.back().id;
  }
  bool update(uint64_t id, const TablePatch &patch) override {
    for (TableEntry &entry : entries_) {
      if (entry.id != id) continue;
      if (patch.label) entry.label = *patch.label;
      if (patch.type) entry.type = *patch.type;
      if (patch.length) entry.length = *patch.length;
      if (patch.frozen) entry.frozen = *patch.frozen;
      if (patch.frozen_value) entry.frozen_value = *patch.frozen_value;
      if (patch.freeze_mode) entry.freeze_mode = *patch.freeze_mode;
      return true;
    }
    return false;
  }
  bool remove(uint64_t id) override {
    for (size_t i = 0; i < entries_.size(); i++)
      if (entries_[i].id == id) {
        entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
      }
    return false;
  }

private:
  MemoryAccess &memory_;
  std::vector<TableEntry> entries_;
  uint64_t next_id_ = 1;
};

class FakeSearch final : public SearchService {
public:
  FakeSearch(MemoryAccess &memory, FakeKnobs &knobs) : memory_(memory), knobs_(knobs) {}

  JobResult pattern(const std::vector<uint8_t> &bytes, const std::vector<uint8_t> &mask,
                    const RegionFilter &regions, JobControl &control) override {
    return run(control, regions, 1, [&](size_t left, const uint8_t *data, SearchHit &) {
      if (left < bytes.size()) return false;
      for (size_t i = 0; i < bytes.size(); i++)
        if ((data[i] & mask[i]) != (bytes[i] & mask[i])) return false;
      return true;
    });
  }
  /* ASCII only: enough to see the flags arrive. */
  JobResult text(const std::string &text, bool utf16, bool case_sensitive,
                 const RegionFilter &regions, JobControl &control) override {
    const size_t width = utf16 ? 2 : 1;
    const auto fold = [&](uint8_t c) {
      return !case_sensitive && c >= 'A' && c <= 'Z' ? static_cast<uint8_t>(c + 32) : c;
    };
    return run(control, regions, 1, [&](size_t left, const uint8_t *data, SearchHit &) {
      if (left < text.size() * width) return false;
      for (size_t i = 0; i < text.size(); i++)
        if (fold(data[i * width]) != fold(static_cast<uint8_t>(text[i])) || (utf16 && data[i * 2 + 1]))
          return false;
      return true;
    });
  }
  JobResult pointers(Address target, uint64_t max_offset, const RegionFilter &regions,
                     JobControl &control) override {
    return run(control, regions, 8, [&](size_t left, const uint8_t *data, SearchHit &hit) {
      if (left < 8) return false;
      std::memcpy(&hit.value, data, 8);
      return hit.value <= target && target - hit.value <= max_offset;
    });
  }
  /* The real engine: a fake of it would be as long. */
  JobResult paths(Address target, uint64_t max_offset, int depth, const RegionFilter &regions,
                  JobControl &control) override {
    FakeRunning running(knobs_);
    if (knobs_.fail) return {false, "fake failure"};
    if (!fake_work(knobs_, control)) return {};
    PointerPathOptions options;
    options.filter.writable = regions.writable;
    options.filter.executable = regions.executable;
    options.filter.start = regions.start;
    options.filter.end = regions.end;
    options.max_offset = static_cast<uint32_t>(max_offset);
    options.depth = depth;
    options.max_paths = knobs_.max_hits;
    SearchControl engine;
    const PointerPathResult found = search_pointer_paths(memory_, target, options, engine);
    hits_.clear();
    truncated_ = found.truncated;
    for (const PointerChain &path : found.paths)
      hits_.push_back({found.modules[path.module].base + path.module_offset, 0, found.modules[path.module].name,
                       path.module_offset, std::vector<uint32_t>(path.offsets, path.offsets + path.depth)});
    control.report(1, hits_.size());
    return {};
  }
  void reset() override { hits_.clear(); }
  uint64_t count() override { return hits_.size(); }
  bool truncated() override { return truncated_; }
  std::vector<SearchHit> results(uint64_t offset, size_t limit) override {
    std::vector<SearchHit> out;
    for (uint64_t i = offset; i < hits_.size() && out.size() < limit; i++) out.push_back(hits_[i]);
    return out;
  }

private:
  template <typename Match>
  JobResult run(JobControl &control, const RegionFilter &regions, size_t step, Match match) {
    FakeRunning running(knobs_);
    if (knobs_.fail) return {false, "fake failure"};
    if (!fake_work(knobs_, control)) return {};
    hits_.clear();
    truncated_ = false;
    fake_walk(memory_, regions, step, [&](Address address, size_t left, const uint8_t *data) {
      SearchHit hit{address, 0, {}, 0, {}};
      if (!match(left, data, hit)) return;
      if (hits_.size() >= knobs_.max_hits) truncated_ = true;
      else hits_.push_back(hit);
    });
    control.report(1, hits_.size());
    return {};
  }

  MemoryAccess &memory_;
  FakeKnobs &knobs_;
  std::vector<SearchHit> hits_;
  bool truncated_ = false;
};

class FakeView final : public ViewService {
public:
  explicit FakeView(MemoryAccess &memory) : memory_(memory) {}

  MemoryWindow read(Address address, uint32_t size) override {
    MemoryWindow window;
    window.bytes.resize(size);
    for (const Region &region : memory_.regions()) {
      const Address from = std::max(region.start, address);
      const Address to = std::min<Address>(region.end, address + size);
      if (from >= to || !memory_.read(from, window.bytes.data() + (from - address), to - from)) continue;
      window.readable.push_back({static_cast<uint32_t>(from - address), static_cast<uint32_t>(to - from)});
    }
    return window;
  }
  WindowChanges changes(Address address, uint32_t size) override {
    WindowChanges out;
    out.window = read(address, size);
    const auto key = std::make_pair(address, size);
    const auto before = seen_.find(key);
    out.first = before == seen_.end();
    if (!out.first)
      for (uint32_t i = 0; i < size; i++)
        if (before->second[i] != out.window.bytes[i]) {
          if (!out.changed.empty() && out.changed.back().offset + out.changed.back().length == i)
            out.changed.back().length++;
          else
            out.changed.push_back({i, 1});
        }
    seen_.clear(); /* one window remembered: the viewer shows one */
    seen_[key] = out.window.bytes;
    return out;
  }

private:
  MemoryAccess &memory_;
  std::map<std::pair<Address, uint32_t>, std::vector<uint8_t>> seen_;
};

class FakeBackend final : public Backend {
public:
  std::unique_ptr<ScanService> make_scan(MemoryAccess &memory) override {
    return std::make_unique<FakeScan>(memory, knobs);
  }
  std::unique_ptr<TableService> make_table(MemoryAccess &memory) override {
    return std::make_unique<FakeTable>(memory);
  }
  std::unique_ptr<SearchService> make_search(MemoryAccess &memory) override {
    return std::make_unique<FakeSearch>(memory, knobs);
  }
  std::unique_ptr<ViewService> make_view(MemoryAccess &memory) override {
    return std::make_unique<FakeView>(memory);
  }
  FakeKnobs knobs;
};

/* Processes whose memory the test owns; open() hands out a forwarding handle. */
class FakeProcesses final : public ProcessSource {
public:
  void add(ProcessInfo info, MemoryAccess *memory) { processes_.push_back({std::move(info), memory}); }
  std::vector<ProcessInfo> list() override {
    std::vector<ProcessInfo> out;
    for (const auto &process : processes_) out.push_back(process.first);
    return out;
  }
  std::unique_ptr<MemoryAccess> open(int pid) override {
    for (const auto &process : processes_)
      if (process.first.pid == pid && process.second) return std::make_unique<Handle>(*process.second);
    return nullptr;
  }

private:
  class Handle final : public MemoryAccess {
  public:
    explicit Handle(MemoryAccess &memory) : memory_(memory) {}
    bool read(Address address, void *out, size_t size) override { return memory_.read(address, out, size); }
    bool write(Address address, const void *data, size_t size) override { return memory_.write(address, data, size); }
    std::vector<Region> regions() override { return memory_.regions(); }

  private:
    MemoryAccess &memory_;
  };
  std::vector<std::pair<ProcessInfo, MemoryAccess *>> processes_;
};

} // namespace memdbg::api
