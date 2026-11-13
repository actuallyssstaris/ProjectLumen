/* Host tests for Themes round 2: the personal Home layout (source/themes
   layout.cpp: rules, parse/serialize, Zhi conversion, folder edits, files)
   and the pure rules of its Connect routes (connect/api/themes_r2_rules.hpp:
   If-Match, cover names and caps, fetch types, SteamGridDB addresses), plus
   the ZhiThemes import into layout.json and covers/. */
#include "test_harness.h"

#include "../source/connect/api/themes_preview_rules.hpp"
#include "../source/connect/api/themes_r2_rules.hpp"
#include "connect/server_internal.hpp"
#include "aniketos_themes/layout.hpp"
#include "aniketos_themes/theme_store.hpp"

#include <onion/fs.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

namespace L = AkThemes::Layout;
namespace th = web::themes;

#define EXPECT_STR(expected, actual)                                          \
  do {                                                                        \
    const std::string expected__ = (expected), actual__ = (actual);           \
    if (expected__ != actual__)                                               \
      return onion_test_fail(__FILE__, __LINE__, "expected \"%s\", got \"%s\"", \
                             expected__.c_str(), actual__.c_str());           \
  } while (0)

std::string tests_dir() {
  const char *root = std::getenv("ONION_TEST_ROOT");
  return root ? root : ONION_TEST_DIR;
}

std::string slurp(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}

void spit(const std::string &path, const std::string &text) {
  std::ofstream out(path, std::ios::binary);
  out << text;
}

std::string temp_dir() {
  char pattern[] = "/tmp/onion-layout-XXXXXX";
  const char *made = mkdtemp(pattern);
  return made ? made : "";
}

bool has_note(const L::Report &r, const std::string &part) {
  for (const std::string &n : r.notes)
    if (n.find(part) != std::string::npos)
      return true;
  return false;
}

int test_name_rules() {
  TEST_ASSERT_TRUE(L::ValidCoverName("PPSA01234_1x1_1.png"));
  TEST_ASSERT_TRUE(L::ValidCoverName("CUSA00001_2x3_999.jpeg"));
  TEST_ASSERT_TRUE(L::ValidCoverName("PPSA01234_92x43_12.jpg"));
  TEST_ASSERT_TRUE(L::ValidCoverName("PPSA01234_16x9_3.mp4"));
  TEST_ASSERT_TRUE(L::ValidCoverName("PPSA01234_logo_1.png"));
  TEST_ASSERT_TRUE(!L::ValidCoverName("PPSA01234_logo_1.mp4"));  /* no moving logos */
  TEST_ASSERT_TRUE(!L::ValidCoverName("PPSA01234_92x43_1.mp4"));
  TEST_ASSERT_TRUE(!L::ValidCoverName("ppsa01234_1x1_1.png"));   /* case */
  TEST_ASSERT_TRUE(!L::ValidCoverName("PPSA01234_1x1_1.PNG"));
  TEST_ASSERT_TRUE(!L::ValidCoverName("PPSA01234_1x1_0.png"));   /* n from 1 */
  TEST_ASSERT_TRUE(!L::ValidCoverName("PPSA01234_1x1_01.png"));
  TEST_ASSERT_TRUE(!L::ValidCoverName("PPSA01234_1x1_1000.png"));
  TEST_ASSERT_TRUE(!L::ValidCoverName("PPSA01234_steam_1.png"));
  TEST_ASSERT_TRUE(!L::ValidCoverName("PPSA01234_1x1_1.gif"));
  TEST_ASSERT_TRUE(!L::ValidCoverName("PPSA01234_1x1_1.png/../x"));
  TEST_ASSERT_TRUE(!L::ValidCoverName("../PPSA01234_1x1_1.png"));
  TEST_ASSERT_TRUE(!L::ValidCoverName("PPSA01234_1x1_1.png.png"));
  TEST_ASSERT_TRUE(!L::ValidCoverName(""));

  TEST_ASSERT_TRUE(L::ValidFolderIconName("mosaic_1a2b3c4d.png"));
  TEST_ASSERT_TRUE(L::ValidFolderIconName("-my.icon_2.png"));
  TEST_ASSERT_TRUE(L::ValidFolderIconName(std::string(80, 'a') + ".png"));
  TEST_ASSERT_TRUE(!L::ValidFolderIconName(std::string(81, 'a') + ".png"));
  TEST_ASSERT_TRUE(!L::ValidFolderIconName(".hidden.png"));
  TEST_ASSERT_TRUE(!L::ValidFolderIconName("../x.png"));
  TEST_ASSERT_TRUE(!L::ValidFolderIconName("a/b.png"));
  TEST_ASSERT_TRUE(!L::ValidFolderIconName("x.jpg"));
  TEST_ASSERT_TRUE(!L::ValidFolderIconName("x.PNG"));
  TEST_ASSERT_TRUE(!L::ValidFolderIconName(".png"));

  TEST_ASSERT_TRUE(L::ValidFolderName("Shooters"));
  TEST_ASSERT_TRUE(L::ValidFolderName("Caf\xc3\xa9 \xf0\x9f\x8e\xae"));
  TEST_ASSERT_TRUE(L::ValidFolderName(std::string(40, 'x')));
  TEST_ASSERT_TRUE(!L::ValidFolderName(std::string(41, 'x')));
  TEST_ASSERT_TRUE(!L::ValidFolderName(""));
  TEST_ASSERT_TRUE(!L::ValidFolderName(" lead"));
  for (const char *bad : {"a;b", "a:b", "a|b", "a,b", "a'b", "a\"b", "a\\b", "a\nb", "a\x7f"})
    TEST_ASSERT_TRUE(!L::ValidFolderName(bad));
  TEST_ASSERT_TRUE(!L::ValidFolderName("bad\xc3"));       /* cut UTF-8 */
  TEST_ASSERT_TRUE(!L::ValidFolderName("\xc0\xaf"));      /* overlong */
  TEST_ASSERT_TRUE(!L::ValidFolderName("\xed\xa0\x80"));  /* surrogate */
  return 0;
}

