/* Memory Debugger: backend of the memory viewer pane (hex window, change
 * highlight, data inspector, region tree, go-to expressions). */
#pragma once

#include "memdbg/types.hpp"

#include <string_view>

namespace memdbg {

/* ---- hex window ---- */

constexpr size_t kViewMaxWindow = 64 * 1024;

/* One run of the window: bytes [offset, offset + length) share readability and region. */
struct ViewSpan {
  size_t offset = 0;
  size_t length = 0;
  bool readable = false;
  int region = -1; /* index into ViewWindow::regions, -1 when unmapped */
};

struct ViewWindow {
  Address address = 0;
  std::vector<uint8_t> bytes;  /* unreadable bytes are 0 */
  std::vector<ViewSpan> spans; /* cover the whole window, in order, merged */
  std::vector<Region> regions; /* only the regions the window touches */
  bool truncated = false;      /* size was cut to kViewMaxWindow or to the end of the address space */
};

/* Reads [address, address + size): one read per region piece, per 4 KiB page only where that fails. */
ViewWindow read_window(MemoryAccess &memory, Address address, size_t size);

/* The same memory with its map kept for a while: the viewer asks for a few bytes every second, and
 * listing the map of a big game takes a tenth of a second each time. regions() is read again after
 * `fresh_ms` (short: a region the game maps meanwhile must show up soon), and after a read that failed (the map may have changed), but then not more often than
 * every `retry_ms`. Reads and writes go straight through. `memory` must outlive it. */
std::unique_ptr<MemoryAccess> make_map_cache(MemoryAccess &memory, int fresh_ms = 2000, int retry_ms = 1000);

/* ---- change tracking ---- */

struct ChangeRange {
  size_t offset = 0;
  size_t length = 0;
};

struct ChangeReport {
  ViewWindow window;
  std::vector<ChangeRange> changed; /* bytes that differ from the previous poll */
  /* Per byte: 0 = no recent change, 1 = changed in this poll, k = changed k-1 polls ago (k <= fade). */
  std::vector<uint8_t> ages;
};

/* One per watched view. Keeps one snapshot of at most kViewMaxWindow bytes; a window
 * that moves (scrolling) keeps the history of the bytes that stay in view. */
class ChangeWatcher {
public:
  explicit ChangeWatcher(uint8_t fade_polls = 8) : fade_(fade_polls ? fade_polls : 1) {}
  ChangeReport poll(MemoryAccess &memory, Address address, size_t size);
  void reset();

private:
  uint8_t fade_;
  Address address_ = 0;
  std::vector<uint8_t> previous_, known_, ages_;
};

/* ---- data inspector ---- */

constexpr size_t kInspectTextBytes = 32; /* UTF-8 bytes / UTF-16 bytes shown at most */
constexpr size_t kInspectHexBytes = 16;

struct InspectField {
  std::string name;   /* i8 u8 i16 u16 i32 u32 i64 u64 f32 f64 pointer utf8 utf16 hex */
  std::string text;   /* always valid UTF-8; "??" for an unreadable number */
  std::string detail; /* pointer: where it points; text: "invalid ..." when bytes were replaced */
  bool readable = false; /* false: the value (or the tail of a text/hex field) could not be read */
};

struct Inspection {
  Address address = 0;
  size_t available = 0; /* readable bytes from address, up to what the inspector looks at */
  std::vector<InspectField> fields;
};

Inspection inspect(MemoryAccess &memory, Address address);

/* ---- regions ---- */

enum class RegionKind : uint8_t { Executable, Library, Heap, Stack, Other };

/* Executable: "executable"/"eboot.bin"; Library: *.prx *.sprx *.so; Heap: unnamed or "anon:*";
 * Stack: the name contains "stack"; Other: the rest. Names compare without case, paths by basename. */
RegionKind region_kind(const Region &region);

struct RegionGroup {
  RegionKind kind = RegionKind::Other;
  std::string name;   /* module name, or "anonymous" / "stacks" / "other" */
  Address start = 0;  /* lowest start */
  Address end = 0;    /* highest end */
  uint64_t size = 0;  /* sum of the members */
  uint32_t protection = 0;       /* union of the members */
  std::vector<uint32_t> members; /* indexes into the list given to summarize_regions */
};

struct RegionSummary {
  std::vector<RegionGroup> groups; /* executable, libraries (address order), anonymous, stacks, other */
  uint64_t total_bytes = 0;
  uint64_t readable_bytes = 0;
  uint64_t writable_bytes = 0;
};

RegionSummary summarize_regions(const std::vector<Region> &regions);

/* ---- modules ---- */

/* The executable or one library: every region of one name. */
struct Module {
  std::string name;        /* the regions' name as the map has it ("executable", "libc.prx") */
  RegionKind kind = RegionKind::Library;
  Address base = 0;        /* lowest start: what "name+offset" counts from */
  Address end = 0;         /* highest end */
  uint64_t size = 0;       /* bytes mapped, without the gaps between its regions */
  uint32_t protection = 0; /* union of its regions */
  uint32_t regions = 0;
};

struct ModuleMap {
  struct Piece {
    Address start = 0, end = 0;
    uint32_t module = 0; /* index into modules */
  };
  std::vector<Module> modules; /* by base */
  std::vector<Piece> pieces;   /* every region of a module, by start */
};

ModuleMap map_modules(const std::vector<Region> &regions);
/* The module whose region holds the address, or nullptr. */
const Module *module_at(const ModuleMap &map, Address address);
/* "libc.prx+0x2a000" (from the module's base), or "" outside every module. */
std::string module_relative(const ModuleMap &map, Address address);
/* By exact name; "eboot.bin" and "eboot" also find "executable". */
const Module *find_module(const ModuleMap &map, std::string_view name);

enum class ScanPreset : uint8_t { GameData, Writable, Code, Readable };

/* The console's own mappings, told by name: "stack guard" and "Sce*" (also "/Sce*") unless the
 * name has "Heap" or "Tls" (SceLibcHeap holds the game's malloc, SceKernelPrimaryTcbTls its
 * thread locals, SceSaveDataHeap its save buffers). Left out: GPU driver (SceGnm*, SceAgc*),
 * SceKernelInternalMemory, network/NP/voice/audio buffers, system thread stacks. Unnamed: never. */
bool is_system_region(const Region &region);

/* GameData: readable + writable + not executable + not kGraphics + not is_system_region; all a
 * PS4 game's thousands of unnamed mappings stay. Writable: r+w, not kGraphics. Code: r+x.
 * Readable: r, graphics memory too. */
bool in_preset(const Region &region, ScanPreset preset);
std::vector<Region> preset_regions(const std::vector<Region> &regions, ScanPreset preset);

/* "libc.prx+0x2a000" for a module (from its lowest mapping), "0x<region start>+0x<offset>" otherwise
 * (both are valid go-to expressions); empty when the address is not mapped. */
std::string describe_address(const std::vector<Region> &regions, Address address);

/* ---- go-to box ---- */

struct AddressResult {
  bool ok = false;
  Address address = 0;
  std::string error; /* for the user, with the column where it applies */
};

/* Terms joined by + or -: 0x hex, decimal, a module name (its lowest mapping; "eboot.bin" and
 * "eboot" mean "executable", "libc" finds "libc.prx"; quote names with odd characters), and
 * [expr] = the 8-byte pointer stored at expr. Brackets nest. */
AddressResult parse_address(std::string_view text, MemoryAccess &memory);

} // namespace memdbg
