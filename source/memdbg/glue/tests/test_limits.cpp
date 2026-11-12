/* The real backend at its limits: a scan whose hits do not fit says how much memory it covered, and an
 * import that does not fit the table adds nothing. */
#include "glue/glue.hpp"
#include "server/tests/support.hpp"

#include <chrono>
#include <thread>

using namespace memdbg;
using namespace memdbg_test;

namespace {

Reply wait_scan(Server &server, const std::string &session) {
  Reply status;
  for (int i = 0; i < 5000; i++) {
    status = call(server, "GET", "/api/v1/scan/status?session=" + session);
    if (status.text("state") != "running") break;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return status;
}

void run() {
  FakeMemory memory;
  for (int i = 0; i < 8; i++) memory.map(0x100000 + i * 0x100000, std::vector<uint8_t>(64 * 1024, static_cast<uint8_t>(i + 1)));
  api::FakeProcesses processes;
  processes.add({42, "eboot.bin", "PPSA01234"}, &memory);
  GlueOptions options;
  options.max_ram_bytes = 96 * 1024; /* no spill folder: the values of about one and a half regions fit */
  const std::unique_ptr<api::Backend> backend = make_backend(options);
  Server server(processes, *backend);
  const std::string session = attach(server), s = "{\"session\":\"" + session + "\"";

  /* unknown initial value keeps every value it walks: it stops where they no longer fit, and says where */
  CHECK(call(server, "POST", "/api/v1/scan/first", s + ",\"type\":\"i32\",\"compare\":\"unknown\"}").status == 200);
  Reply status = wait_scan(server, session);
  CHECK(status.text("state") == "done" && status.flag("truncated") && status.has("covered"));
  const double covered = std::stod(status.text("covered")), count = std::stod(status.text("count"));
  CHECK(covered > 0.05 && covered < 0.5 && count > 16384 && count < 8 * 16384);
  /* narrowing it keeps saying so: the set still lacks the memory that was not walked */
  CHECK(call(server, "POST", "/api/v1/scan/next", s + ",\"compare\":\"unchanged\"}").status == 200);
  status = wait_scan(server, session);
  CHECK(status.flag("truncated") && status.text("covered") == std::to_string(covered).substr(0, status.text("covered").size()));
  /* a scan that fits covers everything and says nothing */
  CHECK(call(server, "POST", "/api/v1/scan/first", s + ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":\"0x03030303\"}").status == 200);
  status = wait_scan(server, session);
  CHECK(status.text("count") == "16384" && !status.flag("truncated") && !status.has("covered"));

  /* the table holds 1024 entries: 30 more into 1000 are refused as a whole */
  const auto entries = [](int n) {
    std::string list;
    for (int i = 0; i < n; i++) list += std::string(i ? "," : "") + "{\"address\":\"0x100000\",\"type\":\"u8\"}";
    return ",\"entries\":[" + list + "]}";
  };
  CHECK(call(server, "POST", "/api/v1/table/import", s + entries(1000)).text("imported") == "1000");
  const Reply full = call(server, "POST", "/api/v1/table/import", s + entries(30));
  CHECK(full.status == 400 && full.text("error").find("entries[24]") == 0 &&
        full.text("error").find("nothing was imported") != std::string::npos);
  CHECK(call(server, "GET", "/api/v1/table?session=" + session).json.items().size() == 1000);
  CHECK(call(server, "POST", "/api/v1/table/import", s + entries(24)).text("imported") == "24");
  CHECK(call(server, "GET", "/api/v1/table?session=" + session).json.items().size() == 1024);
}

} // namespace

TEST_MAIN({ run(); })