int test_parse_round_trip() {
  const std::string text = slurp(tests_dir() + "/data/layout/full.json");
  TEST_ASSERT_TRUE(!text.empty());
  L::Data d;
  L::Report r;
  std::string error;
  TEST_ASSERT_TRUE(L::Parse(text, &d, &r, &error));
  TEST_ASSERT_EQ_INT(0, r.dropped);
  TEST_ASSERT_EQ_INT(2, int(d.folders.size()));
  EXPECT_STR("Shooters", d.folders[0].name);
  TEST_ASSERT_EQ_INT(1, d.folders[0].pos);
  TEST_ASSERT_TRUE(d.folders[0].alpha < 0);
  EXPECT_STR("Caf\xc3\xa9 \xf0\x9f\x8e\xae", d.folders[1].name);
  EXPECT_STR("media", d.folders[1].space);
  TEST_ASSERT_EQ_INT(-1, d.folders[1].pos);
  TEST_ASSERT_TRUE(d.folders[1].alpha == 0.25);
  TEST_ASSERT_EQ_INT(2, d.covers["PPSA01234"]["1x1"]);
  TEST_ASSERT_EQ_INT(0, d.covers["PPSA01234"]["2x3"]);
  TEST_ASSERT_EQ_INT(1, d.backgrounds["PPSA01234"]);
  EXPECT_STR("PPSA01234", d.order_game[0]);

  const std::string out = L::Serialize(d);
  TEST_ASSERT_TRUE(out.find("\"notes\"") == std::string::npos); /* unknown keys dropped */
  TEST_ASSERT_TRUE(out.back() == '\n');
  L::Data again;
  TEST_ASSERT_TRUE(L::Parse(out, &again, &r, &error));
  EXPECT_STR(out, L::Serialize(again));

  /* empty layout */
  TEST_ASSERT_TRUE(L::Parse("{\"format\":1}", &d, nullptr, &error));
  TEST_ASSERT_TRUE(d.folders.empty() && d.covers.empty() && d.order_game.empty());
  /* only bad JSON, size and format fail */
  TEST_ASSERT_TRUE(!L::Parse("{\"format\":2}", &d, nullptr, &error));
  TEST_ASSERT_TRUE(error.compare(0, 7, "format:") == 0);
  TEST_ASSERT_TRUE(!L::Parse("{}", &d, nullptr, &error));
  TEST_ASSERT_TRUE(!L::Parse("{\"format\":1.5}", &d, nullptr, &error));
  TEST_ASSERT_TRUE(!L::Parse("[1]", &d, nullptr, &error));
  TEST_ASSERT_TRUE(!L::Parse("{\"format\":1", &d, nullptr, &error));
  TEST_ASSERT_TRUE(!L::Parse("{\"format\":1} x", &d, nullptr, &error));
  std::string big = "{\"format\":1,\"x\":\"" + std::string(L::kMaxFile, 'a') + "\"}";
  TEST_ASSERT_TRUE(!L::Parse(big, &d, nullptr, &error));
  return 0;
}

