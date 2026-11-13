/* Host tests for the console icon rules (remote_sysicons.hpp). */
#include "test_harness.h"

#include "remote_sysicons.hpp"

#include <cstring>
#include <string>
#include <vector>

namespace {

namespace rs = remote_sysicons;

const std::string kSvg = "<?xml version=\"1.0\"?><svg/>";
const std::string kPng("\x89PNG\r\n\x1a\nPNGDATA", 15);

void put32(std::vector<unsigned char> &b, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i)
    b[at + i] = static_cast<unsigned char>(v >> (8 * i));
}

struct Attr {
  const char *name;
  uint32_t type;
  int blob; /* type 8: index into the blobs, -1 = an offset past the data */
};
struct Node {
  const char *name, *element;
  std::vector<Attr> attrs;
};

/* An RCOF file as the console has them: header, node tree, names (node
   offset + NUL-ended name, 4-aligned), attribute/element names, data. The
   order of @words differs between firmwares, so it is a parameter. */
std::vector<unsigned char> rcof(const std::vector<const char *> &words,
                                const std::vector<Node> &nodes,
                                const std::vector<std::string> &blobs) {
  std::string word_table;
  const auto word = [&](const char *w) {
    const size_t at = word_table.find(std::string(w) + '\0');
    return uint32_t(at == 0 || (at != std::string::npos && word_table[at - 1] == '\0')
                        ? at
                        : std::string::npos);
  };
  for (const char *w : words)
    word_table += std::string(w) + '\0';
  std::vector<uint32_t> blob_at;
  uint32_t data_size = 0;
  for (const std::string &b : blobs) {
    blob_at.push_back(data_size);
    data_size += uint32_t((b.size() + 15) & ~size_t(15));
  }
  std::vector<unsigned char> tree;
  std::vector<uint32_t> node_at;
  for (const Node &n : nodes) {
    node_at.push_back(uint32_t(tree.size()));
    const size_t at = tree.size();
    tree.resize(at + 28 + 16 * n.attrs.size(), 0xff);
    put32(tree, at, word(n.element));
    put32(tree, at + 4, uint32_t(n.attrs.size()));
    for (size_t k = 0; k < n.attrs.size(); ++k) {
      const Attr &a = n.attrs[k];
      const size_t p = at + 28 + 16 * k;
      put32(tree, p, word(a.name));
      put32(tree, p + 4, a.type);
      const bool file = a.type == 8;
      put32(tree, p + 8, file ? (a.blob < 0 ? data_size : blob_at[a.blob]) : 0);
      put32(tree, p + 12, file ? (a.blob < 0 ? 16 : uint32_t(blobs[a.blob].size())) : 0);
    }
  }
  std::vector<unsigned char> names;
  for (size_t i = 0; i < nodes.size(); ++i) {
    const size_t at = names.size();
    names.resize(at + 4);
    put32(names, at, node_at[i]);
    names.insert(names.end(), nodes[i].name, nodes[i].name + std::strlen(nodes[i].name) + 1);
    names.resize((names.size() + 3) & ~size_t(3));
  }
  std::vector<unsigned char> b(rs::kHeaderSize, 0);
  std::memcpy(b.data(), "RCOF\x10\x01\x00\x00", 8);
  const auto table = [&](size_t slot, const void *p, size_t n) {
    put32(b, slot, uint32_t(b.size()));
    put32(b, slot + 4, uint32_t(n));
    b.insert(b.end(), static_cast<const unsigned char *>(p),
             static_cast<const unsigned char *>(p) + n);
    b.resize((b.size() + 15) & ~size_t(15));
  };
  table(0x08, tree.data(), tree.size());
  table(0x10, names.data(), names.size());
  table(0x20, word_table.data(), word_table.size());
  put32(b, 0x48, uint32_t(b.size()));
  put32(b, 0x4C, data_size);
  for (size_t i = 0; i < blobs.size(); ++i) {
    b.insert(b.end(), blobs[i].begin(), blobs[i].end());
    b.resize((b.size() + 15) & ~size_t(15));
  }
  return b;
}

