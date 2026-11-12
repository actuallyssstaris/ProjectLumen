#include "core/core.hpp"

#include <algorithm>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <type_traits>

namespace memdbg {
namespace {

constexpr size_t kPage = 16384;
constexpr uint64_t kAddressMask = (1ull << 48) - 1;
constexpr uint64_t kRunMax = 0xffff;

bool is_float(ValueType type) { return type == ValueType::F32 || type == ValueType::F64; }
bool is_signed(ValueType type) {
  return type == ValueType::I8 || type == ValueType::I16 || type == ValueType::I32 ||
         type == ValueType::I64;
}

template <class T> T load(const uint8_t *bytes) {
  T value;
  std::memcpy(&value, bytes, sizeof value);
  return value;
}

template <class T> bool near(T value, T target, double tolerance) {
  if constexpr (std::is_floating_point_v<T>)
    return std::fabs(double(value) - double(target)) <= tolerance;
  else
    return value == target;
}

/* Integers wrap like the game's own arithmetic does. */
template <class T> T difference(T to, T from) {
  if constexpr (std::is_floating_point_v<T>) {
    return to - from;
  } else {
    using U = std::make_unsigned_t<T>;
    return T(U(U(to) - U(from)));
  }
}

template <class T> bool matches(const ScanQuery &query, T value, T previous, T a, T b) {
  switch (query.compare) {
  case Compare::Exact: return near(value, a, query.tolerance);
  case Compare::Not: return !near(value, a, query.tolerance);
  case Compare::Greater: return value > a;
  case Compare::Less: return value < a;
  case Compare::Between: return value >= a && value <= b;
  case Compare::Unknown: return true;
  case Compare::Changed: return std::memcmp(&value, &previous, sizeof value) != 0;
  case Compare::Unchanged: return std::memcmp(&value, &previous, sizeof value) == 0;
  case Compare::Increased: return value > previous;
  case Compare::Decreased: return value < previous;
  case Compare::IncreasedBy: return near(difference(value, previous), a, query.tolerance);
  case Compare::DecreasedBy: return near(difference(previous, value), a, query.tolerance);
  }
  return false;
}

bool wanted(Want want, bool has) { return want == Want::Any || (want == Want::Yes) == has; }

} // namespace

std::optional<Compare> parse_compare(std::string_view name) {
  static constexpr std::string_view names[] = {
      "exact", "not", "greater", "less", "between", "unknown", "changed",
      "unchanged", "increased", "decreased", "increased_by", "decreased_by"};
  for (size_t i = 0; i < std::size(names); i++)
    if (name == names[i]) return Compare(i);
  return std::nullopt;
}

std::optional<ParsedValue> parse_value(ValueType type, std::string_view text) {
  const size_t size = value_size(type);
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
  if (!size || text.empty()) return std::nullopt;
  const bool negative = text.front() == '-';
  if (negative || text.front() == '+') text.remove_prefix(1);
  const bool hex = text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
  if (hex) text.remove_prefix(2);
  const char *end = text.data() + text.size();
  auto digit = [](char c) { return c >= '0' && c <= '9'; };

  ParsedValue out;
  double real = 0;
  if (hex || !is_float(type)) {
    uint64_t magnitude = 0;
    const auto [stop, error] = std::from_chars(text.data(), end, magnitude, hex ? 16 : 10);
    if (error != std::errc{} || stop != end) return std::nullopt;
    if (!is_float(type)) {
      const unsigned bits = unsigned(size) * 8;
      const uint64_t all = bits == 64 ? ~0ull : (1ull << bits) - 1;
      const uint64_t top = 1ull << (bits - 1);
      const uint64_t limit = negative ? (is_signed(type) ? top : 0)
                                      : (hex || !is_signed(type) ? all : top - 1);
      if (magnitude > limit) return std::nullopt;
      const uint64_t raw = negative ? 0 - magnitude : magnitude;
      std::memcpy(out.bytes.data(), &raw, size);
      return out;
    }
    real = double(magnitude);
    out.rounded_tolerance = 0.5;
  } else {
    size_t at = 0, digits = 0;
    int fraction = 0, exponent = 0;
    for (; at < text.size() && digit(text[at]); at++) digits++;
    if (at < text.size() && text[at] == '.')
      for (at++; at < text.size() && digit(text[at]); at++) digits++, fraction++;
    if (!digits) return std::nullopt;
    if (at < text.size() && (text[at] == 'e' || text[at] == 'E')) {
      at++;
      if (at + 1 < text.size() && text[at] == '+' && digit(text[at + 1])) at++;
      const auto [stop, error] = std::from_chars(text.data() + at, end, exponent);
      if (error != std::errc{} || stop != end) return std::nullopt;
      at = text.size();
    }
    if (at != text.size()) return std::nullopt;
    real = std::strtod(std::string(text).c_str(), nullptr);
    out.rounded_tolerance = 0.5 * std::pow(10.0, -double(std::clamp(fraction - exponent, 0, 300)));
  }
  if (negative) real = -real;
  if (!std::isfinite(real)) return std::nullopt;
  if (type == ValueType::F32) {
    if (std::fabs(real) > double(FLT_MAX)) return std::nullopt;
    const float narrow = float(real);
    std::memcpy(out.bytes.data(), &narrow, sizeof narrow);
  } else {
    std::memcpy(out.bytes.data(), &real, sizeof real);
  }
  return out;
}

std::string format_value(ValueType type, const uint8_t *bytes) {
  const size_t size = value_size(type);
  if (!size) return {};
  char text[40];
  if (is_float(type)) {
    const bool narrow = type == ValueType::F32;
    const double real = narrow ? double(load<float>(bytes)) : load<double>(bytes);
    for (int precision = narrow ? 6 : 15, last = narrow ? 9 : 17;; precision++) {
      std::snprintf(text, sizeof text, "%.*g", precision, real);
      const double back = narrow ? double(std::strtof(text, nullptr)) : std::strtod(text, nullptr);
      if (precision == last || back == real) return text;
    }
  }
  uint64_t raw = 0;
  std::memcpy(&raw, bytes, size);
  const unsigned shift = 64 - unsigned(size) * 8;
  const auto stop = is_signed(type)
                        ? std::to_chars(text, text + sizeof text, int64_t(raw << shift) >> shift)
                        : std::to_chars(text, text + sizeof text, raw);
  return std::string(text, stop.ptr);
}

Scanner::Store::~Store() {
  if (!file_) return;
  std::fclose(file_);
  std::remove(path_.c_str());
}

bool Scanner::Store::open(const std::string &path) {
  path_ = path;
  file_ = std::fopen(path.c_str(), "w+b");
  /* an unknown-value scan writes all the memory it walks: big writes, not the C library's few KB at a time */
  if (file_) std::setvbuf(file_, nullptr, _IOFBF, 1u << 20);
  return file_ != nullptr;
}

bool Scanner::Store::append(const uint8_t *data, size_t size) {
  if (file_) return std::fwrite(data, 1, size, file_) == size;
  ram_.insert(ram_.end(), data, data + size);
  return true;
}

bool Scanner::Store::read(uint64_t offset, uint8_t *out, size_t size) {
  if (!size) return true;
  if (file_)
    return fseeko(file_, off_t(offset), SEEK_SET) == 0 && std::fread(out, 1, size, file_) == size;
  if (offset + size > ram_.size()) return false;
  std::copy_n(ram_.begin() + std::ptrdiff_t(offset), size, out);
  return true;
}

std::unique_ptr<Scanner::Generation> Scanner::make_generation() {
  auto generation = std::make_unique<Generation>();
  if (!limits_.spill_path.empty() &&
      !generation->values.open(limits_.spill_path + "." + std::to_string(serial_++)))
    return nullptr;
  return generation;
}

/* `hits` > 1 only when the values are back to back in memory (stride == value size). */
bool Scanner::emit(Generation &out, Address address, const uint8_t *values, uint64_t hits) {
  const size_t size = value_size(type_);
  while (hits) {
    const uint64_t in_last = out.runs.empty() ? 0 : out.runs.back() >> 48;
    const bool extend = in_last && in_last < kRunMax && out.next == address;
    uint64_t take = std::min({hits, extend ? kRunMax - in_last : kRunMax, limits_.max_hits - out.count});
    const uint64_t ram = out.runs.size() * 8 + out.values.ram_bytes() + (extend ? 0 : 8);
    if (ram > limits_.max_ram_bytes) take = 0;
    else if (!out.values.on_file()) take = std::min(take, (limits_.max_ram_bytes - ram) / size);
    if (!take || !out.values.append(values, take * size)) {
      out.truncated = true;
      return false;
    }
    if (extend) out.runs.back() += take << 48;
    else out.runs.push_back(address | take << 48);
    out.count += take;
    out.next = address += take * stride_;
    values += take * size;
    hits -= take;
  }
  return true;
}

void Scanner::read_span(Address address, size_t size) {
  buffer_.resize(size);
  spans_.clear();
  read_split(address, size, 0);
}

/* One read; when it fails, halves at page boundaries so only the dead pages are lost. */
void Scanner::read_split(Address address, size_t size, size_t offset) {
  if (memory_.read(address, buffer_.data() + offset, size)) {
    if (!spans_.empty() && spans_.back().offset + spans_.back().size == offset)
      spans_.back().size += size;
    else
      spans_.push_back({offset, size});
    return;
  }
  const Address end = address + size;
  Address middle = (address + size / 2 + kPage - 1) & ~Address(kPage - 1);
  if (middle >= end) middle = (address + size / 2) & ~Address(kPage - 1);
  if (middle <= address || middle >= end) return; /* inside one page: gone */
  read_split(address, size_t(middle - address), offset);
  read_split(middle, size_t(end - middle), offset + size_t(middle - address));
}

template <class T>
bool Scanner::scan_values(Generation &out, const ScanQuery &query, Address address,
                          const uint8_t *now, const uint8_t *before, uint64_t count) {
  T a = load<T>(query.value.data()), b = load<T>(query.value2.data());
  if (query.compare == Compare::Between && b < a) std::swap(a, b);
  const bool packed = stride_ == sizeof(T);
  uint64_t first = 0, i = 0; /* [first, i): matches in a row, stored with one emit */
  auto flush = [&] {
    return first == i || emit(out, address + first * stride_, now + first * stride_, i - first);
  };
  for (; i < count; i++) {
    const T value = load<T>(now + i * stride_);
    const bool hit = matches(query, value, before ? load<T>(before + i * sizeof(T)) : value, a, b);
    if (hit && packed) continue;
    if (!flush()) return false;
    if (hit && !emit(out, address + i * stride_, now + i * stride_, 1)) return false;
    first = i + 1;
  }
  return flush();
}

bool Scanner::scan_typed(Generation &out, const ScanQuery &query, Address address,
                         const uint8_t *now, const uint8_t *before, uint64_t count) {
  switch (type_) {
  case ValueType::I8: return scan_values<int8_t>(out, query, address, now, before, count);
  case ValueType::U8: return scan_values<uint8_t>(out, query, address, now, before, count);
  case ValueType::I16: return scan_values<int16_t>(out, query, address, now, before, count);
  case ValueType::U16: return scan_values<uint16_t>(out, query, address, now, before, count);
  case ValueType::I32: return scan_values<int32_t>(out, query, address, now, before, count);
  case ValueType::U32: return scan_values<uint32_t>(out, query, address, now, before, count);
  case ValueType::I64: return scan_values<int64_t>(out, query, address, now, before, count);
  case ValueType::U64: return scan_values<uint64_t>(out, query, address, now, before, count);
  case ValueType::F32: return scan_values<float>(out, query, address, now, before, count);
  case ValueType::F64: return scan_values<double>(out, query, address, now, before, count);
  default: return false;
  }
}

ScanStatus Scanner::first_scan(const FirstScan &scan, ScanControl &control) {
  const size_t size = value_size(scan.type);
  if (!size || scan.query.compare > Compare::Unknown) return ScanStatus::Invalid;
  reset();
  type_ = scan.type;
  stride_ = scan.alignment ? scan.alignment : size;
  auto fresh = make_generation();
  if (!fresh) return ScanStatus::Failed;

  struct Range { Address start, end; };
  std::vector<Range> ranges;
  uint64_t total = 0, done = 0;
  for (const Region &region : memory_.regions()) {
    const Address start = std::max(region.start, scan.regions.start);
    const Address end = std::min({region.end, scan.regions.end, kAddressMask + 1});
    if (!(region.protection & kRead) || start >= end ||
        !wanted(scan.regions.writable, region.protection & kWrite) ||
        !wanted(scan.regions.executable, region.protection & kExecute) ||
        !wanted(scan.regions.graphics, region.protection & kGraphics) ||
        (scan.regions.exclude && scan.regions.exclude(region)))
      continue;
    ranges.push_back({start, end});
    total += end - start;
  }

  const size_t chunk = std::max(limits_.chunk_size, kPage);
  bool room = true;
  for (const Range &range : ranges) {
    for (Address at = range.start; room && at < range.end;) {
      if (control.cancel) return ScanStatus::Cancelled;
      const size_t step = size_t(std::min<uint64_t>(chunk, range.end - at));
      const Address stop = at + step; /* values starting from here belong to the next chunk */
      /* A value may start in this chunk and end in the next: read its tail too. */
      const size_t tail = stride_ >= size && stop % stride_ == 0 ? 0 : size - 1;
      read_span(at, size_t(std::min<uint64_t>(step + tail, range.end - at)));
      for (size_t i = 0; room && i < spans_.size(); i++) {
        const Address low = (at + spans_[i].offset + stride_ - 1) / stride_ * stride_;
        const Address high = at + spans_[i].offset + spans_[i].size;
        if (low >= stop || low + size > high) continue;
        const uint64_t count = std::min((high - size - low) / stride_, (stop - 1 - low) / stride_) + 1;
        room = scan_typed(*fresh, scan.query, low, buffer_.data() + (low - at), nullptr, count);
      }
      at = stop;
      done += step;
      control.progress = float(double(done) / double(total));
      control.hits = fresh->count;
    }
  }
  /* out of room: the progress stays where the scan stopped, so the caller can say how much was covered */
  if (room) control.progress = 1;
  control.hits = fresh->count;
  current_ = std::move(fresh);
  return ScanStatus::Done;
}

ScanStatus Scanner::next_scan(const ScanQuery &query, ScanControl &control) {
  if (!current_ || query.compare == Compare::Unknown) return ScanStatus::Invalid;
  previous_.reset(); /* never three result sets alive */
  auto fresh = make_generation();
  if (!fresh) return ScanStatus::Failed;
  Generation &old = *current_;
  fresh->truncated = old.truncated;

  const size_t size = value_size(type_);
  const size_t chunk = std::max(limits_.chunk_size, kPage);
  const uint64_t window_hits = chunk / size; /* bounds before_ to one chunk */
  /* Reads never cross a region: hits in memory that is gone cost no read at all. */
  const std::vector<Region> regions = memory_.regions();
  size_t region = 0, run = 0;
  uint64_t in_run = 0, index = 0;
  auto run_count = [&] { return old.runs[run] >> 48; };
  auto address_now = [&] { return (old.runs[run] & kAddressMask) + in_run * stride_; };
  auto advance = [&](uint64_t hits) {
    index += hits;
    in_run += hits;
    if (in_run == run_count()) run++, in_run = 0;
  };

  bool room = true;
  while (room && run < old.runs.size()) {
    if (control.cancel) return ScanStatus::Cancelled;
    control.progress = float(double(index) / double(old.count));
    control.hits = fresh->count;
    const Address start = address_now();
    while (region < regions.size() && regions[region].end <= start) region++;
    if (region == regions.size()) break;
    const Region &home = regions[region];
    if (home.start > start || !(home.protection & kRead)) {
      const Address target = home.start > start ? home.start : home.end;
      advance(std::min(run_count() - in_run, (target - start + stride_ - 1) / stride_));
      continue;
    }

    /* A window: hits close to each other, read with one read. */
    const Address limit = std::min<Address>(start + chunk, home.end);
    const uint64_t first = index;
    Address end = start;
    uint64_t hits = 0;
    segments_.clear();
    while (run < old.runs.size() && hits < window_hits) {
      const Address address = address_now();
      if ((hits && address > end + kPage) || address + size > limit) break;
      const uint64_t take = std::min({run_count() - in_run, (limit - size - address) / stride_ + 1,
                                      window_hits - hits});
      segments_.push_back({address, take});
      end = address + (take - 1) * stride_ + size;
      hits += take;
      advance(take);
    }
    if (!hits) { /* the value runs past the end of its region */
      advance(1);
      continue;
    }
    read_span(start, size_t(end - start));
    before_.resize(hits * size);
    if (!old.values.read(first * size, before_.data(), before_.size())) return ScanStatus::Failed;
    const uint8_t *before = before_.data();
    for (const Segment &segment : segments_) {
      for (size_t i = 0; room && i < spans_.size(); i++) {
        const Address low = start + spans_[i].offset, high = low + spans_[i].size;
        if (high < segment.address + size) continue;
        const uint64_t from = low > segment.address ? (low - segment.address + stride_ - 1) / stride_ : 0;
        const uint64_t to = std::min(segment.count - 1, (high - size - segment.address) / stride_);
        if (from > to) continue;
        const Address address = segment.address + from * stride_;
        room = scan_typed(*fresh, query, address, buffer_.data() + (address - start),
                          before + from * size, to - from + 1);
      }
      before += segment.count * size;
    }
  }
  control.progress = 1;
  control.hits = fresh->count;
  previous_ = std::move(current_);
  current_ = std::move(fresh);
  return ScanStatus::Done;
}

bool Scanner::undo() {
  if (!previous_) return false;
  current_ = std::move(previous_);
  return true;
}

void Scanner::reset() {
  current_.reset();
  previous_.reset();
}

std::vector<Hit> Scanner::page(uint64_t offset, size_t limit) {
  std::vector<Hit> out;
  if (!current_ || offset >= current_->count) return out;
  limit = size_t(std::min<uint64_t>(limit, current_->count - offset));
  const size_t size = value_size(type_);
  std::vector<uint8_t> values(limit * size);
  if (!current_->values.read(offset * size, values.data(), values.size())) return out;
  out.reserve(limit);
  uint64_t passed = 0;
  /* shortcut: walks the runs from the start for every page, index them if deep pages of millions of scattered hits get slow */
  for (const uint64_t run : current_->runs) {
    const uint64_t hits = run >> 48;
    for (uint64_t i = offset > passed ? offset - passed : 0; i < hits && out.size() < limit; i++) {
      Hit hit{(run & kAddressMask) + i * stride_, {}};
      std::memcpy(hit.previous.data(), values.data() + out.size() * size, size);
      out.push_back(hit);
    }
    passed += hits;
    if (out.size() == limit) break;
  }
  return out;
}

uint64_t Scanner::ram_bytes() const {
  uint64_t bytes = 0;
  for (const Generation *generation : {current_.get(), previous_.get()})
    if (generation) bytes += generation->runs.size() * 8 + generation->values.ram_bytes();
  return bytes;
}

} // namespace memdbg