int test_parse_drops() {
  const char *text = R"({"format":1,
    "folders":[
      {"name":"A","titles":["PPSA00001","PPSA00001","bad","PPSA00002"]},
      {"name":"A","titles":[]},
      {"name":"B;","titles":[]},
      {"name":"C","space":"tv"},
      {"name":"D","pos":101},
      {"name":"E","pos":1.5},
      {"name":"F","icon":"../x.png"},
      {"name":"G","color":"red"},
      {"name":"H","alpha":2},
      {"name":"I","titles":["PPSA00002","PPSA00003"]},
      7
    ],
    "default_icon":"x.jpg",
    "order":{"game":["PPSA00001","PPSA00001","nope"],"media":"x"},
    "covers":{"PPSA00001":{"1x1":1,"16x9":2,"2x3":1000,"logo":-1,"92x43":3},"nope":{"1x1":1},"PPSA00002":5},
    "backgrounds":{"PPSA00001":1,"PPSA00002":1000,"x":1}
  })";
  L::Data d;
  L::Report r;
  std::string error;
  TEST_ASSERT_TRUE(L::Parse(text, &d, &r, &error));
  TEST_ASSERT_EQ_INT(2, int(d.folders.size()));
  EXPECT_STR("A", d.folders[0].name);
  TEST_ASSERT_EQ_INT(2, int(d.folders[0].titles.size()));
  EXPECT_STR("I", d.folders[1].name);
  TEST_ASSERT_EQ_INT(1, int(d.folders[1].titles.size())); /* PPSA00002 stays in A (first wins) */
  EXPECT_STR("PPSA00003", d.folders[1].titles[0]);
  TEST_ASSERT_TRUE(has_note(r, "folders[0].titles[1]: PPSA00001 is listed twice"));
  TEST_ASSERT_TRUE(has_note(r, "folders[9].titles[0]: PPSA00002 is already in another folder"));
  TEST_ASSERT_TRUE(has_note(r, "folders[1].name"));
  TEST_ASSERT_TRUE(has_note(r, "folders[4].pos"));
  TEST_ASSERT_TRUE(has_note(r, "folders[10]: not an object"));
  TEST_ASSERT_TRUE(d.default_icon.empty());
  TEST_ASSERT_EQ_INT(1, int(d.order_game.size()));
  TEST_ASSERT_TRUE(d.order_media.empty());
  TEST_ASSERT_EQ_INT(1, int(d.covers.size()));
  TEST_ASSERT_EQ_INT(2, int(d.covers["PPSA00001"].size())); /* 1x1 and 92x43 */
  TEST_ASSERT_EQ_INT(3, d.covers["PPSA00001"]["92x43"]);
  TEST_ASSERT_EQ_INT(1, int(d.backgrounds.size()));
  /* 3 titles + 9 folders + default icon + 2 order + media + 3 fmts + 2 covers + 2 bgs */
  TEST_ASSERT_EQ_INT(23, r.dropped);
  /* the PUT's strict rule reads the first note as path: reason */
  const std::string &first = r.notes[0];
  TEST_ASSERT_TRUE(first.find(": ") != std::string::npos);

  /* limits: 64 folders, 256 titles per folder, 512 per order list */
  std::string many = "{\"format\":1,\"folders\":[";
  for (int i = 0; i < 65; ++i)
    many += std::string(i ? "," : "") + "{\"name\":\"F" + std::to_string(i) + "\"}";
  many += "],\"order\":{\"game\":[";
  for (int i = 0; i < 513; ++i) {
    char id[16];
    std::snprintf(id, sizeof(id), "PPSA%05d", i);
    many += std::string(i ? "," : "") + "\"" + id + "\"";
  }
  many += "]}}";
  r = L::Report();
  TEST_ASSERT_TRUE(L::Parse(many, &d, &r, &error));
  TEST_ASSERT_EQ_INT(64, int(d.folders.size()));
  TEST_ASSERT_EQ_INT(512, int(d.order_game.size()));
  TEST_ASSERT_EQ_INT(2, r.dropped);
  return 0;
}

int test_from_zhi() {
  L::Data d;
  L::Report r;
  d.order_game = {"PPSA00009"}; /* kept: Zhi has no order */
  L::FromZhi("Shooters|shoot.png|2|game|#24345a|0.5: PPSA01234, cusa00001; "
             "Clips||||: PPSA05555; Mosaic|zt_folder_ab12.png|250|media: PPSA07777, PPSA01234; "
             "Dup|x.png: PPSA08888, BAD1; Dup: PPSA09999; |x: PPSA06666; no colon here; "
             "'Quoted': PPSA04444",
             "zt_folder_def.png",
             "PPSA01234:2; PPSA01234/2x3:3; CUSA00001/logo:1; PPSA05555/16x9:4; junk; PPSA00001:1000",
             "PPSA01234:1; CUSA00001/16x9:0; PPSA01234/1x1:2", &d, &r);
  TEST_ASSERT_EQ_INT(5, int(d.folders.size()));
  const L::Folder &a = d.folders[0];
  EXPECT_STR("Shooters", a.name);
  EXPECT_STR("shoot.png", a.icon);
  TEST_ASSERT_EQ_INT(2, a.pos);
  EXPECT_STR("#24345a", a.color);
  TEST_ASSERT_TRUE(a.alpha == 0.5);
  TEST_ASSERT_EQ_INT(2, int(a.titles.size()));
  EXPECT_STR("CUSA00001", a.titles[1]); /* upper-cased */
  TEST_ASSERT_EQ_INT(-1, d.folders[1].pos);
  EXPECT_STR("game", d.folders[1].space);
  TEST_ASSERT_TRUE(d.folders[1].alpha < 0);
  EXPECT_STR("media", d.folders[2].space);
  TEST_ASSERT_EQ_INT(100, d.folders[2].pos);
  TEST_ASSERT_TRUE(d.folders[2].icon.empty()); /* Zhi's mosaic: ours is made by the editor */
  TEST_ASSERT_EQ_INT(1, int(d.folders[2].titles.size()));
  EXPECT_STR("Dup", d.folders[3].name);
  TEST_ASSERT_EQ_INT(1, int(d.folders[3].titles.size()));
  EXPECT_STR("Quoted", d.folders[4].name);
  TEST_ASSERT_TRUE(d.default_icon.empty());
  TEST_ASSERT_EQ_INT(2, d.covers["PPSA01234"]["1x1"]);
  TEST_ASSERT_EQ_INT(3, d.covers["PPSA01234"]["2x3"]); /* ID/2x3 wins over ID:n */
  TEST_ASSERT_EQ_INT(1, d.covers["CUSA00001"]["logo"]);
  TEST_ASSERT_TRUE(!d.covers.count("PPSA05555") && !d.covers.count("PPSA00001"));
  TEST_ASSERT_EQ_INT(1, d.backgrounds["PPSA01234"]);
  TEST_ASSERT_EQ_INT(0, d.backgrounds["CUSA00001"]);
  TEST_ASSERT_EQ_INT(2, int(d.backgrounds.size()));
  TEST_ASSERT_EQ_INT(1, int(d.order_game.size()));
  /* PPSA01234 in a second folder, BAD1, the second Dup, 16x9 tile, junk, 1000, bg 1x1 */
  TEST_ASSERT_EQ_INT(7, r.dropped);
  TEST_ASSERT_TRUE(has_note(r, "folder Mosaic: PPSA01234 is already in another folder"));

  /* the result passes the file rules unchanged */
  L::Data again;
  L::Report r2;
  std::string error;
  TEST_ASSERT_TRUE(L::Parse(L::Serialize(d), &again, &r2, &error));
  TEST_ASSERT_EQ_INT(0, r2.dropped);
  EXPECT_STR(L::Serialize(d), L::Serialize(again));

  /* names Zhi's text can still carry: control characters, too long */
  L::FromZhi(std::string("A\tB: PPSA00001; ") + std::string(60, 'n') + ": PPSA00002", "", "", "", &d, &r);
  TEST_ASSERT_EQ_INT(2, int(d.folders.size()));
  EXPECT_STR("A B", d.folders[0].name);
  TEST_ASSERT_EQ_INT(40, int(d.folders[1].name.size()));
  TEST_ASSERT_TRUE(d.covers.empty() && d.backgrounds.empty());
  return 0;
}

