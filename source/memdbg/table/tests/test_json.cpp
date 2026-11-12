#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "table/table.hpp"

using namespace memdbg;

namespace {

std::string document(const std::string &entries, const char *version = "1") {
  return std::string("{\"format\":\"memdbg-table\",\"version\":") + version + ",\"entries\":[" + entries + "]}";
}

void test_round_trip() {
  AddressTable table;
  TableEntry health;
  health.label = "Health \"HP\"\n\\ żółć 🎮";
  health.type = ValueType::F32;
  health.address = 0x7f0012a000;
  health.active = true;
  health.frozen_value = "100.5";
  health.mode = FreezeMode::NeverDecrease;
  table.add(health);
  TableEntry name;
  name.label = "Name";
  name.type = ValueType::Utf16;
  name.length = 32;
  name.pointer = PointerPath{"eboot.bin", 0x1a2b3c, {0x10, -8, 0}};
  name.frozen_value = "Zoë";
  table.add(name);
  TableEntry raw;
  raw.type = ValueType::Bytes;
  raw.length = 3;
  raw.pointer = PointerPath{"", 0xffffffffffffff00ull, {}};
  table.add(raw);

  const std::string text = table.export_json("PPSA15508", "01.004.000");
  AddressTable copy;
  copy.add(TableEntry{}); /* replaced by the import */
  const ImportReport report = copy.import_json(text);
  CHECK(report.ok && report.imported == 3 && report.skipped.empty());
  CHECK(report.title_id == "PPSA15508" && report.game_version == "01.004.000");
  const std::vector<TableEntry> entries = copy.entries();
  CHECK(entries.size() == 3);
  if (entries.size() != 3) return;
  CHECK(entries[0].label == health.label && entries[0].type == ValueType::F32 &&
        entries[0].address == 0x7f0012a000 && entries[0].frozen_value == "100.5" &&
        entries[0].mode == FreezeMode::NeverDecrease);
  CHECK(!entries[0].active && entries[0].id > 1); /* imported frozen entries wait for the user */
  CHECK(entries[1].pointer && entries[1].pointer->module == "eboot.bin" &&
        entries[1].pointer->base == 0x1a2b3c &&
        entries[1].pointer->offsets == std::vector<int64_t>({0x10, -8, 0}) &&
        entries[1].length == 32 && entries[1].frozen_value == "Zoë");
  CHECK(entries[2].pointer && entries[2].pointer->base == 0xffffffffffffff00ull &&
        entries[2].pointer->offsets.empty() && !entries[2].frozen_value);
  CHECK(copy.export_json("PPSA15508", "01.004.000") == text);

  /* An imported table writes nothing until the user freezes. */
  FakeMemory memory;
  memory.map(0x7f0012a000, std::vector<uint8_t>(8));
  copy.set_memory(&memory);
  CHECK(copy.tick().writes == 0);

  CHECK(copy.import_json(text, false).imported == 3 && copy.entries().size() == 6);
  CHECK(AddressTable().export_json("\xff", "") == document("\n", "1,\"titleId\":\"\",\"gameVersion\":\"\"") + "\n");
}

void test_tolerant() {
  AddressTable table;
  const ImportReport report = table.import_json(
      " {\"future\":{\"a\":[1,2.5e3,true,null]},\"version\":1,\"format\":\"memdbg-table\",\"entries\":[\n"
      "{\"type\":\"i32\",\"address\":\"0x10\",\"color\":\"red\",\"label\":\"a\\u017c\\ud83c\\udfae\\t\"},\n"
      "{\"type\":\"i128\",\"address\":\"0x10\"},\n"
      "{\"type\":\"i32\"},\n"
      "{\"type\":\"i32\",\"address\":16},\n"
      "{\"type\":\"utf8\",\"address\":\"0x10\"},\n"
      "{\"type\":\"utf8\",\"address\":\"0x10\",\"length\":2.5},\n"
      "{\"type\":\"utf16\",\"address\":\"0x10\",\"length\":3},\n"
      "{\"type\":\"u8\",\"address\":\"0x10\",\"frozenValue\":\"300\"},\n"
      "{\"type\":\"u8\",\"address\":\"0x10\",\"freezeMode\":\"sometimes\"},\n"
      "{\"type\":\"u8\",\"pointer\":{\"base\":\"0x10\"}},\n"
      "{\"type\":\"u8\",\"pointer\":{\"base\":\"0x10\",\"offsets\":[\"0x8\",8]}},\n"
      "{\"type\":\"u8\",\"pointer\":\"0x10\"},\n"
      "{\"type\":\"u8\",\"address\":\"0x10\",\"label\":5},\n"
      "\"text\", 7, null, [],\n"
      "{\"type\":\"bytes\",\"length\":2,\"address\":\"32\",\"frozenValue\":\"AB CD\",\"frozen\":true}\n"
      "]} \n");
  CHECK(report.ok && report.imported == 2 && report.skipped.size() == 16);
  CHECK(report.title_id.empty() && report.skipped[0] == "entry 1: unknown type");
  CHECK(report.skipped[1] == "entry 2: bad address" && report.skipped[6] == "entry 7: frozen value does not fit the type");
  const std::vector<TableEntry> entries = table.entries();
  CHECK(entries.size() == 2 && entries[0].label == "aż🎮\t" && entries[1].address == 32 && !entries[1].active);
}

void test_rejected() {
  AddressTable table;
  const uint32_t kept = table.add(TableEntry{});
  const std::string good = "{\"type\":\"u8\",\"address\":\"0x10\"}";
  const std::string bad[] = {
      "", " ", "[]", "null", "{", "{}", "{\"format\":\"memdbg-table\"}",
      "{\"format\":\"other\",\"version\":1,\"entries\":[]}",
      "{\"format\":\"memdbg-table\",\"version\":\"1\",\"entries\":[]}",
      "{\"format\":\"memdbg-table\",\"version\":1}",
      "{\"format\":\"memdbg-table\",\"version\":1,\"entries\":{}}",
      document(good, "2"), document(good, "0"), document(good, "1.5"),
      document(good) + "x", document(good + ","), document(good + " " + good),
      document("{\"type\":\"u8\",\"address\":\"0x10\",}"), document("{type:\"u8\"}"),
      document("{\"type\":\"u8\",\"label\":\"a\nb\"}"), document("{\"label\":\"\\x\"}"),
      document("{\"label\":\"\\ud83c\"}"), document("{\"label\":\"\\udfae\"}"),
      document("{\"label\":\"\\u12g4\"}"), document("{\"label\":\"\xff\"}"),
      document("{\"label\":\"open}"), document("{\"n\":01}"), document("{\"n\":1.}"),
      document("{\"n\":-}"), document("{\"n\":1e}"), document("{\"n\":tru}"), document("{\"n\":'a'}"),
      std::string(40, '[') + std::string(40, ']'),
      document(std::string(40, '[') + std::string(40, ']')),
      std::string(kTableMaxDocument + 1, ' '),
  };
  for (const std::string &text : bad) {
    const ImportReport report = table.import_json(text);
    CHECK(!report.ok && !report.error.empty() && report.imported == 0);
    if (report.ok) std::fprintf(stderr, "  accepted: %.60s\n", text.c_str());
  }
  CHECK(table.import_json(document(good, "2")).error == "table format is newer than this build");
  CHECK(table.entries().size() == 1 && table.entries()[0].id == kept); /* a rejected document changes nothing */
  /* Every prefix of a good document is handled without a crash (the sanitizers watch). */
  const std::string whole = document(good + ",{\"type\":\"utf8\",\"length\":4,\"label\":\"\\u00e9\\\\\",\"pointer\":{\"module\":\"m\",\"base\":\"0x1\",\"offsets\":[\"-0x8\"]}}");
  for (size_t cut = 0; cut < whole.size(); cut++) CHECK(!table.import_json(whole.substr(0, cut)).ok);
  CHECK(table.import_json(whole).imported == 2);

  std::string many;
  for (size_t i = 0; i < kTableMaxEntries + 5; i++) many += (i ? "," : "") + good;
  const ImportReport capped = table.import_json(document(many));
  CHECK(capped.ok && capped.imported == kTableMaxEntries && capped.skipped.size() == 5);
  CHECK(table.import_json(document(good), false).imported == 0 && table.entries().size() == kTableMaxEntries);
}

} // namespace

TEST_MAIN({
  test_round_trip();
  test_tolerant();
  test_rejected();
})
