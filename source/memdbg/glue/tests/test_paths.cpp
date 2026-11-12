/* Pointer paths through the real backend: found by the search, kept in the table by module, held
 * frozen, and right again in a second "run" of the game where everything moved. */
#include "glue/glue.hpp"
#include "server/tests/support.hpp"

#include <chrono>
#include <cstring>
#include <thread>

using namespace memdbg;
using namespace memdbg_test;

namespace {

void put(std::vector<uint8_t> &to, size_t at, uint64_t value) { std::memcpy(to.data() + at, &value, 8); }

/* executable+0x4120 -> heap+0x1000, +0x18 -> heap+0x2000, +0x48 = the value */
void start_game(FakeMemory &memory, Address exe, Address heap, uint32_t value) {
  std::vector<uint8_t> data(0x4000, 0), bytes(0x4000, 0);
  put(data, 0x120, heap + 0x1000);
  put(bytes, 0x1018, heap + 0x2000);
  std::memcpy(bytes.data() + 0x2048, &value, 4);
  memory.map(exe, std::vector<uint8_t>(0x4000, 0x90), kRead | kExecute, "executable");
  memory.map(exe + 0x4000, data, kRead | kWrite, "executable");
  memory.map(heap, bytes, kRead | kWrite, "anon:heap");
}

Reply wait_search(Server &server, const std::string &session) {
  Reply status;
  for (int i = 0; i < 2000; i++) {
    status = call(server, "GET", "/api/v1/search/status?session=" + session);
    if (status.text("state") != "running") break;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return status;
}

void run() {
  GlueOptions options;
  options.tick_ms = 10;
  const std::unique_ptr<api::Backend> backend = make_backend(options);
  std::string pointer;
  {
    FakeMemory memory;
    start_game(memory, 0x400000, 0x20000000, 100);
    api::FakeProcesses processes;
    processes.add({42, "eboot.bin", "PPSA01234"}, &memory);
    Server server(processes, *backend);
    const std::string session = attach(server), s = "{\"session\":\"" + session + "\"";
    CHECK(call(server, "POST", "/api/v1/search/paths", s + ",\"target\":\"0x20002048\",\"depth\":4,"
               "\"regions\":{\"writable\":true,\"executable\":false}}").status == 200);
    Reply status = wait_search(server, session);
    CHECK(status.text("state") == "done" && status.text("count") == "1" && status.text("kind") == "paths");
    const Reply page = call(server, "GET", "/api/v1/search/results?session=" + session);
    const json::Value &item = page.at("items").items()[0];
    CHECK(item.find("address")->text() == "0x404120" && item.find("module")->text() == "executable+0x4120" &&
          item.find("resolved")->text() == "0x20002048");
    pointer = json::serialize(*item.find("pointer"));
    CHECK(pointer == "{\"module\":\"executable\",\"base\":\"0x4120\",\"offsets\":[\"0x18\",\"0x48\"]}");
    /* a pointer search after it replaces the paths */
    CHECK(call(server, "POST", "/api/v1/search/pointers", s + ",\"target\":\"0x20002048\",\"maxOffset\":\"0x48\"}").status == 200);
    CHECK(wait_search(server, session).text("count") == "1");
    CHECK(!call(server, "GET", "/api/v1/search/results?session=" + session).at("items").items()[0].find("pointer"));

    /* no module names in the map: said, not an empty result */
    FakeMemory bare;
    bare.map(0x10000, std::vector<uint8_t>(0x4000, 0), kRead | kWrite, "");
    processes.add({43, "eboot.bin", "PPSA09999"}, &bare);
    const std::string other = call(server, "POST", "/api/v1/attach", "{\"pid\":43}").text("session");
    CHECK(call(server, "POST", "/api/v1/search/paths", "{\"session\":\"" + other + "\",\"target\":\"0x10010\"}").status == 200);
    status = wait_search(server, other);
    CHECK(status.text("state") == "failed" && status.text("error").find("executable or library") != std::string::npos);
  }
  /* the game started again, elsewhere, with another value: the same pointer object finds it and holds it */
  FakeMemory memory;
  start_game(memory, 0x900000, 0x31000000, 55);
  api::FakeProcesses processes;
  processes.add({77, "eboot.bin", "PPSA01234"}, &memory);
  Server server(processes, *backend);
  const std::string session = call(server, "POST", "/api/v1/attach", "{\"pid\":77}").text("session");
  const std::string s = "{\"session\":\"" + session + "\"";
  Reply entry = call(server, "POST", "/api/v1/table", s + ",\"label\":\"HP\",\"type\":\"u32\",\"pointer\":" + pointer + "}");
  CHECK(entry.status == 200 && entry.text("address") == "0x31002048" && entry.text("value") == "55" && !entry.has("module"));
  CHECK(json::serialize(entry.at("pointer")) == pointer);
  CHECK(call(server, "PATCH", "/api/v1/table/1?session=" + session, "{\"frozen\":true,\"frozenValue\":999}").status == 200);
  uint32_t now = 0;
  for (int i = 0; i < 500 && now != 999; i++) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    memory.read(0x31002048, &now, 4);
  }
  CHECK(now == 999);
  /* an address inside the module, and the export that carries both */
  entry = call(server, "POST", "/api/v1/table", s + ",\"type\":\"u64\",\"pointer\":{\"module\":\"executable\",\"base\":\"0x4120\",\"offsets\":[]}}");
  CHECK(entry.text("address") == "0x904120" && entry.text("module") == "executable+0x4120");
  const Reply exported = call(server, "GET", "/api/v1/table/export?session=" + session);
  CHECK(json::serialize(exported.at("entries")) ==
        "[{\"label\":\"HP\",\"pointer\":" + pointer + ",\"type\":\"u32\"},"
        "{\"label\":\"\",\"pointer\":{\"module\":\"executable\",\"base\":\"0x4120\",\"offsets\":[]},\"type\":\"u64\"}]");
}

} // namespace

TEST_MAIN({ run(); })