int test_folder_edits() {
  L::Data d;
  TEST_ASSERT_TRUE(L::NewFolder(&d, "Shooters", "game", "PPSA00001"));
  TEST_ASSERT_TRUE(L::NewFolder(&d, "Empty", "media", ""));
  TEST_ASSERT_TRUE(!L::NewFolder(&d, "Shooters", "game", ""));  /* taken */
  TEST_ASSERT_TRUE(!L::NewFolder(&d, "Bad;", "game", ""));
  TEST_ASSERT_TRUE(!L::NewFolder(&d, "X", "tv", ""));
  TEST_ASSERT_TRUE(!L::NewFolder(&d, "X", "game", "nope"));
  TEST_ASSERT_TRUE(L::NewFolder(&d, "Racing", "game", "PPSA00001")); /* moves it */
  TEST_ASSERT_TRUE(d.folders[0].titles.empty());
  EXPECT_STR("PPSA00001", d.folders[2].titles[0]);
  TEST_ASSERT_TRUE(L::AddToFolder(&d, "Shooters", "PPSA00001"));
  TEST_ASSERT_TRUE(d.folders[2].titles.empty() && d.folders[0].titles.size() == 1);
  TEST_ASSERT_TRUE(L::AddToFolder(&d, "Shooters", "PPSA00001")); /* already there */
  TEST_ASSERT_EQ_INT(1, int(d.folders[0].titles.size()));
  TEST_ASSERT_TRUE(!L::AddToFolder(&d, "Nope", "PPSA00002"));
  TEST_ASSERT_TRUE(!L::AddToFolder(&d, "Shooters", "AKFLD0001")); /* folder ids never go in */
  TEST_ASSERT_TRUE(L::RenameFolder(&d, "Shooters", "Shoot"));
  TEST_ASSERT_TRUE(L::RenameFolder(&d, "Shoot", "Shoot"));
  TEST_ASSERT_TRUE(!L::RenameFolder(&d, "Shoot", "Racing"));
  TEST_ASSERT_TRUE(!L::RenameFolder(&d, "Shoot", "a|b"));
  TEST_ASSERT_TRUE(!L::RenameFolder(&d, "Gone", "New"));
  TEST_ASSERT_TRUE(L::RemoveFromFolders(&d, "PPSA00001"));
  TEST_ASSERT_TRUE(!L::RemoveFromFolders(&d, "PPSA00001"));
  TEST_ASSERT_TRUE(L::DeleteFolder(&d, "Empty"));
  TEST_ASSERT_TRUE(!L::DeleteFolder(&d, "Empty"));
  TEST_ASSERT_EQ_INT(2, int(d.folders.size()));
  for (int i = 0; i < 62; ++i)
    TEST_ASSERT_TRUE(L::NewFolder(&d, "F" + std::to_string(i), "game", ""));
  TEST_ASSERT_TRUE(!L::NewFolder(&d, "One more", "game", ""));
  for (int i = 0; i < 256; ++i) {
    char id[16];
    std::snprintf(id, sizeof(id), "PPSA%05d", i);
    TEST_ASSERT_TRUE(L::AddToFolder(&d, "Racing", id));
  }
  TEST_ASSERT_TRUE(!L::AddToFolder(&d, "Racing", "CUSA00001"));
  /* every edit keeps the file rules */
  L::Report r;
  std::string error;
  TEST_ASSERT_TRUE(L::Parse(L::Serialize(d), nullptr, &r, &error));
  TEST_ASSERT_EQ_INT(0, r.dropped);
  return 0;
}

int test_js() {
  L::Data d;
  EXPECT_STR("{folders:[],defaultIcon:'',order:{game:[],media:[]},covers:{},backgrounds:{}}", L::Js(d));
  TEST_ASSERT_TRUE(L::NewFolder(&d, "Caf\xc3\xa9 \xf0\x9f\x8e\xae</script>", "game", "PPSA00001"));
  d.folders[0].alpha = 0.5;
  d.folders[0].pos = 3;
  d.covers["PPSA00001"]["1x1"] = 2;
  d.backgrounds["PPSA00001"] = 0;
  d.order_media = {"PPSA00002"};
  const std::string js = L::Js(d);
  for (const unsigned char c : js)
    TEST_ASSERT_TRUE(c >= 0x20 && c < 0x7f);
  TEST_ASSERT_TRUE(js.find("</") == std::string::npos);
  TEST_ASSERT_TRUE(js.find("name:'Caf\\u00e9 \\ud83c\\udfae\\u003c/script\\u003e'") != std::string::npos);
  TEST_ASSERT_TRUE(js.find(",pos:3,") != std::string::npos);
  TEST_ASSERT_TRUE(js.find(",alpha:0.5,") != std::string::npos);
  TEST_ASSERT_TRUE(js.find("covers:{'PPSA00001':{'1x1':2}}") != std::string::npos);
  TEST_ASSERT_TRUE(js.find("backgrounds:{'PPSA00001':0}") != std::string::npos);
  TEST_ASSERT_TRUE(js.find("media:['PPSA00002']") != std::string::npos);
  return 0;
}