/* ReactNative.Components.CommonAssets.rco on an older firmware: iconid_*
   textures with one src. */
std::vector<unsigned char> older_common_assets() {
  return rcof({"resource", "version", "type", "normal", "id", "texturetable", "texture", "src",
               "texture/svg", "texture/png"},
              {{"iconid_controller_key_face_cross", "texture", {{"src", 8, 0}, {"type", 3, 0}, {"id", 9, 0}}},
               {"iconid_trophy_grade1_platinum", "texture", {{"src", 8, 1}, {"type", 3, 0}, {"id", 9, 0}}},
               {"iconid_broken", "texture", {{"src", 8, -1}, {"id", 9, 0}}},
               {"system_assets_crown_gold", "texture", {{"src", 8, 1}}}},
              {kSvg, kPng});
}

/* The 11.40 pair: PUI_UI3 has iconid_ and emoji_ textures (id, type, src,
   src_lv1, src_lv2) beside sounds; CommonAssets only system_assets_*. */
std::vector<unsigned char> ui3_1140() {
  return rcof({"resource", "id", "type", "normal", "version", "texturetable", "texture",
               "texture/png", "src", "src_4k", "texture/svg", "src_lv1", "src_lv2", "sounddata"},
              {{"iconid_controller_key_face_cross", "texture", {{"id", 9, 0}, {"type", 3, 0}, {"src", 8, 0}}},
               {"iconid_trophy_grade1_platinum", "texture",
                {{"id", 9, 0}, {"type", 3, 0}, {"src_lv1", 8, 2}, {"src", 8, 1}, {"src_lv2", 8, 2}}},
               {"emoji_controller_key_face_circle", "texture", {{"type", 3, 0}, {"id", 9, 0}, {"src", 8, 1}, {"src_4k", 8, 2}}},
               {"snd_cursor", "sounddata", {{"id", 9, 0}, {"src", 8, 2}, {"type", 3, 0}}}},
              {kSvg, kPng, std::string("VAGp....", 8)});
}
std::vector<unsigned char> common_1140() {
  return rcof({"resource", "id", "type", "normal", "version", "texturetable", "texture",
               "texture/png", "src"},
              {{"system_assets_challenge_bullet_bronze", "texture", {{"type", 3, 0}, {"id", 9, 0}, {"src", 8, 0}}},
               {"iconid_trophy_grade1_platinum", "texture", {{"src", 8, 0}}}},
              {kPng});
}

const char *type_of(const std::vector<std::vector<unsigned char>> &files, const rs::Span *s) {
  if (!s || s->file >= files.size() || s->offset + s->size > files[s->file].size())
    return "";
  const char *t = rs::image_type(&files[s->file][s->offset], s->size);
  return t ? t : "";
}

rs::Index index_of(const std::vector<std::vector<unsigned char>> &files) {
  rs::Index index;
  for (uint32_t i = 0; i < files.size(); ++i)
    rs::add_icons(files[i].data(), rs::tables_end(files[i].data(), files[i].size()),
                  files[i].size(), i, &index);
  return index;
}

int test_older_layout() {
  /* PUI_UI3 without these names (empty here), then CommonAssets */
  const std::vector<std::vector<unsigned char>> files = {{}, older_common_assets()};
  const rs::Index index = index_of(files);
  TEST_ASSERT_EQ_INT(3, (int)index.size());
  TEST_ASSERT_STREQ("image/svg+xml", type_of(files, rs::resolve(index, "controller_key_face_cross")));
  TEST_ASSERT_STREQ("image/png", type_of(files, rs::resolve(index, "trophy_platinum")));
  TEST_ASSERT_STREQ("image/png", type_of(files, rs::resolve(index, "trophy_grade1_platinum")));
  TEST_ASSERT_STREQ("image/png", type_of(files, rs::resolve(index, "crown_gold")));
  TEST_ASSERT_TRUE(rs::resolve(index, "broken") == nullptr); /* past the data */
  TEST_ASSERT_TRUE(rs::resolve(index, "trophy_gold") == nullptr);
  return 0;
}

