#include "memdbg/test.hpp"
#include "server/json.hpp"

#include <vector>

using namespace memdbg::json;

/* Parses from a heap copy of exactly the text: a read past it trips ASan. */
static bool parses(const std::string &text, Value *out = nullptr) {
  const std::vector<char> copy(text.begin(), text.end());
  Value value;
  std::string error;
  const bool ok = parse(std::string_view(copy.data(), copy.size()), value, error);
  if (out) *out = value;
  return ok;
}

TEST_MAIN({
  Value v;
  CHECK(parses(" {\"a\": [1, -2.5e3, true, false, null, \"x\"], \"b\": {}} ", &v));
  CHECK(v.is_object() && v.find("a")->items().size() == 6 && v.find("b")->is_object());
  CHECK(v.find("a")->items()[1].text() == "-2.5e3");
  CHECK(v.find("missing") == nullptr && v.find("a")->find("x") == nullptr);

  /* a 64-bit integer and the digits typed survive */
  CHECK(parses("18446744073709551615", &v) && v.text() == "18446744073709551615");
  CHECK(parses("1.50", &v) && v.text() == "1.50");

  CHECK(parses("\"\\u00e9\\ud83d\\ude00\\n\\\"\\\\\\/\"", &v));
  CHECK(v.text() == "\xc3\xa9\xf0\x9f\x98\x80\n\"\\/");
  CHECK(parses("\"z\xc5\x82\"", &v) && v.text() == "z\xc5\x82");

  for (const char *bad :
       {"", " ", "{", "}", "[", "[1,]", "[1 2]", "{\"a\"}", "{\"a\":}", "{\"a\":1,}", "{a:1}",
        "{\"a\":1,\"a\":2}", "01", "1.", ".5", "-", "+1", "1e", "1e+", "0x10", "NaN", "tru",
        "nul", "truex", "\"", "\"abc", "\"\\x\"", "\"\\u12\"", "\"\\u12g4\"", "\"\\ud800\"",
        "\"\\ud800\\u0041\"", "\"\\udc00\"", "\"a\nb\"", "\"\xff\"", "\"\xc0\x80\"",
        "\"\xed\xa0\x80\"", "\"\xf4\x90\x80\x80\"", "\"\xe2\x82\"", "1 2", "{} x", "'a'",
        "[\"a\":1]", "\"\\", "\"\\u", "[", "{\"a\":[", "-", "\"\\ud83d\\u"})
    CHECK(!parses(bad));
  CHECK(!parses(std::string("\"a\0b\"", 5)));

  /* nesting is bounded, so a hostile body cannot overflow the stack */
  CHECK(parses(std::string(32, '[') + std::string(32, ']')));
  CHECK(!parses(std::string(33, '[') + std::string(33, ']')));
  CHECK(!parses(std::string(100000, '[')));
  CHECK(!parses(std::string(100000, '{')));

  /* every cut of a valid document fails cleanly */
  const std::string doc = "{\"k\":[1,2.5,\"s\\u00e9\\n\",true,null,{\"x\":-1e-3}],\"z\":\"\xc5\x82\"}";
  CHECK(parses(doc));
  for (size_t cut = 0; cut < doc.size(); cut++) CHECK(!parses(doc.substr(0, cut)));

  Value object = Value::object();
  object.set("n", 5).set("big", UINT64_MAX).set("neg", INT64_MIN).set("f", 0.1).set("t", true);
  object.set("s", "a\"b\\c\n\x01").set("null", Value()).set("list", Value::array().push(1).push("x"));
  object.set("n", 6); /* replaces */
  CHECK(serialize(object) ==
        "{\"n\":6,\"big\":18446744073709551615,\"neg\":-9223372036854775808,\"f\":0.1,\"t\":true,"
        "\"s\":\"a\\\"b\\\\c\\u000a\\u0001\",\"null\":null,\"list\":[1,\"x\"]}");
  CHECK(parses(serialize(object), &v) && serialize(v) == serialize(object));

  /* memory holds anything: bad UTF-8 goes out as U+FFFD and stays valid JSON */
  const std::string wild = serialize(Value(std::string("ok\xff\xc3(\xe2\x82", 7)));
  CHECK(wild == "\"ok\\ufffd\\ufffd(\\ufffd\\ufffd\"" && parses(wild));
  CHECK(serialize(Value(0.0 / 1.0)) == "0" && serialize(Value(1e300 * 1e300)) == "\"Infinity\"");
  CHECK(serialize(Value(1.0 / 3.0)) == "0.3333333333333333" && serialize(Value(1e21)) == "1e+21");
  CHECK(parses(serialize(Value(1e21))));
})