int test_files() {
  const std::string base = temp_dir();
  TEST_ASSERT_TRUE(!base.empty());
  const std::string root = base + "/themes";
  L::Data d;
  L::Report r;
  std::string error;
  /* missing = empty, no ETag */
  TEST_ASSERT_TRUE(L::Read(root, &d, &r, &error));
  TEST_ASSERT_TRUE(d.folders.empty());
  EXPECT_STR("", L::ETag(root));
  TEST_ASSERT_TRUE(!L::Write(root, "other", d, &error));
  TEST_ASSERT_TRUE(L::NewFolder(&d, "One", "game", "PPSA00001"));
  TEST_ASSERT_TRUE(L::Write(root, "util", d, &error));
  const std::string first = L::ETag(root);
  TEST_ASSERT_TRUE(first.size() > 4 && first.front() == '"' && first.back() == '"');
  struct stat st {};
  TEST_ASSERT_TRUE(stat((root + "/.tmp/util").c_str(), &st) == 0);
  TEST_ASSERT_TRUE(stat((root + "/.backup/layout.json").c_str(), &st) != 0); /* nothing before */
  L::Data back;
  TEST_ASSERT_TRUE(L::Read(root, &back, &r, &error));
  EXPECT_STR("One", back.folders[0].name);
  TEST_ASSERT_TRUE(L::RenameFolder(&d, "One", "Two"));
  TEST_ASSERT_TRUE(L::Write(root, "shellui", d, &error));
  TEST_ASSERT_TRUE(stat((root + "/.tmp/shellui").c_str(), &st) == 0);
  TEST_ASSERT_TRUE(L::ETag(root) != first); /* same size and second: the inode differs */
  TEST_ASSERT_TRUE(slurp(root + "/.backup/layout.json").find("\"One\"") != std::string::npos);
  TEST_ASSERT_TRUE(slurp(root + "/layout.json").find("\"Two\"") != std::string::npos);
  /* a newer format is left alone */
  spit(root + "/layout.json", "{\"format\":2}");
  TEST_ASSERT_TRUE(!L::Read(root, &d, &r, &error));
  TEST_ASSERT_TRUE(error.compare(0, 7, "format:") == 0);
  /* a link is not followed */
  unlink((root + "/layout.json").c_str());
  spit(base + "/elsewhere.json", "{\"format\":1}");
  TEST_ASSERT_TRUE(symlink((base + "/elsewhere.json").c_str(), (root + "/layout.json").c_str()) == 0);
  TEST_ASSERT_TRUE(!L::Read(root, &d, &r, &error));
  EXPECT_STR("", L::ETag(root));

  /* the covers library */
  const std::string covers = base + "/covers";
  TEST_ASSERT_TRUE(L::CoverFiles(base).empty());
  mkdir_tree((covers + "/folders").c_str());
  for (const char *name : {"PPSA00001_1x1_2.png", "PPSA00001_1x1_10.png", "PPSA00001_16x9_1.mp4",
                           "notes.txt", ".upload-PPSA00001_1x1_3.png.part", "ppsa00001_1x1_1.png"})
    spit(covers + "/" + name, "x");
  TEST_ASSERT_TRUE(symlink((base + "/elsewhere.json").c_str(), (covers + "/PPSA00001_2x3_1.png").c_str()) == 0);
  const std::vector<std::string> files = L::CoverFiles(base);
  TEST_ASSERT_EQ_INT(3, int(files.size()));
  EXPECT_STR("PPSA00001_16x9_1.mp4", files[0]);
  EXPECT_STR("PPSA00001_1x1_10.png", files[1]);
  /* next picture number (Zhi's kNext: highest + 1) */
  TEST_ASSERT_EQ_INT(11, th::next_cover_n(files, "PPSA00001", "1x1"));
  TEST_ASSERT_EQ_INT(2, th::next_cover_n(files, "PPSA00001", "16x9"));
  TEST_ASSERT_EQ_INT(1, th::next_cover_n(files, "PPSA00001", "2x3"));
  TEST_ASSERT_EQ_INT(0, th::next_cover_n({"PPSA00001_1x1_999.png"}, "PPSA00001", "1x1"));
  rmtree(base.c_str());
  return 0;
}