int test_1140_layout() {
  const std::vector<std::vector<unsigned char>> files = {ui3_1140(), common_1140()};
  const rs::Index index = index_of(files);
  const rs::Span *cross = rs::resolve(index, "controller_key_face_cross");
  TEST_ASSERT_TRUE(cross && cross->file == 0);
  TEST_ASSERT_STREQ("image/svg+xml", type_of(files, cross));
  /* src wins over the bigger src_lv1/src_lv2; PUI_UI3 over CommonAssets */
  const rs::Span *plat = rs::resolve(index, "trophy_platinum");
  TEST_ASSERT_TRUE(plat && plat->file == 0 && plat->size == kPng.size());
  TEST_ASSERT_STREQ("image/png", type_of(files, plat));
  /* emoji_* when there is no iconid_* */
  TEST_ASSERT_STREQ("image/png", type_of(files, rs::resolve(index, "controller_key_face_circle")));
  TEST_ASSERT_STREQ("image/png", type_of(files, rs::resolve(index, "challenge_bullet_bronze")));
  TEST_ASSERT_TRUE(rs::resolve(index, "iconid_controller_key_face_cross") == cross);
  TEST_ASSERT_TRUE(rs::resolve(index, "snd_cursor") == nullptr); /* not a texture */
  /* a cut read, a lying file size, not an RCOF */
  const std::vector<unsigned char> &ui3 = files[0];
  const size_t end = rs::tables_end(ui3.data(), ui3.size());
  TEST_ASSERT_TRUE(end > rs::kHeaderSize && end < ui3.size());
  rs::Index cut;
  rs::add_icons(ui3.data(), end - 1, ui3.size(), 0, &cut);
  TEST_ASSERT_TRUE(cut.empty());
  rs::add_icons(ui3.data(), end, end + 4, 0, &cut);
  TEST_ASSERT_TRUE(cut.empty());
  std::vector<unsigned char> other = ui3;
  other[0] = 'X';
  TEST_ASSERT_EQ_INT(0, (int)rs::tables_end(other.data(), other.size()));
  TEST_ASSERT_EQ_INT(0, (int)rs::tables_end(ui3.data(), rs::kHeaderSize - 1));
  return 0;
}

int test_names_and_types() {
  TEST_ASSERT_TRUE(rs::valid_name("trophy_grade4_bronze"));
  TEST_ASSERT_TRUE(rs::valid_name("ps_now_locked@inverted"));
  TEST_ASSERT_TRUE(rs::valid_name("key_combine_L1_R1"));
  TEST_ASSERT_TRUE(rs::valid_name("3d_audio-x"));
  for (const char *bad : {"", "../font", "a/b", "a b", "a.png", "a\\b", "%2e"})
    TEST_ASSERT_TRUE(!rs::valid_name(bad));
  TEST_ASSERT_TRUE(!rs::valid_name(std::string(rs::kMaxName + 1, 'a')));
  TEST_ASSERT_TRUE(!rs::valid_name(std::string("a\0b", 3)));
  const unsigned char dds[] = "DDS |....";
  TEST_ASSERT_TRUE(rs::image_type(dds, sizeof(dds)) == nullptr);
  const unsigned char svg[] = "<svg width=\"64\">";
  TEST_ASSERT_STREQ("image/svg+xml", rs::image_type(svg, sizeof(svg) - 1));
  const unsigned char ttf[] = "\0\1\0\0\0\x0c\0\x80\0\x03\0\x40";
  TEST_ASSERT_TRUE(rs::is_font(ttf, 12));
  TEST_ASSERT_TRUE(rs::is_font(reinterpret_cast<const unsigned char *>("OTTO\0\x0c\0\x80\0\x03\0\x40"), 12));
  TEST_ASSERT_TRUE(!rs::is_font(reinterpret_cast<const unsigned char *>("wOF2\0\0\0\0\0\0\0\0"), 12));
  TEST_ASSERT_TRUE(!rs::is_font(ttf, 4));
  return 0;
}


