/* The real server, glue and parts over FakeMemory, through HTTP on 127.0.0.1. */
#include "glue/glue.hpp"
#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "server/fakes.hpp"
#include "server/json.hpp"
#include "server/server.hpp"

/* Both engines in one program: their types must not share names (search/ had RegionFilter and PointerPath too). */
#include "core/core.hpp"
#include "search/search.hpp"
#include "table/table.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <dirent.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

using namespace memdbg;
using json::Value;

namespace {

struct Reply {
  int status = 0;
  Value json;
  std::string text(const char *key) const {
    const Value *value = json.find(key);
    return value ? value->text() : "";
  }
};

struct Client {
  uint16_t port = 0;
  std::string session;

  Reply call(const std::string &method, std::string target, std::string body = "") const {
    Reply reply;
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    timeval timeout{10, 0}; /* a hung server fails the test instead of hanging it */
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    if (connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
      close(fd);
      return reply;
    }
    const std::string wire = method + " " + target + " HTTP/1.1\r\nContent-Length: " + std::to_string(body.size()) +
                             "\r\n\r\n" + body;
    send(fd, wire.data(), wire.size(), 0);
    std::string raw;
    char buffer[4096];
    for (ssize_t n; (n = recv(fd, buffer, sizeof(buffer), 0)) > 0;) raw.append(buffer, static_cast<size_t>(n));
    close(fd);
    if (raw.size() < 12) return reply;
    reply.status = std::atoi(raw.c_str() + 9);
    const size_t head = raw.find("\r\n\r\n");
    std::string error;
    if (head != std::string::npos && head + 4 < raw.size() && !json::parse(raw.substr(head + 4), reply.json, error))
      reply.status = -1;
    return reply;
  }
  /* {S} in the target or body is the session. */
  Reply get(std::string target) const { return call("GET", fill(std::move(target))); }
  Reply post(std::string target, std::string body) const { return call("POST", std::move(target), fill(std::move(body))); }
  std::string fill(std::string text) const {
    for (size_t at; (at = text.find("{S}")) != std::string::npos;) text.replace(at, 3, session);
    return text;
  }
  /* Polls a job until it leaves "running". */
  Reply wait(const char *kind) const {
    for (int i = 0; i < 1000; i++) {
      Reply status = get(std::string("/api/v1/") + kind + "/status?session={S}");
      if (status.text("state") != "running") return status;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return {};
  }
  std::vector<std::string> addresses(const char *kind) const {
    std::vector<std::string> out;
    const Reply page = get(std::string("/api/v1/") + kind + "/results?session={S}&limit=1000");
    if (const Value *items = page.json.find("items"))
      for (const Value &item : items->items()) out.push_back(item.find("address")->text());
    return out;
  }
};

size_t spill_files(const std::string &dir) {
  size_t count = 0;
  if (DIR *handle = opendir(dir.c_str())) {
    while (const dirent *entry = readdir(handle)) count += entry->d_name[0] != '.';
    closedir(handle);
  }
  return count;
}

/* FakeMemory that counts the reads touching graphics memory. */
struct GraphicsCounter final : MemoryAccess {
  explicit GraphicsCounter(FakeMemory &memory) : memory(memory) {}
  bool read(Address address, void *out, size_t size) override {
    for (const Region &region : memory.regions())
      if ((region.protection & kGraphics) && address < region.end && address + size > region.start) graphics_reads++;
    return memory.read(address, out, size);
  }
  bool write(Address address, const void *data, size_t size) override { return memory.write(address, data, size); }
  std::vector<Region> regions() override { return memory.regions(); }
  FakeMemory &memory;
  std::atomic<size_t> graphics_reads{0};
};

bool has(const std::vector<std::string> &list, const char *item) {
  return std::find(list.begin(), list.end(), item) != list.end();
}

void run() {
  FakeMemory memory;
  /* data: i32 slots of 4 bytes at 0x10000; text and a pointer further in */
  memory.map(0x10000, std::vector<uint8_t>(0x1000, 0), kRead | kWrite, "anon:heap");
  memory.map(0x20000, {0x48, 0x8b, 0x05, 0x05, 0x90, 0x48, 0x8b, 0x77, 0x05, 0, 0, 0, 0, 0, 0, 0},
             kRead | kExecute, "executable");
  memory.map(0x4000000, std::vector<uint8_t>(64u << 20, 0), kRead | kWrite, "anon:big"); /* for the cancel test */
  const auto put32 = [&](Address at, uint32_t value) { memory.write(at, &value, 4); };
  const auto get32 = [&](Address at) {
    uint32_t value = 0;
    memory.read(at, &value, 4);
    return value;
  };
  put32(0x10000, 100);
  put32(0x10010, 100);
  put32(0x10020, 100);
  put32(0x10030, 7);
  memory.write(0x10100, "Hello World", 11);
  const uint64_t pointer = 0x10020;
  memory.write(0x10200, &pointer, 8);
  const float gold = 1.47f;
  memory.write(0x10300, &gold, 4);

  api::FakeProcesses processes;
  GraphicsCounter counted(memory);
  processes.add({42, "eboot.bin", "PPSA01234"}, &counted);
  char spill_dir[] = "/tmp/memdbg-glue-XXXXXX";
  CHECK(mkdtemp(spill_dir) != nullptr);
  GlueOptions glue;
  glue.spill_dir = spill_dir;
  glue.tick_ms = 20;
  const std::unique_ptr<api::Backend> backend = make_backend(glue);
  ServerOptions options;
  options.http.port = 0;
  options.http.loopback_only = true;
  Server server(processes, *backend, options);
  CHECK(server.start());
  Client client{server.port(), ""};
  client.session = client.post("/api/v1/attach", "{\"pid\":42}").text("session");
  CHECK(!client.session.empty());
  const std::string small = "\"regions\":{\"start\":\"0x10000\",\"end\":\"0x11000\"}";

  /* first scan, then narrowing by increased / exact / changed, and undo */
  CHECK(client.post("/api/v1/scan/first", "{\"session\":\"{S}\",\"type\":\"i32\",\"compare\":\"exact\",\"value\":100," + small + "}").status == 200);
  Reply status = client.wait("scan");
  CHECK(status.text("state") == "done" && status.text("count") == "3");
  CHECK(spill_files(spill_dir) >= 1);
  put32(0x10010, 150);
  put32(0x10020, 90);
  client.post("/api/v1/scan/next", "{\"session\":\"{S}\",\"compare\":\"increased\"}");
  CHECK(client.wait("scan").text("count") == "1" && has(client.addresses("scan"), "0x10010"));
  CHECK(client.post("/api/v1/scan/undo", "{\"session\":\"{S}\"}").text("count") == "3");
  client.post("/api/v1/scan/next", "{\"session\":\"{S}\",\"compare\":\"changed\"}");
  CHECK(client.wait("scan").text("count") == "2");
  client.post("/api/v1/scan/next", "{\"session\":\"{S}\",\"compare\":\"exact\",\"value\":90}");
  CHECK(client.wait("scan").text("count") == "1");
  Reply page = client.get("/api/v1/scan/results?session={S}");
  CHECK(page.json.find("items")->items().size() == 1);
  const Value &hit = page.json.find("items")->items()[0];
  CHECK(hit.find("address")->text() == "0x10020" && hit.find("value")->text() == "90" && hit.find("previous")->text() == "90");

  /* unknown initial value over the small block, then unchanged / changed */
  client.post("/api/v1/scan/first", "{\"session\":\"{S}\",\"type\":\"u8\",\"compare\":\"unknown\"," + small + "}");
  CHECK(client.wait("scan").text("count") == "4096");
  put32(0x10030, 8);
  client.post("/api/v1/scan/next", "{\"session\":\"{S}\",\"compare\":\"changed\"}");
  status = client.wait("scan");
  CHECK(status.text("count") == "1" && has(client.addresses("scan"), "0x10030"));
  CHECK(client.post("/api/v1/scan/reset", "{\"session\":\"{S}\"}").text("state") == "idle");
  CHECK(spill_files(spill_dir) == 0);

  /* floats match rounded to the digits typed: 1.5 finds 1.47, 1.50 does not */
  client.post("/api/v1/scan/first", "{\"session\":\"{S}\",\"type\":\"f32\",\"compare\":\"exact\",\"value\":\"1.5\"," + small + "}");
  CHECK(client.wait("scan").text("count") == "1");
  client.post("/api/v1/scan/first", "{\"session\":\"{S}\",\"type\":\"f32\",\"compare\":\"exact\",\"value\":\"1.50\"," + small + "}");
  CHECK(client.wait("scan").text("count") == "0");

  /* text scan through the scan endpoints (core/ has numbers only), then narrowing */
  client.post("/api/v1/scan/first", "{\"session\":\"{S}\",\"type\":\"utf8\",\"compare\":\"exact\",\"value\":\"Hello\"}");
  CHECK(client.wait("scan").text("count") == "1" && has(client.addresses("scan"), "0x10100"));
  memory.write(0x10100, "J", 1);
  client.post("/api/v1/scan/next", "{\"session\":\"{S}\",\"compare\":\"unchanged\"}");
  CHECK(client.wait("scan").text("count") == "0");
  CHECK(client.post("/api/v1/scan/undo", "{\"session\":\"{S}\"}").text("count") == "1");
  memory.write(0x10100, "H", 1);

  /* write, table entry, freeze: a changed value is written back by the freeze thread */
  CHECK(client.post("/api/v1/write", "{\"session\":\"{S}\",\"address\":\"0x10040\",\"type\":\"i32\",\"value\":500}").text("written") == "4");
  CHECK(get32(0x10040) == 500);
  const Reply entry = client.post("/api/v1/table", "{\"session\":\"{S}\",\"label\":\"Gold\",\"address\":\"0x10040\",\"type\":\"i32\"}");
  CHECK(entry.status == 200 && entry.text("value") == "500");
  const std::string id = entry.text("id");
  CHECK(client.call("PATCH", "/api/v1/table/" + id + "?session=" + client.session, "{\"frozen\":true}").text("frozenValue") == "500");
  put32(0x10040, 1);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  CHECK(get32(0x10040) == 500);
  CHECK(client.call("PATCH", "/api/v1/table/" + id + "?session=" + client.session, "{\"value\":900}").text("frozenValue") == "900");
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  CHECK(get32(0x10040) == 900);
  CHECK(client.call("PATCH", "/api/v1/table/" + id + "?session=" + client.session, "{\"frozen\":false}").json.find("frozen")->boolean() == false);
  put32(0x10040, 2);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  CHECK(get32(0x10040) == 2);
  /* never decrease: a rise is kept, a drop is undone */
  const std::string patch_path = "/api/v1/table/" + id + "?session=" + client.session;
  CHECK(client.call("PATCH", patch_path, "{\"freezeMode\":\"sideways\"}").status == 400);
  CHECK(client.call("PATCH", patch_path, "{\"freezeMode\":\"never_decrease\",\"frozen\":true}").text("freezeMode") == "never_decrease");
  put32(0x10040, 50);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  CHECK(get32(0x10040) == 50);
  put32(0x10040, 10);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  CHECK(get32(0x10040) >= 10 && get32(0x10040) != 10);
  CHECK(client.call("PATCH", patch_path, "{\"frozen\":false,\"freezeMode\":\"exact\"}").text("freezeMode") == "exact");
  put32(0x10040, 2);
  /* a pointer entry resolves through the table: [0x10200] + 0x10 = 0x10030 */
  const Reply path = client.post("/api/v1/table", "{\"session\":\"{S}\",\"label\":\"HP\",\"pointer\":{\"base\":\"0x10200\",\"offsets\":[16]},\"type\":\"i32\"}");
  CHECK(path.text("address") == "0x10030" && path.text("value") == "8");
  CHECK(client.get("/api/v1/table?session={S}").json.items().size() == 2);
  CHECK(client.call("DELETE", "/api/v1/table/" + id + "?session=" + client.session).status == 200);

  /* searches */
  client.post("/api/v1/search/pattern", "{\"session\":\"{S}\",\"pattern\":\"48 8B ?? 05\",\"regions\":{}}");
  CHECK(client.wait("search").text("count") == "2" && has(client.addresses("search"), "0x20000") &&
        has(client.addresses("search"), "0x20005"));
  client.post("/api/v1/search/text", "{\"session\":\"{S}\",\"text\":\"hello world\",\"caseSensitive\":false}");
  CHECK(client.wait("search").text("count") == "1" && has(client.addresses("search"), "0x10100"));
  client.post("/api/v1/search/pointers", "{\"session\":\"{S}\",\"target\":\"0x10030\",\"maxOffset\":\"0x20\"}");
  CHECK(client.wait("search").text("count") == "1");
  page = client.get("/api/v1/search/results?session={S}");
  const Value &slot = page.json.find("items")->items()[0];
  CHECK(slot.find("address")->text() == "0x10200" && slot.find("value")->text() == "0x10020" && slot.find("offset")->text() == "0x10");

  /* viewer: a window across the end of the block, then what changed */
  const Reply window = client.post("/api/v1/read", "{\"session\":\"{S}\",\"address\":\"0x10ffc\",\"size\":8}");
  CHECK(window.text("hex") == "0000000000000000" && window.json.find("readable")->items().size() == 1 &&
        window.json.find("readable")->items()[0].items()[1].text() == "4");
  CHECK(client.get("/api/v1/view/changes?session={S}&address=0x10040&size=8").json.find("first")->boolean());
  put32(0x10044, 0xffffffff);
  const Reply changes = client.get("/api/v1/view/changes?session={S}&address=0x10040&size=8");
  CHECK(!changes.json.find("first")->boolean() && changes.json.find("changed")->items().size() == 1 &&
        changes.json.find("changed")->items()[0].items()[0].text() == "4");
  CHECK(client.get("/api/v1/view/inspect?session={S}&address=0x10040").json.find("values")->find("i32")->text() == "2");

  /* cancel of a long scan: 64 MB of zeros, every byte a hit of "unknown" */
  client.post("/api/v1/scan/first", "{\"session\":\"{S}\",\"type\":\"u8\",\"compare\":\"unknown\"}");
  CHECK(client.post("/api/v1/scan/cancel", "{\"session\":\"{S}\"}").status == 200);
  status = client.wait("scan");
  CHECK(status.text("state") == "cancelled" && status.text("count") == "0");

  /* graphics memory and the console's own mappings: left out of scans and searches when asked, never read then */
  memory.map(0x8000000, std::vector<uint8_t>(0x10000, 0), kRead | kWrite | kGraphics);
  memory.map(0x9000000, std::vector<uint8_t>(0x10000, 0), kRead | kWrite, "SceGnmCwsr");
  put32(0x8000010, 100);
  put32(0x9000010, 100);
  memory.write(0x8000100, "Hello World", 11);
  const Reply listed = client.get("/api/v1/regions?session={S}");
  size_t graphics_listed = 0;
  for (const Value &region : listed.json.items()) graphics_listed += region.find("graphics")->boolean();
  CHECK(graphics_listed == 1);
  const std::string game = "\"regions\":{\"writable\":true,\"executable\":false,\"graphics\":false,\"system\":false}";
  client.post("/api/v1/scan/first", "{\"session\":\"{S}\",\"type\":\"i32\",\"compare\":\"exact\",\"value\":100," + game + "}");
  CHECK(client.wait("scan").text("count") == "1" && has(client.addresses("scan"), "0x10000"));
  client.post("/api/v1/scan/next", "{\"session\":\"{S}\",\"compare\":\"unchanged\"}");
  CHECK(client.wait("scan").text("count") == "1");
  client.post("/api/v1/scan/first", "{\"session\":\"{S}\",\"type\":\"utf8\",\"compare\":\"exact\",\"value\":\"Hello\"," + game + "}");
  CHECK(client.wait("scan").text("count") == "1");
  client.post("/api/v1/search/text", "{\"session\":\"{S}\",\"text\":\"Hello World\"," + game + "}");
  CHECK(client.wait("search").text("count") == "1");
  client.post("/api/v1/search/pointers", "{\"session\":\"{S}\",\"target\":\"0x10030\"," + game + "}");
  CHECK(client.wait("search").text("state") == "done");
  CHECK(counted.graphics_reads == 0);
  client.post("/api/v1/scan/first", "{\"session\":\"{S}\",\"type\":\"i32\",\"compare\":\"exact\",\"value\":100}");
  CHECK(client.wait("scan").text("count") == "3" && has(client.addresses("scan"), "0x8000010") &&
        has(client.addresses("scan"), "0x9000010"));
  /* a search that names no regions looks at game data, as with the page's preset; {} is everything */
  client.post("/api/v1/search/text", "{\"session\":\"{S}\",\"text\":\"Hello World\"}");
  CHECK(client.wait("search").text("count") == "1");
  client.post("/api/v1/search/text", "{\"session\":\"{S}\",\"text\":\"Hello World\",\"regions\":{}}");
  CHECK(client.wait("search").text("count") == "2");
  CHECK(counted.graphics_reads > 0); /* the counter sees them when they are scanned */
  client.post("/api/v1/scan/reset", "{\"session\":\"{S}\"}");

  /* detach removes the work files; the freeze thread and the server stop cleanly */
  client.post("/api/v1/scan/first", "{\"session\":\"{S}\",\"type\":\"i32\",\"compare\":\"exact\",\"value\":100," + small + "}");
  client.wait("scan");
  CHECK(spill_files(spill_dir) >= 1);
  CHECK(client.post("/api/v1/detach", "{\"session\":\"{S}\"}").status == 200);
  CHECK(spill_files(spill_dir) == 0);
  server.stop();
  rmdir(spill_dir);
}

} // namespace

TEST_MAIN(run())