int test_api_rules() {
  /* If-Match */
  TEST_ASSERT_TRUE(th::if_match_ok("", ""));
  TEST_ASSERT_TRUE(th::if_match_ok("*", ""));
  TEST_ASSERT_TRUE(!th::if_match_ok("\"1-2-3\"", ""));     /* the file went away */
  TEST_ASSERT_TRUE(th::if_match_ok("\"1-2-3\"", "\"1-2-3\""));
  TEST_ASSERT_TRUE(!th::if_match_ok("\"1-2-4\"", "\"1-2-3\""));
  TEST_ASSERT_TRUE(!th::if_match_ok("", "\"1-2-3\""));     /* someone made it meanwhile */
  TEST_ASSERT_TRUE(!th::if_match_ok("*", "\"1-2-3\""));

  /* caps per kind */
  TEST_ASSERT_EQ_U64(16 * th::kMiB, th::cover_cap("PPSA00001_1x1_1.png", false));
  TEST_ASSERT_EQ_U64(16 * th::kMiB, th::cover_cap("PPSA00001_1x1_1.jpeg", false));
  TEST_ASSERT_EQ_U64(256 * th::kMiB, th::cover_cap("PPSA00001_16x9_1.mp4", false));
  TEST_ASSERT_EQ_U64(0, th::cover_cap("PPSA00001_logo_1.mp4", false));
  TEST_ASSERT_EQ_U64(0, th::cover_cap("mosaic_1.png", false));
  TEST_ASSERT_EQ_U64(4 * th::kMiB, th::cover_cap("mosaic_1.png", true));
  TEST_ASSERT_EQ_U64(0, th::cover_cap("mosaic_1.jpg", true));
  TEST_ASSERT_TRUE(th::avatar_name_ok("me.gif") && th::avatar_name_ok("Me_2.JPEG"));
  TEST_ASSERT_TRUE(!th::avatar_name_ok("me.webp") && !th::avatar_name_ok("../me.png") &&
                   !th::avatar_name_ok("cache"));

  /* magic of the uploads (the routes use media_rules::head_check by extension) */
  const uint8_t png[] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 0};
  const uint8_t jpg[] = {0xff, 0xd8, 0xff, 0xe0, 0, 0, 0, 0, 0, 0, 0, 0};
  const uint8_t mp4[] = {0, 0, 0, 0x20, 'f', 't', 'y', 'p', 'i', 's', 'o', 'm'};
  const uint8_t gif[] = {'G', 'I', 'F', '8', '9', 'a', 0, 0, 0, 0, 0, 0};
  const uint8_t webp[] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P'};
  const uint8_t html[] = {'<', 'h', 't', 'm', 'l', '>', 0, 0, 0, 0, 0, 0};
  TEST_ASSERT_TRUE(web::media_rules::head_check(".png")(png, 12) && !web::media_rules::head_check(".png")(jpg, 12));
  TEST_ASSERT_TRUE(web::media_rules::head_check(".jpg")(jpg, 12) && !web::media_rules::head_check(".jpeg")(html, 12));
  TEST_ASSERT_TRUE(web::media_rules::head_check(".mp4")(mp4, 12) && !web::media_rules::head_check(".mp4")(png, 12));
  TEST_ASSERT_TRUE(web::media_rules::head_check(".gif")(gif, 12));
  /* a fetched cover takes the type its bytes are */
  EXPECT_STR(".png", th::fetched_ext(png, 12, false));
  EXPECT_STR(".jpg", th::fetched_ext(jpg, 12, false));
  EXPECT_STR("", th::fetched_ext(mp4, 12, false));
  EXPECT_STR(".mp4", th::fetched_ext(mp4, 12, true));
  EXPECT_STR("convert", th::fetched_ext(gif, 12, false));
  EXPECT_STR("convert", th::fetched_ext(webp, 12, false));
  EXPECT_STR("", th::fetched_ext(html, 12, true));

  /* what a covers fetch may take */
  EXPECT_STR(".png", th::cover_fetch_ext("https://cdn2.steamgriddb.com/grid/abc.png", "1x1"));
  EXPECT_STR(".jpg", th::cover_fetch_ext("https://cdn2.steamgriddb.com/hero/abc.JPG", "16x9"));
  EXPECT_STR("convert", th::cover_fetch_ext("https://cdn2.steamgriddb.com/grid/abc.webp", "1x1"));
  EXPECT_STR("convert", th::cover_fetch_ext("https://cdn2.steamgriddb.com/grid/abc.gif", "2x3"));
  EXPECT_STR(".mp4", th::cover_fetch_ext("https://motionbgs.com/dl/hd/1234/", "16x9"));
  EXPECT_STR("", th::cover_fetch_ext("https://motionbgs.com/dl/hd/1234/", "1x1"));
  EXPECT_STR("", th::cover_fetch_ext("https://cdn2.steamgriddb.com.evil.io/a.png", "1x1"));
  EXPECT_STR("", th::cover_fetch_ext("http://cdn2.steamgriddb.com/a.png", "1x1"));
  EXPECT_STR("", th::cover_fetch_ext("https://cdn2.steamgriddb.com/../a.png", "1x1"));
  EXPECT_STR("", th::cover_fetch_ext("https://www.steamgriddb.com/api/v2/a.png", "1x1"));

  /* SteamGridDB address per format */
  EXPECT_STR("https://www.steamgriddb.com/api/v2/grids/game/42?dimensions=512x512,1024x1024&nsfw=false"
             "&humor=any&types=static&mimes=image/png,image/jpeg",
             th::sgdb_grid_url("42", "1x1", "", false));
  EXPECT_STR("https://www.steamgriddb.com/api/v2/grids/game/42?dimensions=600x900,342x482,660x930&nsfw=false"
             "&humor=any&types=animated&page=2",
             th::sgdb_grid_url("42", "2x3", "2", true));
  EXPECT_STR("https://www.steamgriddb.com/api/v2/grids/game/7?dimensions=460x215,920x430&nsfw=false"
             "&humor=any&types=static&mimes=image/png,image/jpeg",
             th::sgdb_grid_url("7", "92x43", "", false));
  EXPECT_STR("https://www.steamgriddb.com/api/v2/heroes/game/7?nsfw=false&humor=any&types=static"
             "&mimes=image/png,image/jpeg",
             th::sgdb_grid_url("7", "16x9", "", false));
  EXPECT_STR("https://www.steamgriddb.com/api/v2/logos/game/7?nsfw=false&humor=any&types=static&mimes=image/png",
             th::sgdb_grid_url("7", "logo", "", false));
  EXPECT_STR("", th::sgdb_grid_url("7", "4x3", "", false));
  TEST_ASSERT_TRUE(th::site_of(th::sgdb_grid_url("7", "logo", "1", true)) == th::Site::SgdbApi);
  return 0;
}