/* ---- round 5: system fonts ---- */
void be16_put(std::vector<unsigned char> &b, uint32_t v) {
  b.push_back(static_cast<unsigned char>(v >> 8));
  b.push_back(static_cast<unsigned char>(v));
}
void be32_put(std::vector<unsigned char> &b, uint32_t v) {
  be16_put(b, v >> 16);
  be16_put(b, v & 0xffff);
}

/* a cmap: (3,1) format 4 with 'A'-'C' by delta and U+EFCE through the
   glyph array, U+EFAA mapped to glyph 0; (3,10) format 12 for U+1F600 */
std::vector<unsigned char> test_cmap() {
  std::vector<unsigned char> f4;
  /* segments: [0x41..0x43 delta], [0xEFAA..0xEFCE range], [0xFFFF] */
  const uint32_t segs = 3;
  be16_put(f4, 4);
  be16_put(f4, 0); /* length, unused */
  be16_put(f4, 0);
  be16_put(f4, segs * 2);
  be16_put(f4, 0);
  be16_put(f4, 0);
  be16_put(f4, 0);
  for (uint32_t e : {0x43u, 0xEFCEu, 0xFFFFu})
    be16_put(f4, e);
  be16_put(f4, 0); /* reserved */
  for (uint32_t st : {0x41u, 0xEFAAu, 0xFFFFu})
    be16_put(f4, st);
  for (uint32_t d : {(0x10000u - 0x40u) & 0xffff, 0u, 1u})
    be16_put(f4, d);
  /* idRangeOffset of segment 1: the glyph array right after the 3 offsets */
  be16_put(f4, 0);
  be16_put(f4, 4); /* from its own place: skip seg 1 and seg 2 offsets */
  be16_put(f4, 0);
  /* glyph array for 0xEFAA..0xEFCE: 0 for all but the last */
  for (uint32_t c = 0xEFAA; c <= 0xEFCE; ++c)
    be16_put(f4, c == 0xEFCE ? 77 : 0);
  std::vector<unsigned char> f12;
  be16_put(f12, 12);
  be16_put(f12, 0);
  be32_put(f12, 28);
  be32_put(f12, 0);
  be32_put(f12, 1);
  be32_put(f12, 0x1F600);
  be32_put(f12, 0x1F601);
  be32_put(f12, 500);
  std::vector<unsigned char> cmap;
  be16_put(cmap, 0);
  be16_put(cmap, 2);
  be16_put(cmap, 3);
  be16_put(cmap, 1);
  be32_put(cmap, 4 + 16);
  be16_put(cmap, 3);
  be16_put(cmap, 10);
  be32_put(cmap, static_cast<uint32_t>(4 + 16 + f4.size()));
  cmap.insert(cmap.end(), f4.begin(), f4.end());
  cmap.insert(cmap.end(), f12.begin(), f12.end());
  return cmap;
}

