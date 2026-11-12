/* Every endpoint against the fakes, without a socket. */
#include "support.hpp"

#include <chrono>
#include <thread>

using namespace memdbg;
using namespace memdbg_test;

static std::string q(const std::string &session) { return "{\"session\":\"" + session + "\""; }

static Reply wait_job(Server &server, const std::string &kind, const std::string &session) {
  for (int i = 0; i < 2000; i++) {
    Reply status = call(server, "GET", "/api/v1/" + kind + "/status?session=" + session);
    if (status.text("state") != "running") return status;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return {};
}

static void test_sessions() {
  Game game;
  Server server(game.processes, game.backend);

  Reply info = call(server, "GET", "/api/v1/info");
  CHECK(info.status == 200 && info.text("version") == "1" && !info.flag("attached") && !info.has("pid"));

  Reply list = call(server, "GET", "/api/v1/processes");
  CHECK(list.status == 200 && list.json.items().size() == 2);
  CHECK(json::serialize(list.json.items()[0]) == "{\"pid\":42,\"name\":\"eboot.bin\",\"titleId\":\"PPSA01234\"}");

  for (const char *body : {"", "{}", "{\"pid\":\"x\"}", "{\"pid\":0}", "{\"pid\":-1}", "{\"pid\":1.5}",
                           "{\"pid\":99999999999}", "[42]", "{\"pid\":42", "42", "{\"pid\":null}"})
    CHECK(call(server, "POST", "/api/v1/attach", body).status == 400);
  CHECK(call(server, "POST", "/api/v1/attach", "{\"pid\":7}").status == 404);
  CHECK(call(server, "POST", "/api/v1/attach", "{\"pid\":10}").status == 500); /* listed, cannot be opened */
  CHECK(call(server, "POST", "/api/v1/attach", "nonsense").text("error").rfind("bad JSON", 0) == 0);

  Reply attached = call(server, "POST", "/api/v1/attach", "{\"pid\":\"42\"}");
  const std::string session = attached.text("session");
  CHECK(attached.status == 200 && !session.empty() && attached.text("pid") == "42");
  CHECK(attached.text("name") == "eboot.bin" && attached.text("titleId") == "PPSA01234");
  info = call(server, "GET", "/api/v1/info");
  CHECK(info.flag("attached") && info.text("pid") == "42" && info.at("sessions").items().size() == 1);
  CHECK(info.at("sessions").items()[0].find("session")->text() == session);

  /* the session is needed, from the body or the query, and must exist */
  CHECK(call(server, "GET", "/api/v1/regions").status == 400);
  CHECK(call(server, "GET", "/api/v1/regions?session=").status == 400);
  CHECK(call(server, "GET", "/api/v1/regions?session=nope").status == 404);
  CHECK(call(server, "POST", "/api/v1/detach", "{\"session\":5}").status == 400);
  CHECK(call(server, "POST", "/api/v1/scan/cancel?session=" + session).status == 200);

  Reply regions = call(server, "GET", "/api/v1/regions?session=" + session);
  CHECK(regions.status == 200 && regions.json.items().size() == 2);
  CHECK(json::serialize(regions.json.items()[0]) ==
        "{\"start\":\"0x10000\",\"end\":\"0x10100\",\"size\":256,\"protection\":\"rw-\",\"graphics\":false,\"name\":\"anon:heap\"}");
  CHECK(regions.json.items()[1].find("protection")->text() == "r-x");

  /* a few sessions at most: a page that forgets to detach cannot eat the console */
  std::vector<std::string> more;
  for (int i = 0; i < 3; i++) more.push_back(attach(server));
  CHECK(!more[2].empty() && more[0] != more[1] && more[1] != session);
  CHECK(call(server, "POST", "/api/v1/attach", "{\"pid\":42}").status == 429);
  CHECK(call(server, "POST", "/api/v1/detach", q(more[0]) + "}").flag("detached"));
  CHECK(call(server, "POST", "/api/v1/detach", q(more[0]) + "}").status == 404);
  CHECK(!attach(server).empty());

  CHECK(call(server, "GET", "/api/v1/nope").status == 404);
  CHECK(call(server, "DELETE", "/api/v1/info").status == 405);
  CHECK(call(server, "OPTIONS", "/api/v1/attach").status == 204);
}

static void test_scan() {
  Game game;
  Server server(game.processes, game.backend);
  const std::string session = attach(server), s = q(session);
  game.put32(0, 100);
  game.put32(8, 100);
  game.put32(16, 100);
  game.put32(64, 7);

  Reply status = call(server, "GET", "/api/v1/scan/status?session=" + session);
  CHECK(json::serialize(status.json) ==
        "{\"state\":\"idle\",\"progress\":0,\"count\":0,\"truncated\":false,\"elapsedMs\":0}");
  CHECK(call(server, "GET", "/api/v1/scan/results?session=" + session).text("count") == "0");
  CHECK(call(server, "POST", "/api/v1/scan/next", s + ",\"compare\":\"changed\"}").status == 409);
  CHECK(call(server, "POST", "/api/v1/scan/undo", s + "}").status == 409);

  for (const char *rest : {
           "}",                                                       /* no type */
           ",\"type\":\"i33\",\"compare\":\"exact\",\"value\":1}",
           ",\"type\":5,\"compare\":\"exact\",\"value\":1}",
           ",\"type\":\"i32\"}",                                      /* no compare */
           ",\"type\":\"i32\",\"compare\":\"equal\",\"value\":1}",
           ",\"type\":\"i32\",\"compare\":\"exact\"}",                /* no value */
           ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":\"x\"}",
           ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":4294967296}",
           ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":1.5}",
           ",\"type\":\"u8\",\"compare\":\"exact\",\"value\":-1}",
           ",\"type\":\"i32\",\"compare\":\"between\",\"value\":1}", /* no value2 */
           ",\"type\":\"i32\",\"compare\":\"between\",\"value\":1,\"value2\":\"y\"}",
           ",\"type\":\"i32\",\"compare\":\"changed\"}",              /* next-only compare */
           ",\"type\":\"i32\",\"compare\":\"increased_by\",\"value\":1}",
           ",\"type\":\"utf8\",\"compare\":\"greater\",\"value\":\"a\"}",
           ",\"type\":\"utf8\",\"compare\":\"unknown\"}",
           ",\"type\":\"bytes\",\"compare\":\"exact\",\"value\":\"0g\"}",
           ",\"type\":\"utf8\",\"compare\":\"exact\",\"value\":\"\"}",
           ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":1,\"alignment\":0}",
           ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":1,\"alignment\":5000}",
           ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":1,\"tolerance\":0.1}",
           ",\"type\":\"f32\",\"compare\":\"exact\",\"value\":1,\"tolerance\":-1}",
           ",\"type\":\"f32\",\"compare\":\"exact\",\"value\":1,\"tolerance\":\"x\"}",
           ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":1,\"regions\":[]}",
           ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":1,\"regions\":{\"writable\":1}}",
           ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":1,\"regions\":{\"graphics\":\"no\"}}",
           ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":1,\"regions\":{\"system\":0}}",
           ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":1,\"regions\":{\"start\":\"0x20\",\"end\":\"0x10\"}}",
           ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":1,\"regions\":{\"start\":\"zz\"}}",
       }) {
    Reply reply = call(server, "POST", "/api/v1/scan/first", s + rest);
    CHECK(reply.status == 400 && !reply.text("error").empty());
  }
  const std::string long_text(257, 'a');
  CHECK(call(server, "POST", "/api/v1/scan/first",
             s + ",\"type\":\"utf8\",\"compare\":\"exact\",\"value\":\"" + long_text + "\"}").status == 400);
  CHECK(call(server, "POST", "/api/v1/scan/first", s + ",\"type\":\"i32\",\"compare\":\"between\",\"value\":1,\"value2\":\"y\"}")
            .text("error").rfind("value2:", 0) == 0);

  Reply started = call(server, "POST", "/api/v1/scan/first",
                       s + ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":100,\"regions\":{\"writable\":true}}");
  CHECK(started.status == 200 && started.text("state") == "running");
  status = wait_job(server, "scan", session);
  CHECK(status.text("state") == "done" && status.text("count") == "3" && status.text("progress") == "1");
  CHECK(!status.flag("truncated") && status.text("type") == "i32" && !status.has("error"));

  game.put32(8, 101);
  Reply results = call(server, "GET", "/api/v1/scan/results?session=" + session);
  CHECK(results.status == 200 && results.text("count") == "3" && results.text("offset") == "0");
  CHECK(json::serialize(results.at("items")) ==
        "[{\"address\":\"0x10000\",\"value\":100,\"previous\":100},"
        "{\"address\":\"0x10008\",\"value\":101,\"previous\":100},"
        "{\"address\":\"0x10010\",\"value\":100,\"previous\":100}]");
  results = call(server, "GET", "/api/v1/scan/results?session=" + session + "&offset=1&limit=1");
  CHECK(results.at("items").items().size() == 1 && results.text("count") == "3" && results.text("offset") == "1");
  CHECK(results.at("items").items()[0].find("address")->text() == "0x10008");
  CHECK(call(server, "GET", "/api/v1/scan/results?session=" + session + "&offset=0x2").at("items").items().size() == 1);
  CHECK(call(server, "GET", "/api/v1/scan/results?session=" + session + "&offset=99").at("items").items().empty());
  CHECK(call(server, "GET", "/api/v1/scan/results?session=" + session + "&limit=999999").at("items").items().size() == 3);
  CHECK(call(server, "GET", "/api/v1/scan/results?session=" + session + "&limit=-1").status == 400);
  CHECK(call(server, "GET", "/api/v1/scan/results?session=" + session + "&offset=x").status == 400);

  /* next: the type is the first scan's; "unknown" is refused; values are checked again */
  CHECK(call(server, "POST", "/api/v1/scan/next", s + ",\"compare\":\"unknown\"}").status == 400);
  CHECK(call(server, "POST", "/api/v1/scan/next", s + ",\"compare\":\"increased_by\"}").status == 400);
  CHECK(call(server, "POST", "/api/v1/scan/next", s + ",\"compare\":\"exact\",\"value\":\"q\"}").status == 400);
  CHECK(call(server, "POST", "/api/v1/scan/next", s + ",\"compare\":\"increased_by\",\"value\":\"0x1\"}").status == 200);
  status = wait_job(server, "scan", session);
  CHECK(status.text("state") == "done" && status.text("count") == "1");
  results = call(server, "GET", "/api/v1/scan/results?session=" + session);
  CHECK(json::serialize(results.at("items")) == "[{\"address\":\"0x10008\",\"value\":101,\"previous\":101}]");

  status = call(server, "POST", "/api/v1/scan/undo", s + "}");
  CHECK(status.status == 200 && status.text("count") == "3" && status.text("state") == "done");
  CHECK(call(server, "POST", "/api/v1/scan/undo", s + "}").status == 409);

  /* a hit whose page went away: the value is null, the reply stays whole */
  game.memory.unmap(0x10000);
  results = call(server, "GET", "/api/v1/scan/results?session=" + session + "&limit=1");
  CHECK(json::serialize(results.at("items")) == "[{\"address\":\"0x10000\",\"value\":null,\"previous\":100}]");

  status = call(server, "POST", "/api/v1/scan/reset", s + "}");
  CHECK(status.text("state") == "idle" && status.text("count") == "0" && !status.has("type"));
  CHECK(call(server, "GET", "/api/v1/scan/results?session=" + session).text("count") == "0");
  CHECK(call(server, "POST", "/api/v1/scan/next", s + ",\"compare\":\"changed\"}").status == 409);
}

static void test_scan_types_and_limits() {
  Game game;
  Server server(game.processes, game.backend);
  const std::string session = attach(server), s = q(session);
  game.put(32, "hello\0", 6);
  const uint64_t big = 0xfedcba9876543210;
  game.put(48, &big, 8);
  const float f = 1.5f;
  game.put(60, &f, 4);

  CHECK(call(server, "POST", "/api/v1/scan/first", s + ",\"type\":\"utf8\",\"compare\":\"exact\",\"value\":\"hello\"}").status == 200);
  CHECK(wait_job(server, "scan", session).text("count") == "1");
  CHECK(json::serialize(call(server, "GET", "/api/v1/scan/results?session=" + session).at("items")) ==
        "[{\"address\":\"0x10020\",\"value\":\"hello\",\"previous\":\"hello\"}]");
  CHECK(call(server, "POST", "/api/v1/scan/next", s + ",\"compare\":\"greater\",\"value\":\"a\"}").status == 400);
  CHECK(call(server, "POST", "/api/v1/scan/next", s + ",\"compare\":\"unchanged\"}").status == 200);
  CHECK(wait_job(server, "scan", session).text("count") == "1");

  /* 64-bit values go out as strings and come in as strings, hex or numbers */
  CHECK(call(server, "POST", "/api/v1/scan/first",
             s + ",\"type\":\"u64\",\"compare\":\"exact\",\"value\":\"0xfedcba9876543210\"}").status == 200);
  CHECK(wait_job(server, "scan", session).text("count") == "1");
  CHECK(json::serialize(call(server, "GET", "/api/v1/scan/results?session=" + session).at("items")) ==
        "[{\"address\":\"0x10030\",\"value\":\"18364758544493064720\",\"previous\":\"18364758544493064720\"}]");
  CHECK(call(server, "POST", "/api/v1/scan/first",
             s + ",\"type\":\"u64\",\"compare\":\"exact\",\"value\":18364758544493064720}").status == 200);
  CHECK(wait_job(server, "scan", session).text("count") == "1");

  CHECK(call(server, "POST", "/api/v1/scan/first",
             s + ",\"type\":\"bytes\",\"compare\":\"exact\",\"value\":\"68 65 6C\"}").status == 200);
  CHECK(wait_job(server, "scan", session).text("count") == "1");
  CHECK(call(server, "GET", "/api/v1/scan/results?session=" + session).at("items").items()[0].find("value")->text() == "68656c");

  CHECK(call(server, "POST", "/api/v1/scan/first",
             s + ",\"type\":\"f32\",\"compare\":\"exact\",\"value\":1.50,\"tolerance\":0.25,\"alignment\":4}").status == 200);
  CHECK(wait_job(server, "scan", session).text("count") == "1");
  CHECK(call(server, "GET", "/api/v1/scan/results?session=" + session).at("items").items()[0].find("value")->text() == "1.5");

  /* unknown initial value over everything readable; the engine's cap shows as truncated */
  game.backend.knobs.max_hits = 10;
  CHECK(call(server, "POST", "/api/v1/scan/first", s + ",\"type\":\"u8\",\"compare\":\"unknown\"}").status == 200);
  Reply status = wait_job(server, "scan", session);
  CHECK(status.text("count") == "10" && status.flag("truncated"));
  /* the region filter reaches the engine */
  CHECK(call(server, "POST", "/api/v1/scan/first",
             s + ",\"type\":\"u8\",\"compare\":\"unknown\",\"regions\":{\"executable\":true,\"start\":\"0x20002\",\"end\":131078}}").status == 200);
  CHECK(wait_job(server, "scan", session).text("count") == "4");

  game.backend.knobs.fail = true;
  CHECK(call(server, "POST", "/api/v1/scan/first", s + ",\"type\":\"u8\",\"compare\":\"unknown\"}").status == 200);
  status = wait_job(server, "scan", session);
  CHECK(status.text("state") == "failed" && status.text("error") == "fake failure");
}

static void test_memory() {
  Game game;
  Server server(game.processes, game.backend);
  const std::string session = attach(server), s = q(session);
  game.put32(0, 0x04030201);

  Reply read = call(server, "POST", "/api/v1/read", s + ",\"address\":\"0x10000\",\"size\":6}");
  CHECK(json::serialize(read.json) == "{\"address\":\"0x10000\",\"hex\":\"010203040000\",\"readable\":[[0,6]]}");
  /* a window over a hole: zeros there, and the ranges say which bytes are real */
  read = call(server, "POST", "/api/v1/read", s + ",\"address\":65532,\"size\":\"8\"}");
  CHECK(json::serialize(read.json) == "{\"address\":\"0xfffc\",\"hex\":\"0000000001020304\",\"readable\":[[4,4]]}");
  read = call(server, "POST", "/api/v1/read", s + ",\"address\":\"0x500\",\"size\":2}");
  CHECK(read.status == 200 && read.text("hex") == "0000" && read.at("readable").items().empty());
  for (const char *rest : {"}", ",\"address\":\"0x10000\"}", ",\"size\":4}", ",\"address\":\"0x10000\",\"size\":0}",
                           ",\"address\":\"0x10000\",\"size\":262145}", ",\"address\":\"q\",\"size\":4}",
                           ",\"address\":-5,\"size\":4}", ",\"address\":\"0xffffffffffffffff\",\"size\":4}",
                           ",\"address\":[1],\"size\":4}"})
    CHECK(call(server, "POST", "/api/v1/read", s + rest).status == 400);
  CHECK(call(server, "POST", "/api/v1/read", s + ",\"address\":\"0x10000\",\"size\":262144}").status == 200);

  Reply written = call(server, "POST", "/api/v1/write", s + ",\"address\":\"0x10004\",\"type\":\"i32\",\"value\":-2}");
  CHECK(written.status == 200 && written.text("written") == "4" && game.get32(4) == 0xfffffffe);
  written = call(server, "POST", "/api/v1/write", s + ",\"address\":\"0x10008\",\"hex\":\"AA bb cc\"}");
  CHECK(written.text("written") == "3" && game.get32(8) == 0x00ccbbaa);
  written = call(server, "POST", "/api/v1/write", s + ",\"address\":\"0x10010\",\"type\":\"utf16\",\"value\":\"ok\"}");
  CHECK(written.text("written") == "4" && game.get32(16) == 0x006b006f);
  CHECK(call(server, "POST", "/api/v1/write", s + ",\"address\":\"0x900000\",\"hex\":\"00\"}").status == 422);
  for (const char *rest : {"}", ",\"address\":\"0x10000\"}", ",\"address\":\"0x10000\",\"hex\":\"\"}",
                           ",\"address\":\"0x10000\",\"hex\":\"abc\"}", ",\"address\":\"0x10000\",\"hex\":5}",
                           ",\"address\":\"0x10000\",\"type\":\"i32\"}", ",\"address\":\"0x10000\",\"value\":1}",
                           ",\"address\":\"0x10000\",\"type\":\"i32\",\"value\":\"x\"}",
                           ",\"address\":\"0x10000\",\"type\":\"i32\",\"value\":1,\"hex\":\"00\"}",
                           ",\"hex\":\"00\"}", ",\"address\":\"0xffffffffffffffff\",\"hex\":\"0000\"}"})
    CHECK(call(server, "POST", "/api/v1/write", s + rest).status == 400);
  CHECK(game.get32(0) == 0x04030201); /* the refused writes wrote nothing */
}

static void test_table() {
  Game game;
  Server server(game.processes, game.backend);
  const std::string session = attach(server), s = q(session);
  game.put32(0, 500);
  const uint64_t pointer = 0x10040;
  game.put(128, &pointer, 8);
  game.put32(0x40 + 8, 77);

  CHECK(json::serialize(call(server, "GET", "/api/v1/table?session=" + session).json) == "[]");
  Reply added = call(server, "POST", "/api/v1/table", s + ",\"label\":\"Gold\",\"address\":\"0x10000\",\"type\":\"i32\"}");
  CHECK(json::serialize(added.json) ==
        "{\"id\":1,\"label\":\"Gold\",\"address\":\"0x10000\",\"type\":\"i32\",\"value\":500,\"frozen\":false,\"freezeMode\":\"exact\"}");
  added = call(server, "POST", "/api/v1/table",
               s + ",\"label\":\"HP\",\"pointer\":{\"base\":\"0x10080\",\"offsets\":[8]},\"type\":\"u16\"}");
  CHECK(json::serialize(added.json) ==
        "{\"id\":2,\"label\":\"HP\",\"address\":\"0x10048\",\"pointer\":{\"base\":\"0x10080\",\"offsets\":[\"0x8\"]},"
        "\"type\":\"u16\",\"value\":77,\"frozen\":false,\"freezeMode\":\"exact\"}");
  added = call(server, "POST", "/api/v1/table", s + ",\"address\":\"0x10000\",\"type\":\"bytes\",\"length\":2}");
  CHECK(added.text("id") == "3" && added.text("length") == "2" && added.text("value") == "f401" && added.text("label") == "");
  added = call(server, "POST", "/api/v1/table", s + ",\"pointer\":{\"base\":\"0x500\",\"offsets\":[\"-0x10\",0]},\"type\":\"utf8\"}");
  CHECK(added.status == 200 && added.at("address").is_null() && added.at("value").is_null() && added.text("length") == "16");
  CHECK(json::serialize(added.at("pointer")) == "{\"base\":\"0x500\",\"offsets\":[\"-0x10\",\"0x0\"]}");

  const std::string long_label(129, 'x');
  for (const std::string &rest : std::vector<std::string>{
           "}", ",\"address\":\"0x10000\"}", ",\"type\":\"i32\"}", ",\"address\":\"0x10000\",\"type\":\"int\"}",
           ",\"address\":\"zz\",\"type\":\"i32\"}", ",\"address\":\"0x1\",\"pointer\":{\"base\":1,\"offsets\":[0]},\"type\":\"i32\"}",
           ",\"pointer\":{\"base\":1},\"type\":\"i32\"}", ",\"pointer\":{\"offsets\":[1]},\"type\":\"i32\"}",
           ",\"pointer\":{\"base\":1,\"offsets\":[]},\"type\":\"i32\"}", ",\"pointer\":{\"base\":1,\"offsets\":[\"x\"]},\"type\":\"i32\"}",
           ",\"pointer\":{\"base\":1,\"offsets\":[0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16]},\"type\":\"i32\"}",
           ",\"pointer\":7,\"type\":\"i32\"}", ",\"address\":\"0x1\",\"type\":\"i32\",\"label\":5}",
           ",\"address\":\"0x1\",\"type\":\"i32\",\"label\":\"" + long_label + "\"}",
           ",\"address\":\"0x1\",\"type\":\"utf8\",\"length\":0}", ",\"address\":\"0x1\",\"type\":\"utf8\",\"length\":5000}",
           ",\"address\":\"0x1\",\"type\":\"i32\",\"label\":\"refuse\"}"})
    CHECK(call(server, "POST", "/api/v1/table", s + rest).status == 400);
  CHECK(call(server, "POST", "/api/v1/table", s + ",\"address\":\"0x1\",\"type\":\"i32\",\"label\":\"refuse\"}").text("error") == "fake refusal");

  const std::string one = "/api/v1/table/1?session=" + session;
  Reply patched = call(server, "PATCH", one, "{\"label\":\"Coins\",\"value\":900}");
  CHECK(patched.status == 200 && patched.text("label") == "Coins" && patched.text("value") == "900" && game.get32(0) == 900);
  patched = call(server, "PATCH", "/api/v1/table/1", s + ",\"type\":\"u8\"}");
  CHECK(patched.text("type") == "u8" && patched.text("value") == "132");
  patched = call(server, "PATCH", one, "{\"type\":\"i32\"}");

  /* freezing without a value holds what memory has now */
  patched = call(server, "PATCH", one, "{\"frozen\":true}");
  CHECK(patched.flag("frozen") && patched.text("frozenValue") == "900");
  game.put32(0, 1);
  Reply table = call(server, "GET", "/api/v1/table?session=" + session);
  CHECK(table.json.items().size() == 4 && table.json.items()[0].find("value")->text() == "900" && game.get32(0) == 900);
  /* a new value for a frozen entry moves the freeze with it */
  patched = call(server, "PATCH", one, "{\"value\":\"0x10\"}");
  CHECK(patched.text("value") == "16" && patched.text("frozenValue") == "16");
  patched = call(server, "PATCH", one, "{\"frozenValue\":5}");
  CHECK(patched.text("frozenValue") == "5" && patched.flag("frozen"));
  patched = call(server, "PATCH", one, "{\"frozen\":false}");
  CHECK(!patched.flag("frozen") && !patched.has("frozenValue"));
  game.put32(0, 3);
  CHECK(call(server, "GET", "/api/v1/table?session=" + session).json.items()[0].find("value")->text() == "3");
  patched = call(server, "PATCH", one, "{\"frozen\":true,\"frozenValue\":\"12\"}");
  CHECK(patched.flag("frozen") && patched.text("frozenValue") == "12");
  call(server, "PATCH", one, "{\"frozen\":false}");

  CHECK(call(server, "PATCH", "/api/v1/table/3?session=" + session, "{\"type\":\"utf8\",\"length\":4,\"value\":\"abcd\"}").text("value") == "abcd");
  for (const char *body : {"{}", "{\"other\":1}", "{\"label\":5}", "{\"type\":\"x\"}", "{\"value\":\"x\"}", "{\"frozen\":1}",
                           "{\"frozenValue\":\"x\"}", "{\"value\":99999999999}", "[1]", "{\"label\":"})
    CHECK(call(server, "PATCH", one, body).status == 400);
  CHECK(call(server, "PATCH", one, "{\"frozenValue\":\"x\"}").text("error").rfind("frozenValue:", 0) == 0);
  CHECK(call(server, "PATCH", "/api/v1/table/99?session=" + session, "{\"label\":\"a\"}").status == 404);
  CHECK(call(server, "PATCH", "/api/v1/table/abc?session=" + session, "{\"label\":\"a\"}").status == 400);
  CHECK(call(server, "PATCH", "/api/v1/table/0?session=" + session, "{\"label\":\"a\"}").status == 400);
  CHECK(call(server, "PATCH", "/api/v1/table/1", "{\"label\":\"a\"}").status == 400); /* no session */
  /* an entry that leads nowhere cannot be written or frozen blindly */
  CHECK(call(server, "PATCH", "/api/v1/table/4?session=" + session, "{\"value\":\"a\"}").status == 409);
  CHECK(call(server, "PATCH", "/api/v1/table/4?session=" + session, "{\"frozen\":true}").status == 422);
  CHECK(call(server, "PATCH", "/api/v1/table/4?session=" + session, "{\"frozen\":true,\"frozenValue\":\"a\"}").status == 200);

  Reply exported = call(server, "GET", "/api/v1/table/export?session=" + session);
  CHECK(json::serialize(exported.json) ==
        "{\"version\":1,\"entries\":[{\"label\":\"Coins\",\"address\":\"0x10000\",\"type\":\"i32\"},"
        "{\"label\":\"HP\",\"pointer\":{\"base\":\"0x10080\",\"offsets\":[\"0x8\"]},\"type\":\"u16\"},"
        "{\"label\":\"\",\"address\":\"0x10000\",\"type\":\"utf8\",\"length\":4},"
        "{\"label\":\"\",\"pointer\":{\"base\":\"0x500\",\"offsets\":[\"-0x10\",\"0x0\"]},\"type\":\"utf8\",\"length\":16}]}");

  CHECK(call(server, "DELETE", "/api/v1/table/2?session=" + session).text("deleted") == "2");
  CHECK(call(server, "DELETE", "/api/v1/table/2?session=" + session).status == 404);
  CHECK(call(server, "DELETE", "/api/v1/table/x?session=" + session).status == 400);
  CHECK(call(server, "DELETE", "/api/v1/table/1").status == 400);
  CHECK(call(server, "GET", "/api/v1/table/1?session=" + session).status == 405);

  /* the exported document goes back in as it came out, into another session */
  const std::string other = attach(server);
  std::string document = exported.raw.body;
  document.insert(1, "\"session\":\"" + other + "\",");
  CHECK(call(server, "POST", "/api/v1/table/import", document).text("imported") == "4");
  Reply imported = call(server, "GET", "/api/v1/table?session=" + other);
  CHECK(imported.json.items().size() == 4 && imported.json.items()[1].find("value")->text() == "77");
  CHECK(!imported.json.items()[3].find("frozen")->boolean());
  /* one bad entry and nothing is added */
  CHECK(call(server, "POST", "/api/v1/table/import",
             q(other) + ",\"entries\":[{\"address\":\"0x1\",\"type\":\"i32\"},{\"address\":\"0x1\"}]}").text("error") ==
        "entries[1]: type is required");
  CHECK(call(server, "POST", "/api/v1/table/import", q(other) + "}").status == 400);
  CHECK(call(server, "POST", "/api/v1/table/import", q(other) + ",\"entries\":{}}").status == 400);
  CHECK(call(server, "POST", "/api/v1/table/import", q(other) + ",\"entries\":[5]}").status == 400);
  CHECK(call(server, "GET", "/api/v1/table?session=" + other).json.items().size() == 4);
  CHECK(call(server, "POST", "/api/v1/table/import", q(other) + ",\"entries\":[]}").text("imported") == "0");
}

static void test_search() {
  Game game;
  Server server(game.processes, game.backend);
  const std::string session = attach(server), s = q(session);
  game.put(16, "Hello", 5);
  const uint8_t wide[] = {'h', 0, 'i', 0, '!', 0};
  game.put(40, wide, 6);
  const uint64_t pointers[] = {0x10010, 0x10000, 0x10011};
  game.put(64, pointers, 24);

  Reply status = call(server, "GET", "/api/v1/search/status?session=" + session);
  CHECK(status.text("state") == "idle" && !status.has("kind"));
  CHECK(call(server, "GET", "/api/v1/search/results?session=" + session).text("count") == "0");

  for (const char *rest : {"}", ",\"pattern\":\"\"}", ",\"pattern\":\"4\"}", ",\"pattern\":\"?? ??\"}", ",\"pattern\":\"zz\"}",
                           ",\"pattern\":5}", ",\"pattern\":\"48\",\"regions\":3}"})
    CHECK(call(server, "POST", "/api/v1/search/pattern", s + rest).status == 400);
  /* no regions: game data only (writable, no code), so the pattern in the executable is not found */
  CHECK(call(server, "POST", "/api/v1/search/pattern", s + ",\"pattern\":\"48 8B ?? 05\"}").status == 200);
  CHECK(wait_job(server, "search", session).text("count") == "0");
  Reply started = call(server, "POST", "/api/v1/search/pattern", s + ",\"pattern\":\"48 8B ?? 05\",\"regions\":{}}");
  CHECK(started.status == 200 && started.text("kind") == "pattern");
  status = wait_job(server, "search", session);
  CHECK(status.text("state") == "done" && status.text("count") == "2" && status.text("kind") == "pattern");
  CHECK(json::serialize(call(server, "GET", "/api/v1/search/results?session=" + session).json) ==
        "{\"count\":2,\"offset\":0,\"items\":[{\"address\":\"0x20000\",\"module\":\"executable+0x0\"},"
        "{\"address\":\"0x20005\",\"module\":\"executable+0x5\"}]}");
  CHECK(call(server, "GET", "/api/v1/search/results?session=" + session + "&offset=1&limit=5").at("items").items().size() == 1);
  CHECK(call(server, "POST", "/api/v1/search/pattern", s + ",\"pattern\":\"48 8B ?? 05\",\"regions\":{\"executable\":false}}").status == 200);
  CHECK(wait_job(server, "search", session).text("count") == "0");

  for (const char *rest : {"}", ",\"text\":\"\"}", ",\"text\":5}", ",\"text\":\"a\",\"encoding\":\"latin1\"}",
                           ",\"text\":\"a\",\"caseSensitive\":\"no\"}", ",\"text\":\"a\",\"encoding\":16}"})
    CHECK(call(server, "POST", "/api/v1/search/text", s + rest).status == 400);
  CHECK(call(server, "POST", "/api/v1/search/text", s + ",\"text\":\"hello\"}").status == 200);
  CHECK(wait_job(server, "search", session).text("count") == "0"); /* case sensitive unless told */
  CHECK(call(server, "POST", "/api/v1/search/text", s + ",\"text\":\"hello\",\"caseSensitive\":false}").status == 200);
  CHECK(wait_job(server, "search", session).text("count") == "1");
  CHECK(call(server, "POST", "/api/v1/search/text", s + ",\"text\":\"hi!\",\"encoding\":\"utf16\"}").status == 200);
  status = wait_job(server, "search", session);
  CHECK(status.text("count") == "1" && status.text("kind") == "text");
  CHECK(call(server, "GET", "/api/v1/search/results?session=" + session).at("items").items()[0].find("address")->text() == "0x10028");

  for (const char *rest : {"}", ",\"target\":\"x\"}", ",\"target\":\"0x10010\",\"maxOffset\":-1}", ",\"maxOffset\":4}"})
    CHECK(call(server, "POST", "/api/v1/search/pointers", s + rest).status == 400);
  CHECK(call(server, "POST", "/api/v1/search/pointers", s + ",\"target\":\"0x10010\",\"maxOffset\":\"0x10\"}").status == 200);
  status = wait_job(server, "search", session);
  CHECK(status.text("count") == "2" && status.text("kind") == "pointers");
  CHECK(json::serialize(call(server, "GET", "/api/v1/search/results?session=" + session).at("items")) ==
        "[{\"address\":\"0x10040\",\"value\":\"0x10010\",\"offset\":\"0x0\"},"
        "{\"address\":\"0x10048\",\"value\":\"0x10000\",\"offset\":\"0x10\"}]");

  game.backend.knobs.fail = true;
  CHECK(call(server, "POST", "/api/v1/search/pattern", s + ",\"pattern\":\"00\"}").status == 200);
  status = wait_job(server, "search", session);
  CHECK(status.text("state") == "failed" && status.text("error") == "fake failure");
}

static void test_view() {
  Game game;
  Server server(game.processes, game.backend);
  const std::string session = attach(server);
  const uint8_t bytes[] = {0x41, 0x00, 0x42, 0x00, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00};
  game.put(0, bytes, sizeof(bytes));

  Reply inspect = call(server, "GET", "/api/v1/view/inspect?session=" + session + "&address=0x10000");
  CHECK(inspect.status == 200 && inspect.text("address") == "0x10000" && inspect.text("readable") == "64");
  CHECK(inspect.text("hex") == "41004200ffffffff0000000000000000");
  CHECK(json::serialize(inspect.at("values")) ==
        "{\"i8\":65,\"u8\":65,\"i16\":65,\"u16\":65,\"i32\":4325441,\"u32\":4325441,"
        "\"i64\":\"-4290641855\",\"u64\":\"18446744069418909761\",\"f32\":6.061234e-39,\"f64\":\"NaN\","
        "\"pointer\":\"0xffffffff00420041\",\"utf8\":\"A\",\"utf16\":\"AB\xef\xbf\xbf\xef\xbf\xbf\"}");
  /* near the end of a block only the types that fit have a value */
  inspect = call(server, "GET", "/api/v1/view/inspect?session=" + session + "&address=0x100fd");
  CHECK(inspect.text("readable") == "3" && inspect.at("values").find("u16")->text() == "0");
  CHECK(inspect.at("values").find("u32")->is_null() && inspect.at("values").find("pointer")->is_null());
  inspect = call(server, "GET", "/api/v1/view/inspect?session=" + session + "&address=0x999");
  CHECK(inspect.status == 200 && inspect.text("readable") == "0" && inspect.text("hex").empty());
  CHECK(inspect.at("values").find("u8")->is_null() && inspect.at("values").find("utf8")->is_null());
  CHECK(call(server, "GET", "/api/v1/view/inspect?session=" + session + "&address=0xffffffffffffffff").status == 200);
  CHECK(call(server, "GET", "/api/v1/view/inspect?session=" + session).status == 400);
  CHECK(call(server, "GET", "/api/v1/view/inspect?session=" + session + "&address=here").status == 400);

  const std::string changes = "/api/v1/view/changes?session=" + session + "&address=0x10000&size=8";
  Reply first = call(server, "GET", changes);
  CHECK(json::serialize(first.json) ==
        "{\"address\":\"0x10000\",\"first\":true,\"hex\":\"41004200ffffffff\",\"readable\":[[0,8]],\"changed\":[]}");
  game.put8(1, 9);
  game.put8(2, 9);
  game.put8(7, 0);
  Reply second = call(server, "GET", changes);
  CHECK(!second.flag("first") && json::serialize(second.at("changed")) == "[[1,2],[7,1]]" && second.text("hex") == "41090900ffffff00");
  CHECK(json::serialize(call(server, "GET", changes).at("changed")) == "[]");
  CHECK(call(server, "GET", "/api/v1/view/changes?session=" + session + "&address=0x10000").status == 400);
  CHECK(call(server, "GET", "/api/v1/view/changes?session=" + session + "&address=0x10000&size=0").status == 400);
  CHECK(call(server, "GET", "/api/v1/view/changes?session=" + session + "&address=0x10000&size=9999999").status == 400);
}

static void test_jobs() {
  Game game;
  Server server(game.processes, game.backend);
  const std::string session = attach(server), s = q(session);
  game.put32(0, 100);
  game.backend.knobs.steps = 400;
  game.backend.knobs.step_ms = 5;

  const std::string first = s + ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":100}";
  CHECK(call(server, "POST", "/api/v1/scan/first", first).status == 200);
  /* one job per session: a second scan or a search waits its turn */
  CHECK(call(server, "POST", "/api/v1/scan/first", first).status == 409);
  CHECK(call(server, "POST", "/api/v1/scan/next", s + ",\"compare\":\"changed\"}").status == 409);
  CHECK(call(server, "POST", "/api/v1/search/pattern", s + ",\"pattern\":\"00\"}").status == 409);
  CHECK(call(server, "GET", "/api/v1/scan/results?session=" + session).status == 409);
  CHECK(call(server, "POST", "/api/v1/scan/reset", s + "}").status == 409);
  CHECK(call(server, "POST", "/api/v1/scan/undo", s + "}").status == 409);
  /* the rest of the session keeps working while it runs */
  CHECK(call(server, "POST", "/api/v1/read", s + ",\"address\":\"0x10000\",\"size\":4}").text("hex") == "64000000");
  CHECK(call(server, "GET", "/api/v1/table?session=" + session).status == 200);
  CHECK(call(server, "GET", "/api/v1/search/status?session=" + session).text("state") == "idle");
  /* and another session runs its own job */
  const std::string other = attach(server);
  CHECK(call(server, "POST", "/api/v1/search/pattern", q(other) + ",\"pattern\":\"48\"}").status == 200);

  std::this_thread::sleep_for(std::chrono::milliseconds(60));
  Reply status = call(server, "GET", "/api/v1/scan/status?session=" + session);
  CHECK(status.text("state") == "running" && status.text("progress") != "0" && status.text("progress") != "1");
  CHECK(std::atoi(status.text("elapsedMs").c_str()) >= 50 && game.backend.knobs.running == 2);

  Reply cancelled = call(server, "POST", "/api/v1/scan/cancel", s + "}");
  CHECK(cancelled.status == 200);
  status = wait_job(server, "scan", session);
  CHECK(status.text("state") == "cancelled" && status.text("count") == "0" && status.text("progress") != "1");
  CHECK(call(server, "POST", "/api/v1/scan/cancel", s + "}").text("state") == "cancelled"); /* twice is fine */
  CHECK(call(server, "GET", "/api/v1/scan/results?session=" + session).text("count") == "0");
  CHECK(call(server, "POST", "/api/v1/search/cancel", q(other) + "}").status == 200);
  CHECK(wait_job(server, "search", other).text("state") == "cancelled");

  /* after a cancel the session takes a new job */
  game.backend.knobs.steps = 1;
  game.backend.knobs.step_ms = 0;
  CHECK(call(server, "POST", "/api/v1/scan/first", first).status == 200);
  CHECK(wait_job(server, "scan", session).text("count") == "1");

  /* detaching and shutting down do not wait for a long job to finish by itself */
  game.backend.knobs.steps = 100000;
  game.backend.knobs.step_ms = 5;
  CHECK(call(server, "POST", "/api/v1/scan/first", first).status == 200);
  CHECK(call(server, "POST", "/api/v1/search/pattern", q(other) + ",\"pattern\":\"48\"}").status == 200);
  const auto before = std::chrono::steady_clock::now();
  CHECK(call(server, "POST", "/api/v1/detach", s + "}").status == 200);
  server.stop();
  CHECK(std::chrono::steady_clock::now() - before < std::chrono::seconds(5));
  CHECK(game.backend.knobs.running == 0);
  CHECK(call(server, "GET", "/api/v1/scan/status?session=" + other).status == 404);
}

TEST_MAIN({
  test_sessions();
  test_scan();
  test_scan_types_and_limits();
  test_memory();
  test_table();
  test_search();
  test_view();
  test_jobs();
})