int test_import_layout() {
  const std::string base = temp_dir();
  TEST_ASSERT_TRUE(!base.empty());
  const std::string data = base + "/AniketosHEN";
  const std::string root = data + "/themes";
  const std::string zhi = tests_dir() + "/data/layout/zhi_tree";
  AkThemes::Store::ImportReport report = AkThemes::Store::ImportZhiThemes(root, data, zhi);
  TEST_ASSERT_EQ_INT(2, report.themes);
  L::Data d;
  L::Report r;
  std::string error;
  TEST_ASSERT_TRUE(L::Read(root, &d, &r, &error));
  TEST_ASSERT_EQ_INT(0, r.dropped);
  TEST_ASSERT_EQ_INT(4, int(d.folders.size())); /* from the active theme Shelf, not Other */
  EXPECT_STR("Shooters", d.folders[0].name);
  EXPECT_STR("shoot.png", d.folders[0].icon);
  TEST_ASSERT_TRUE(d.folders[3].icon.empty()); /* nothere.png: not in Assets/folders */
  EXPECT_STR("default.png", d.default_icon);
  TEST_ASSERT_EQ_INT(3, d.covers["PPSA01234"]["2x3"]);
  TEST_ASSERT_EQ_INT(1, d.backgrounds["PPSA01234"]);
  EXPECT_STR("PNGSHOOT", slurp(data + "/covers/folders/shoot.png"));
  EXPECT_STR("PNGDEFAULT", slurp(data + "/covers/folders/default.png"));
  struct stat st {};
  TEST_ASSERT_TRUE(stat((data + "/covers/folders/zt_folder_ab12.png").c_str(), &st) != 0);
  const std::vector<std::string> files = L::CoverFiles(data);
  TEST_ASSERT_EQ_INT(4, int(files.size()));
  EXPECT_STR("PNG2", slurp(data + "/covers/PPSA01234_1x1_2.png"));
  EXPECT_STR("JPG", slurp(data + "/covers/PPSA01234_16x9_1.jpg"));
  TEST_ASSERT_TRUE(stat((data + "/covers/PPSA01234_logo_1.mp4").c_str(), &st) != 0);
  bool noted = false;
  for (const std::string &n : report.notes)
    noted |= n.find("layout: folder icon nothere.png") != std::string::npos;
  TEST_ASSERT_TRUE(noted);

  /* again: our layout and pictures are kept */
  TEST_ASSERT_TRUE(L::RenameFolder(&d, "Shooters", "Mine"));
  TEST_ASSERT_TRUE(L::Write(root, "util", d, &error));
  spit(data + "/covers/PPSA01234_1x1_2.png", "MINE");
  report = AkThemes::Store::ImportZhiThemes(root, data, zhi);
  TEST_ASSERT_TRUE(L::Read(root, &d, &r, &error));
  EXPECT_STR("Mine", d.folders[0].name);
  EXPECT_STR("MINE", slurp(data + "/covers/PPSA01234_1x1_2.png"));
  rmtree(base.c_str());
  return 0;
}

