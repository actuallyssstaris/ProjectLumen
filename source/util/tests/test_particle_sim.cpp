/* Host tests for the built-in particle styles (no PS5/Mono). */
#include "test_harness.h"

#include "aniketos_shell/home/particle_sim.hpp"
#include "onion_cjson.hpp"

#include <cmath>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <vector>

using namespace ParticleSim;

namespace {

/* Relative to source/util/tests, where the tests run. */
constexpr const char *kTextures = "../../shellui/assets/particles/builtin/";

int test_every_style_is_complete() {
  TEST_ASSERT_TRUE(PresetCount() > 0);
  for (int index = 0; index < PresetCount(); ++index) {
    const Preset &preset = PresetAt(index);
    TEST_ASSERT_TRUE(preset.key && preset.key[0]);
    for (int other = 0; other < index; ++other)
      TEST_ASSERT_TRUE(std::strcmp(preset.key, PresetAt(other).key) != 0);
    float shares = 0;
    for (const Layer &layer : preset.layers) {
      if (layer.share <= 0)
        break;
      shares += layer.share;
      TEST_ASSERT_TRUE(layer.textures[0] != nullptr);
      for (const char *texture : layer.textures) {
        if (!texture)
          break;
        struct stat info {};
        const std::string path = std::string(kTextures) + texture + ".png";
        TEST_ASSERT_TRUE(stat(path.c_str(), &info) == 0);
      }
      TEST_ASSERT_TRUE(layer.size_min > 0 && layer.size_min <= layer.size_max);
      TEST_ASSERT_TRUE(layer.speed_min <= layer.speed_max);
      TEST_ASSERT_TRUE(layer.life_min > 0 && layer.life_min <= layer.life_max);
      TEST_ASSERT_TRUE(layer.opacity_min >= 0 && layer.opacity_max <= 1 &&
                       layer.opacity_min <= layer.opacity_max);
      TEST_ASSERT_TRUE(layer.twinkle >= 0 && layer.twinkle <= 1);
    }
    TEST_ASSERT_TRUE(shares > 0.99f && shares < 1.01f);
  }
  return 0;
}

/* Ten seconds of every style: nothing runs off to infinity, and a fair part
   of the particles is on screen and visible. */
int test_every_style_keeps_the_screen_alive() {
  const float width = 1920, height = 1080;
  for (int index = 0; index < PresetCount(); ++index) {
    const Preset &preset = PresetAt(index);
    std::vector<Particle> particles(110);
    Random random;
    for (size_t i = 0; i < particles.size(); ++i)
      Spawn(particles[i], preset,
            LayerFor(preset, static_cast<int>(i), 110), random, width, height,
            true);
    for (int frame = 0; frame < 600; ++frame)
      for (Particle &particle : particles)
        if (!Step(particle, preset, 1.0f / 60.0f, width, height))
          Spawn(particle, preset, particle.layer, random, width, height,
                false);
    int visible = 0;
    for (const Particle &particle : particles) {
      TEST_ASSERT_TRUE(std::isfinite(particle.x) && std::isfinite(particle.y));
      const float opacity = Opacity(particle, preset);
      TEST_ASSERT_TRUE(opacity >= 0 && opacity <= 1);
      if (opacity > 0.02f && particle.x >= 0 && particle.x <= width &&
          particle.y >= 0 && particle.y <= height)
        ++visible;
    }
    TEST_ASSERT_TRUE(visible >= 6);
  }
  return 0;
}

int test_layers_split_by_share() {
  Preset preset{};
  preset.key = "split";
  preset.layers[0].share = 0.25f;
  preset.layers[1].share = 0.75f;
  int first = 0;
  for (int i = 0; i < 100; ++i)
    first += LayerFor(preset, i, 100) == 0;
  TEST_ASSERT_TRUE(first == 25);
  return 0;
}

int test_hue_turns_colours_and_tints_white() {
  TEST_ASSERT_TRUE(ShiftHue(0x3366cc, 0) == 0x3366cc);
  TEST_ASSERT_TRUE(ShiftHue(0x3366cc, 360) == 0x3366cc);
  TEST_ASSERT_TRUE(ShiftHue(0xff0000, 120) == 0x00ff00);
  TEST_ASSERT_TRUE(ShiftHue(0xff0000, 240) == 0x0000ff);
  TEST_ASSERT_TRUE(ShiftHue(0xff0000, -120) == 0x0000ff);
  /* white gets the angle's own hue, at its brightness */
  const uint32_t white = ShiftHue(0xffffff, 120);
  TEST_ASSERT_TRUE(((white >> 8) & 255) == 255 && (white >> 16) < 255 &&
                   (white & 255) < 255);
  return 0;
}

/* The page's copy of a style (remote look.get) has every field the
   simulation reads, exactly. */
int test_preset_json_carries_every_field() {
  static const char *const kAreas[] = {"screen", "top", "bottom", "left", "right", "box"};
  for (int index = 0; index < PresetCount(); ++index) {
    const Preset &preset = PresetAt(index);
    onion_cjson::Root root(PresetJson(preset));
    TEST_ASSERT_TRUE(root.get() != nullptr);
    TEST_ASSERT_TRUE(std::strcmp(onion_cjson::string_item(root.get(), "key", ""), preset.key) == 0);
    const cJSON *layers = onion_cjson::item(root.get(), "layers");
    int used = 0;
    while (used < 3 && preset.layers[used].share > 0)
      ++used;
    TEST_ASSERT_TRUE(cJSON_GetArraySize(layers) == used);
    for (int l = 0; l < used; ++l) {
      const Layer &layer = preset.layers[l];
      const cJSON *json = cJSON_GetArrayItem(layers, l);
      const auto same = [&](const char *name, float value) {
        const cJSON *item = onion_cjson::item(json, name);
        return cJSON_IsNumber(item) && static_cast<float>(item->valuedouble) == value;
      };
      TEST_ASSERT_TRUE(same("share", layer.share) && same("x0", layer.x0) &&
                       same("y0", layer.y0) && same("x1", layer.x1) && same("y1", layer.y1) &&
                       same("direction", layer.direction) && same("spread", layer.spread) &&
                       same("speed_min", layer.speed_min) && same("speed_max", layer.speed_max) &&
                       same("gravity_x", layer.gravity_x) && same("gravity_y", layer.gravity_y) &&
                       same("sway", layer.sway) && same("sway_hz", layer.sway_hz) &&
                       same("size_min", layer.size_min) && same("size_max", layer.size_max) &&
                       same("opacity_min", layer.opacity_min) &&
                       same("opacity_max", layer.opacity_max) && same("twinkle", layer.twinkle) &&
                       same("twinkle_hz", layer.twinkle_hz) && same("life_min", layer.life_min) &&
                       same("life_max", layer.life_max) && same("fade_in", layer.fade_in) &&
                       same("fade_out", layer.fade_out) && same("spin_min", layer.spin_min) &&
                       same("spin_max", layer.spin_max) && same("rock", layer.rock) &&
                       same("depth_power", layer.depth_power));
      TEST_ASSERT_TRUE(cJSON_IsTrue(onion_cjson::item(json, "additive")) == layer.additive);
      TEST_ASSERT_TRUE(cJSON_IsTrue(onion_cjson::item(json, "align")) == layer.align);
      TEST_ASSERT_TRUE(std::strcmp(onion_cjson::string_item(json, "area", ""),
                                   kAreas[static_cast<int>(layer.area)]) == 0);
      const cJSON *textures = onion_cjson::item(json, "textures");
      int texture = 0;
      for (; texture < 4 && layer.textures[texture]; ++texture)
        TEST_ASSERT_TRUE(std::strcmp(cJSON_GetArrayItem(textures, texture)->valuestring,
                                     layer.textures[texture]) == 0);
      TEST_ASSERT_TRUE(cJSON_GetArraySize(textures) == texture);
      const cJSON *colors = onion_cjson::item(json, "colors");
      int color = 0;
      for (; color < 6 && layer.colors[color]; ++color)
        TEST_ASSERT_TRUE(static_cast<uint32_t>(cJSON_GetArrayItem(colors, color)->valuedouble) ==
                         layer.colors[color]);
      TEST_ASSERT_TRUE(cJSON_GetArraySize(colors) == color);
    }
  }
  return 0;
}

} // namespace

extern "C" int test_particle_sim_suite(void) {
  int failures = 0;
  failures += onion_test_run("particle_sim.every_style_is_complete",
                             test_every_style_is_complete);
  failures += onion_test_run("particle_sim.every_style_keeps_the_screen_alive",
                             test_every_style_keeps_the_screen_alive);
  failures += onion_test_run("particle_sim.layers_split_by_share",
                             test_layers_split_by_share);
  failures += onion_test_run("particle_sim.hue_turns_colours_and_tints_white",
                             test_hue_turns_colours_and_tints_white);
  failures += onion_test_run("particle_sim.preset_json_carries_every_field",
                             test_preset_json_carries_every_field);
  return failures;
}
