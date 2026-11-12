/* Modules, module-relative addresses, pointer paths and memory dumps (API.md: the sections of those names). */
#include "support.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>
#include <unistd.h>

using namespace memdbg;
using namespace memdbg_test;

namespace {

constexpr Address kExe = 0x400000, kExeData = 0x410000, kLib = 0x800000, kHeap = 0x20000000;

std::string q(const std::string &session) { return "{\"session\":\"" + session + "\""; }

Reply wait_job(Server &server, const std::string &kind, const std::string &session) {
  Reply status;
  for (int i = 0; i < 2000; i++) {
    status = call(server, "GET", "/api/v1/" + kind + "/status?session=" + session);
    if (status.text("state") != "running") break;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return status;
}

void put(std::vector<uint8_t> &to, size_t at, Address value) { std::memcpy(to.data() + at, &value, 8); }

/* executable+0x10120 -> heap+0x1000, +0x18 -> heap+0x2000, +0x80 -> heap+0x3000, +0x48 = the target;
 * libgame.prx+0x40 -> heap+0x3000 directly. A named heap and a thread's stack point there too. */
struct World {
  FakeMemory memory;
  api::FakeProcesses processes;
  api::FakeBackend backend;

  World() {
    std::vector<uint8_t> data(0x4000, 0), lib(0x4000, 0), heap(0x8000, 0), named(0x4000, 0), stack(0x4000, 0);
    put(data, 0x120, kHeap + 0x1000);
    put(heap, 0x1018, kHeap + 0x2000);
    put(heap, 0x2080, kHeap + 0x3000);
    put(lib, 0x40, kHeap + 0x3000);
    put(named, 0x8, kHeap + 0x3000);
    put(stack, 0x10, kHeap + 0x3000);
    const uint32_t health = 100;
    std::memcpy(heap.data() + 0x3048, &health, 4);
    memory.map(kExe, std::vector<uint8_t>(0x4000, 0x90), kRead | kExecute, "executable");
    memory.map(kExeData, data, kRead | kWrite, "executable");
    memory.map(kLib, lib, kRead | kWrite, "libgame.prx");
    memory.map(0x900000, named, kRead | kWrite, "SceLibcHeap");
    memory.map(0xa00000, stack, kRead | kWrite, "MainThread");
    memory.map(kHeap, heap, kRead | kWrite, "anon:heap");
    processes.add({42, "eboot.bin", "PPSA01234"}, &memory);
  }
};

void test_modules() {
  World world;
  Server server(world.processes, world.backend);
  const std::string session = attach(server);
  CHECK(call(server, "GET", "/api/v1/modules").status == 400);
  const Reply list = call(server, "GET", "/api/v1/modules?session=" + session);
  CHECK(list.status == 200);
  /* the executable's two regions are one module; the named heap and the stack are none */
  CHECK(json::serialize(list.json) ==
        "[{\"name\":\"executable\",\"kind\":\"executable\",\"base\":\"0x400000\",\"end\":\"0x414000\",\"size\":32768,"
        "\"protection\":\"rwx\",\"regions\":2},"
        "{\"name\":\"libgame.prx\",\"kind\":\"library\",\"base\":\"0x800000\",\"end\":\"0x804000\",\"size\":16384,"
        "\"protection\":\"rw-\",\"regions\":1}]");

  /* module-relative addresses: scan results, search results, table entries, the inspector */
  const std::string s = q(session);
  CHECK(call(server, "POST", "/api/v1/scan/first",
             s + ",\"type\":\"u64\",\"compare\":\"exact\",\"value\":\"0x20003000\"}").status == 200);
  CHECK(wait_job(server, "scan", session).text("count") == "4");
  const Reply hits = call(server, "GET", "/api/v1/scan/results?session=" + session);
  CHECK(hits.at("items").items()[0].find("module")->text() == "libgame.prx+0x40");
  CHECK(hits.at("items").items()[1].find("address")->text() == "0x900008" &&
        !hits.at("items").items()[1].find("module")); /* not a module: no field */
  CHECK(hits.at("items").items()[3].find("address")->text() == "0x20002080" &&
        !hits.at("items").items()[3].find("module"));
  Reply entry = call(server, "POST", "/api/v1/table", s + ",\"address\":\"0x410120\",\"type\":\"u64\"}");
  CHECK(entry.text("module") == "executable+0x10120"); /* from the module's base, not its data region */
  entry = call(server, "POST", "/api/v1/table", s + ",\"address\":\"0x20003048\",\"type\":\"u32\"}");
  CHECK(entry.status == 200 && !entry.has("module"));
  CHECK(call(server, "GET", "/api/v1/view/inspect?session=" + session + "&address=0x800040").text("module") ==
        "libgame.prx+0x40");
  CHECK(!call(server, "GET", "/api/v1/view/inspect?session=" + session + "&address=0x20003048").has("module"));

  /* a library loaded later is seen by /modules at once, and by the kept map after /modules or /regions */
  world.memory.map(0x880000, std::vector<uint8_t>(0x4000, 0), kRead | kWrite, "libnew.sprx");
  CHECK(!call(server, "GET", "/api/v1/view/inspect?session=" + session + "&address=0x880010").has("module"));
  CHECK(call(server, "GET", "/api/v1/modules?session=" + session).json.items().size() == 3);
  CHECK(call(server, "GET", "/api/v1/view/inspect?session=" + session + "&address=0x880010").text("module") ==
        "libnew.sprx+0x10");
  world.memory.unmap(0x880000);
  CHECK(call(server, "GET", "/api/v1/regions?session=" + session).json.items().size() == 6);
  CHECK(!call(server, "GET", "/api/v1/view/inspect?session=" + session + "&address=0x880010").has("module"));
}

void test_paths() {
  World world;
  Server server(world.processes, world.backend);
  const std::string session = attach(server);
  const std::string s = q(session);
  for (const char *rest : {"}", ",\"target\":\"x\"}", ",\"target\":\"0x20003048\",\"depth\":0}",
                           ",\"target\":\"0x20003048\",\"depth\":9}", ",\"target\":\"0x20003048\",\"maxOffset\":\"0x100001\"}",
                           ",\"target\":\"0x20003048\",\"regions\":1}"})
    CHECK(call(server, "POST", "/api/v1/search/paths", s + rest).status == 400);

  Reply started = call(server, "POST", "/api/v1/search/paths", s + ",\"target\":\"0x20003048\"}");
  CHECK(started.status == 200 && started.text("kind") == "paths");
  Reply status = wait_job(server, "search", session);
  CHECK(status.text("state") == "done" && status.text("count") == "2" && status.text("kind") == "paths");
  /* the shortest first; SceLibcHeap and the thread's stack start no path */
  CHECK(json::serialize(call(server, "GET", "/api/v1/search/results?session=" + session).json) ==
        "{\"count\":2,\"offset\":0,\"items\":["
        "{\"address\":\"0x800040\",\"module\":\"libgame.prx+0x40\","
        "\"pointer\":{\"module\":\"libgame.prx\",\"base\":\"0x40\",\"offsets\":[\"0x48\"]},\"resolved\":\"0x20003048\"},"
        "{\"address\":\"0x410120\",\"module\":\"executable+0x10120\","
        "\"pointer\":{\"module\":\"executable\",\"base\":\"0x10120\",\"offsets\":[\"0x18\",\"0x80\",\"0x48\"]},"
        "\"resolved\":\"0x20003048\"}]}");
  CHECK(call(server, "POST", "/api/v1/search/paths", s + ",\"target\":\"0x20003048\",\"depth\":2}").status == 200);
  CHECK(wait_job(server, "search", session).text("count") == "1");
  CHECK(call(server, "POST", "/api/v1/search/paths", s + ",\"target\":\"0x20003048\",\"maxOffset\":\"0x40\"}").status == 200);
  CHECK(wait_job(server, "search", session).text("count") == "0");

  /* a path whose chain broke since: resolved is null */
  CHECK(call(server, "POST", "/api/v1/search/paths", s + ",\"target\":\"0x20003048\",\"depth\":1}").status == 200);
  CHECK(wait_job(server, "search", session).text("count") == "1");
  world.memory.unmap(kLib);
  Reply page = call(server, "GET", "/api/v1/search/results?session=" + session);
  CHECK(page.at("items").items()[0].find("resolved")->is_null());

  /* the result's pointer object is a table entry: it follows the module after a restart */
  World restarted; /* the same game started again: everything moved */
  restarted.memory.unmap(kExe);
  restarted.memory.unmap(kExeData);
  restarted.memory.unmap(kHeap);
  std::vector<uint8_t> data(0x4000, 0), heap(0x8000, 0);
  put(data, 0x120, 0x30000100);
  put(heap, 0x118, 0x30000800);
  put(heap, 0x880, 0x30000900);
  const uint32_t health = 77;
  std::memcpy(heap.data() + 0x948, &health, 4);
  restarted.memory.map(0x600000, std::vector<uint8_t>(0x10000, 0x90), kRead | kExecute, "executable");
  restarted.memory.map(0x610000, data, kRead | kWrite, "executable");
  restarted.memory.map(0x30000000, heap, kRead | kWrite, "anon:heap");
  Server second(restarted.processes, restarted.backend);
  const std::string again = attach(second);
  const std::string pointer = "\"pointer\":{\"module\":\"executable\",\"base\":\"0x10120\",\"offsets\":[\"0x18\",\"0x80\",\"0x48\"]}";
  Reply entry = call(second, "POST", "/api/v1/table", q(again) + ",\"label\":\"HP\",\"type\":\"u32\"," + pointer + "}");
  CHECK(entry.status == 200 && entry.text("address") == "0x30000948" && entry.text("value") == "77");
  CHECK(json::serialize(entry.at("pointer")) ==
        "{\"module\":\"executable\",\"base\":\"0x10120\",\"offsets\":[\"0x18\",\"0x80\",\"0x48\"]}");
  /* an address inside a module: a pointer with a module and no offsets */
  entry = call(second, "POST", "/api/v1/table",
               q(again) + ",\"type\":\"u64\",\"pointer\":{\"module\":\"executable\",\"base\":\"0x10120\",\"offsets\":[]}}");
  CHECK(entry.status == 200 && entry.text("address") == "0x610120" && entry.text("module") == "executable+0x10120" &&
        entry.text("value") == "805306624");
  CHECK(call(second, "POST", "/api/v1/table", q(again) + ",\"type\":\"u64\",\"pointer\":{\"base\":\"0x10\",\"offsets\":[]}}").status == 400);
  CHECK(call(second, "POST", "/api/v1/table", q(again) + ",\"type\":\"u64\",\"pointer\":{\"module\":5,\"base\":\"0x10\",\"offsets\":[]}}").status == 400);
  entry = call(second, "POST", "/api/v1/table",
               q(again) + ",\"type\":\"u64\",\"pointer\":{\"module\":\"libgone.prx\",\"base\":\"0x10\",\"offsets\":[]}}");
  CHECK(entry.status == 200 && entry.at("address").is_null() && entry.at("value").is_null());
  /* export keeps the module, and the document imports as it is */
  const Reply exported = call(second, "GET", "/api/v1/table/export?session=" + again);
  CHECK(json::serialize(exported.at("entries").items()[0]) == "{\"label\":\"HP\"," + pointer + ",\"type\":\"u32\"}");
  std::string document = json::serialize(exported.json);
  document.insert(1, "\"session\":\"" + again + "\",");
  CHECK(call(second, "POST", "/api/v1/table/import", document).text("imported") == "3");
}

std::string read_file(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void test_dump() {
  World world;
  char dir_template[] = "/tmp/memdbg-dump-XXXXXX";
  const std::string dir = std::string(mkdtemp(dir_template)) + "/dumps"; /* the server makes the last folder */
  ServerOptions options;
  options.dump_dir = dir;
  options.dump_reserve_bytes = 0;
  options.max_dump_bytes = 1 << 20;
  {
    Server off(world.processes, world.backend);
    CHECK(call(off, "POST", "/api/v1/dump", q(attach(off)) + ",\"module\":\"executable\"}").status == 409);
  }
  Server server(world.processes, world.backend, options);
  const std::string session = attach(server);
  const std::string s = q(session);
  Reply status = call(server, "GET", "/api/v1/dump/status?session=" + session);
  CHECK(status.text("state") == "idle" && !status.has("file"));
  for (const char *rest : {"}", ",\"start\":\"0x400000\"}", ",\"start\":\"0x400000\",\"end\":\"0x400000\"}",
                           ",\"start\":\"0x400000\",\"end\":\"0x3fffff\"}", ",\"start\":\"0x400000\",\"end\":\"0x400010\",\"size\":16}",
                           ",\"module\":\"executable\",\"start\":\"0x400000\"}", ",\"module\":7}",
                           ",\"start\":\"0x400000\",\"size\":\"0x100001\"}", ",\"start\":\"0xfffffffffffffff0\",\"size\":32}"})
    CHECK(call(server, "POST", "/api/v1/dump", s + rest).status == 400);
  CHECK(call(server, "POST", "/api/v1/dump", s + ",\"module\":\"libnone.prx\"}").status == 404);

  /* a module: its whole span, the gap between its regions as zeros */
  Reply started = call(server, "POST", "/api/v1/dump", s + ",\"module\":\"eboot\"}");
  CHECK(started.status == 200 && started.text("state") == "running" &&
        started.text("file") == "PPSA01234-executable-0x400000-0x414000.bin" &&
        started.text("path") == dir + "/PPSA01234-executable-0x400000-0x414000.bin" && started.text("size") == "81920");
  status = wait_job(server, "dump", session);
  CHECK(status.text("state") == "done" && status.text("count") == "81920" && status.text("unreadable") == "49152" &&
        status.text("start") == "0x400000" && status.text("end") == "0x414000");
  std::string file = read_file(status.text("path"));
  CHECK(file.size() == 81920 && static_cast<uint8_t>(file[0]) == 0x90 && file[0x4000] == 0 &&
        std::memcmp(file.data() + 0x10120, "\x00\x10\x00\x20\x00\x00\x00\x00", 8) == 0);

  /* a range by size, with a label that is made safe for a file name */
  CHECK(call(server, "POST", "/api/v1/dump", s + ",\"start\":\"0x20003040\",\"size\":16,\"label\":\"../my hp\"}").text("file") ==
        "PPSA01234-_._my_hp-0x20003040-0x20003050.bin");
  status = wait_job(server, "dump", session);
  file = read_file(status.text("path"));
  CHECK(status.text("unreadable") == "0" && file.size() == 16 && file[8] == 100);

  /* one job per session; a cancelled dump leaves no file and no path */
  world.backend.knobs.steps = 400;
  world.backend.knobs.step_ms = 5;
  CHECK(call(server, "POST", "/api/v1/scan/first", s + ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":1}").status == 200);
  CHECK(call(server, "POST", "/api/v1/dump", s + ",\"module\":\"executable\"}").status == 409);
  CHECK(call(server, "POST", "/api/v1/scan/cancel", s + "}").status == 200);
  CHECK(wait_job(server, "scan", session).text("state") == "cancelled");
  world.backend.knobs.steps = 1;
  world.backend.knobs.step_ms = 0;
  CHECK(call(server, "POST", "/api/v1/dump/cancel", s + "}").text("state") == "done"); /* nothing runs: no change */

  /* not enough room: refused before anything is written */
  ServerOptions tight = options;
  tight.dump_reserve_bytes = ~0ull >> 1;
  Server full(world.processes, world.backend, tight);
  const Reply refused = call(full, "POST", "/api/v1/dump", q(attach(full)) + ",\"module\":\"libgame.prx\"}");
  CHECK(refused.status == 409 && refused.text("error").find("free space") != std::string::npos);
  CHECK(access((dir + "/PPSA01234-libgame.prx-0x800000-0x804000.bin").c_str(), F_OK) != 0);

  std::remove((dir + "/PPSA01234-executable-0x400000-0x414000.bin").c_str());
  std::remove((dir + "/PPSA01234-_._my_hp-0x20003040-0x20003050.bin").c_str());
  rmdir(dir.c_str());
  rmdir(dir_template);
}

void test_import_and_log() {
  World world;
  std::mutex mutex;
  std::vector<std::string> lines;
  ServerOptions options;
  options.log = [&](const std::string &line) {
    std::lock_guard<std::mutex> lock(mutex);
    lines.push_back(line);
  };
  const auto logged = [&] {
    std::lock_guard<std::mutex> lock(mutex);
    return lines;
  };
  Server server(world.processes, world.backend, options);
  const std::string session = attach(server);
  const std::string s = q(session);

  /* an import the table refuses half way leaves nothing behind (the fake refuses the label "refuse") */
  CHECK(call(server, "POST", "/api/v1/table", s + ",\"address\":\"0x410120\",\"type\":\"u64\"}").status == 200);
  const Reply refused = call(server, "POST", "/api/v1/table/import", s + ",\"entries\":["
      "{\"address\":\"0x1\",\"type\":\"i32\"},{\"address\":\"0x2\",\"type\":\"i32\"},"
      "{\"address\":\"0x3\",\"type\":\"i32\",\"label\":\"refuse\"},{\"address\":\"0x4\",\"type\":\"i32\"}]}");
  CHECK(refused.status == 400 && refused.text("error") == "entries[2]: fake refusal: nothing was imported");
  CHECK(call(server, "GET", "/api/v1/table?session=" + session).json.items().size() == 1);
  CHECK(call(server, "POST", "/api/v1/table/import", s + ",\"entries\":["
      "{\"address\":\"0x1\",\"type\":\"i32\"},{\"address\":\"0x2\",\"type\":\"i32\"}]}").text("imported") == "2");
  CHECK(call(server, "GET", "/api/v1/table?session=" + session).json.items().size() == 3);

  /* one line when a job starts and one when it ends */
  CHECK(logged().empty());
  CHECK(call(server, "POST", "/api/v1/scan/first", s + ",\"type\":\"u64\",\"compare\":\"exact\",\"value\":\"0x20003000\","
             "\"regions\":{\"writable\":true,\"executable\":false,\"system\":false,\"start\":\"0x800000\",\"end\":\"0x30000000\"}}").status == 200);
  Reply status = wait_job(server, "scan", session);
  CHECK(status.text("count") == "4" && !status.has("covered"));
  CHECK(call(server, "POST", "/api/v1/scan/next", s + ",\"compare\":\"unchanged\"}").status == 200);
  wait_job(server, "scan", session);
  /* undo answers the scan's status: the type too, and no time of the scan it undid */
  const Reply undone = call(server, "POST", "/api/v1/scan/undo", s + "}");
  CHECK(undone.text("type") == "u64" && undone.text("count") == "4" && undone.text("elapsedMs") == "0");
  CHECK(call(server, "POST", "/api/v1/search/pointers", s + ",\"target\":\"0x20003048\"}").status == 200);
  wait_job(server, "search", session);
  world.backend.knobs.fail = true;
  CHECK(call(server, "POST", "/api/v1/search/text", s + ",\"text\":\"x\",\"regions\":{}}").status == 200);
  CHECK(wait_job(server, "search", session).text("state") == "failed");
  world.backend.knobs.fail = false;
  for (int i = 0; i < 500 && logged().size() < 8; i++) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  const std::vector<std::string> log = logged();
  CHECK(log.size() == 8);
  if (log.size() == 8) {
    CHECK(log[0] == "start scan first " + session + " pid 42: u64 exact, writable=yes executable=no system=no 0x800000-0x30000000");
    CHECK(log[1].rfind("done scan first " + session + " pid 42: 4 in ", 0) == 0 && log[1].substr(log[1].size() - 3) == " ms");
    CHECK(log[2] == "start scan next " + session + " pid 42: u64 unchanged");
    CHECK(log[3].rfind("done scan next " + session + " pid 42: 4 in ", 0) == 0);
    /* a search without regions says where it looked: game data */
    CHECK(log[4] == "start search pointers " + session + " pid 42: writable=yes executable=no graphics=no system=no");
    CHECK(log[5].rfind("done search pointers " + session + " pid 42: ", 0) == 0);
    CHECK(log[6] == "start search text " + session + " pid 42: all");
    CHECK(log[7].rfind("failed search text " + session + " pid 42: ", 0) == 0 && log[7].find("fake failure") != std::string::npos);
  }
}

} // namespace

TEST_MAIN({
  test_modules();
  test_paths();
  test_dump();
  test_import_and_log();
})