/* Themes r4: GET /themes/preview/file serves only pictures Home reported */
int test_preview_file_rules() {
  namespace pv = th::preview;
  /* sign-in: the route's guard answers 401 without a session (PIN set) */
  web::Request req;
  req.method = web::Method::Get;
  req.headers["host"] = "192.168.0.5:5055";
  const char *code = "";
  TEST_ASSERT_EQ_INT(401, web::check_guards(req, pv::kFileGuards, true, &code));
  req.authed = true;
  TEST_ASSERT_EQ_INT(0, web::check_guards(req, pv::kFileGuards, true, &code));

  /* paths */
  TEST_ASSERT_TRUE(pv::valid_path("/user/appmeta/PPSA01234/icon0.png"));
  for (const char *bad : {"", "/", "rel/x.png", "/a/../b.png", "/a/./b.png", "/a//b.png",
                          "/a/b/..", "/a\nb"})
    TEST_ASSERT_TRUE(!pv::valid_path(bad));
  TEST_ASSERT_TRUE(!pv::valid_path("/" + std::string(600, 'a')));

  /* what counts as reported: icon, bg and stock_bg of the row data */
  cJSON *layout = cJSON_Parse(
      "{\"tiles\":{\"space\":\"game\",\"stock_bg\":\"/system_ex/vsh_asset/bg_hub_default.dds\","
      "\"spaces\":{\"game\":{\"focus\":\"PPSA01234\",\"items\":[{\"id\":\"PPSA01234\","
      "\"icon\":\"/user/appmeta/PPSA01234/icon0.png\",\"bg\":\"/user/appmeta/PPSA01234/pic0.png\"},"
      "{\"id\":\"NPXS40071\",\"icon\":\"\",\"bg\":\"\"}]},\"media\":{\"items\":[]}}}}");
  const std::vector<std::string> paths = pv::reported_paths(layout);
  cJSON_Delete(layout);
  TEST_ASSERT_EQ_INT(3, int(paths.size()));
  EXPECT_STR("/system_ex/vsh_asset/bg_hub_default.dds", paths[0]);
  EXPECT_STR("/user/appmeta/PPSA01234/pic0.png", paths[2]);
  TEST_ASSERT_EQ_INT(0, int(pv::reported_paths(nullptr).size()));

  /* signatures */
  const auto type = [](const std::string &b) {
    const char *t = pv::picture_type(reinterpret_cast<const unsigned char *>(b.data()), b.size());
    return std::string(t ? t : "");
  };
  EXPECT_STR("image/png", type(std::string("\x89PNG\r\n\x1a\nxx", 10)));
  EXPECT_STR("image/jpeg", type("\xff\xd8\xff\xe0"));
  EXPECT_STR("image/gif", type("GIF89a.."));
  EXPECT_STR("image/webp", type(std::string("RIFF\x10\0\0\0WEBPVP8 ", 16)));
  EXPECT_STR("image/vnd-ms.dds", type("DDS |..."));
  EXPECT_STR("", type("<svg onload=x>"));
  EXPECT_STR("", type("[settings]"));

  /* files: a picture folder, a link out of it, a text file, a big one */
  const std::string base = temp_dir();
  TEST_ASSERT_TRUE(!base.empty());
  const std::string pics = base + "/pics", out = base + "/secret";
  TEST_ASSERT_TRUE(mkdir(pics.c_str(), 0755) == 0 && mkdir(out.c_str(), 0755) == 0);
  spit(pics + "/ok.png", std::string("\x89PNG\r\n\x1a\nDATA", 12));
  spit(pics + "/note.png", "[settings]\npin=1234\n");
  spit(pics + "/bg.dds.zst", std::string("\x28\xb5\x2f\xfd\x20\x04", 6));
  spit(pics + "/big.png", std::string("\x89PNG\r\n\x1a\n", 8) + std::string(100, 'x'));
  spit(out + "/real.png", std::string("\x89PNG\r\n\x1a\nSECRET", 14));
  TEST_ASSERT_TRUE(symlink((out + "/real.png").c_str(), (pics + "/link.png").c_str()) == 0);
  TEST_ASSERT_TRUE(symlink(out.c_str(), (pics + "/dir").c_str()) == 0);
  const std::vector<std::string> roots = {pics};
  pv::Picture pic;
  TEST_ASSERT_TRUE(pv::open_picture(pics + "/ok.png", roots, 64, &pic) == pv::Refusal::None);
  EXPECT_STR("image/png", pic.type);
  TEST_ASSERT_EQ_INT(12, int(pic.size));
  TEST_ASSERT_TRUE(pic.fd >= 0);
  close(pic.fd);
  pv::Picture packed;
  TEST_ASSERT_TRUE(pv::open_picture(pics + "/bg.dds.zst", roots, 64, &packed) == pv::Refusal::None);
  EXPECT_STR(pv::kZstdFrame, packed.type);
  close(packed.fd);
  pv::Picture none;
  TEST_ASSERT_TRUE(pv::open_picture(pics + "/link.png", roots, 64, &none) == pv::Refusal::Outside);
  TEST_ASSERT_TRUE(pv::open_picture(pics + "/dir/real.png", roots, 64, &none) == pv::Refusal::Outside);
  TEST_ASSERT_TRUE(pv::open_picture(out + "/real.png", roots, 64, &none) == pv::Refusal::Outside);
  TEST_ASSERT_TRUE(pv::open_picture(pics + "/note.png", roots, 64, &none) == pv::Refusal::BadType);
  TEST_ASSERT_TRUE(pv::open_picture(pics, roots, 64, &none) == pv::Refusal::Outside);
  TEST_ASSERT_TRUE(pv::open_picture(pics + "/big.png", roots, 64, &none) == pv::Refusal::TooLarge);
  TEST_ASSERT_TRUE(pv::open_picture(pics + "/gone.png", roots, 64, &none) == pv::Refusal::NotFound);
  TEST_ASSERT_TRUE(pv::open_picture(pics + "/../secret/real.png", roots, 64, &none) ==
                   pv::Refusal::BadPath);
  TEST_ASSERT_TRUE(none.fd < 0);
  rmtree(base.c_str());
  return 0;
}

} // namespace

extern "C" int test_themes_layout_suite(void) {
  int failures = 0;
  failures += onion_test_run("themes layout name rules", test_name_rules);
  failures += onion_test_run("themes layout parse round trip", test_parse_round_trip);
  failures += onion_test_run("themes layout parse drops", test_parse_drops);
  failures += onion_test_run("themes layout from zhi", test_from_zhi);
  failures += onion_test_run("themes layout folder edits", test_folder_edits);
  failures += onion_test_run("themes layout js", test_js);
  failures += onion_test_run("themes layout files", test_files);
  failures += onion_test_run("themes layout api rules", test_api_rules);
  failures += onion_test_run("themes layout zhithemes import", test_import_layout);
  failures += onion_test_run("themes preview file rules", test_preview_file_rules);
  return failures;
}