int test_system_fonts() {
  TEST_ASSERT_TRUE(rs::valid_font_name("SST-Roman.otf"));
  TEST_ASSERT_TRUE(rs::valid_font_name("PS4Icon.TTF"));
  TEST_ASSERT_TRUE(!rs::valid_font_name("../SST-Roman.otf"));
  TEST_ASSERT_TRUE(!rs::valid_font_name("a/b.otf"));
  TEST_ASSERT_TRUE(!rs::valid_font_name(".hidden.otf"));
  TEST_ASSERT_TRUE(!rs::valid_font_name("passwd"));
  TEST_ASSERT_TRUE(!rs::valid_font_name("x.png"));
  TEST_ASSERT_TRUE(!rs::valid_font_name(std::string(120, 'a') + ".otf"));
  TEST_ASSERT_TRUE(!rs::valid_font_name("sp ace.otf"));

  std::vector<uint32_t> has;
  TEST_ASSERT_TRUE(rs::parse_has("efce,EFAA,1f600", &has));
  TEST_ASSERT_EQ_INT(3, static_cast<int>(has.size()));
  TEST_ASSERT_EQ_INT(0xefaa, static_cast<int>(has[1]));
  TEST_ASSERT_TRUE(!rs::parse_has("", &has));
  TEST_ASSERT_TRUE(!rs::parse_has("efce,", &has));
  TEST_ASSERT_TRUE(!rs::parse_has("xyz", &has));
  TEST_ASSERT_TRUE(!rs::parse_has("1234567", &has));
  TEST_ASSERT_TRUE(!rs::parse_has("110000", &has));
  TEST_ASSERT_TRUE(!rs::parse_has("1,2,3,4,5,6,7,8,9,a,b,c,d,e,f,10,11", &has));

  /* a font: table directory with head and cmap */
  const std::vector<unsigned char> cmap = test_cmap();
  std::vector<unsigned char> font = {'O', 'T', 'T', 'O'};
  be16_put(font, 2);
  be16_put(font, 0);
  be16_put(font, 0);
  be16_put(font, 0);
  for (const char *tag : {"head", "cmap"}) {
    font.insert(font.end(), tag, tag + 4);
    be32_put(font, 0);
    be32_put(font, std::strcmp(tag, "cmap") == 0 ? 44 : 0);
    be32_put(font, std::strcmp(tag, "cmap") == 0 ? static_cast<uint32_t>(cmap.size()) : 0);
  }
  TEST_ASSERT_EQ_INT(44, static_cast<int>(rs::table_dir_size(font.data(), font.size())));
  TEST_ASSERT_TRUE(std::strcmp(rs::font_type(font.data(), font.size()), "font/otf") == 0);
  uint32_t at = 0, length = 0;
  TEST_ASSERT_TRUE(rs::find_table(font.data(), font.size(), "cmap", &at, &length));
  TEST_ASSERT_EQ_INT(44, static_cast<int>(at));
  TEST_ASSERT_TRUE(!rs::find_table(font.data(), font.size(), "glyf", &at, &length));
  TEST_ASSERT_TRUE(!rs::find_table(font.data(), 20, "cmap", &at, &length)); /* cut directory */

  TEST_ASSERT_TRUE(rs::cmap_has(cmap.data(), cmap.size(), 'A'));
  TEST_ASSERT_TRUE(rs::cmap_has(cmap.data(), cmap.size(), 'C'));
  TEST_ASSERT_TRUE(!rs::cmap_has(cmap.data(), cmap.size(), 'D'));
  TEST_ASSERT_TRUE(rs::cmap_has(cmap.data(), cmap.size(), 0xEFCE));
  TEST_ASSERT_TRUE(!rs::cmap_has(cmap.data(), cmap.size(), 0xEFAA)); /* glyph 0 */
  TEST_ASSERT_TRUE(rs::cmap_has(cmap.data(), cmap.size(), 0x1F601));
  TEST_ASSERT_TRUE(!rs::cmap_has(cmap.data(), cmap.size(), 0x1F602));
  /* cut tables never read past the end */
  for (size_t n = 0; n < cmap.size(); n += 7)
    (void)rs::cmap_has(cmap.data(), n, 0xEFCE);
  TEST_ASSERT_TRUE(!rs::cmap_has(cmap.data(), 30, 0x1F601));
  std::vector<unsigned char> png(kPng.begin(), kPng.end());
  TEST_ASSERT_TRUE(rs::font_type(png.data(), png.size()) == nullptr);
  return 0;
}

} // namespace

extern "C" int test_remote_sysicons_suite(void) {
  int failures = 0;
  failures += onion_test_run("remote_sysicons.older_layout", test_older_layout);
  failures += onion_test_run("remote_sysicons.layout_1140", test_1140_layout);
  failures += onion_test_run("remote_sysicons.names_and_types", test_names_and_types);
  failures += onion_test_run("remote_sysicons.system_fonts", test_system_fonts);
  return failures;
}
