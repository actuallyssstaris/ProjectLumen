/* Kabuki kit, console backend: PUI UI2 Panel/Label/ImageBox widgets, skins
 * uploaded once as Texture2D, the console's UI3 glass focus, system sounds.
 * UI thread only. Every Mono call is guarded; on any failure Ok() turns
 * false and the caller goes back to its old look.
 *
 * Adapted from Kabuki (https://github.com/stupiditytries/kabuki-ps5,
 * src/shellui/native-worker.inc), Copyright (C) stupiditytries,
 * GPL-3.0-or-later.
 */
#pragma once

#include "aniketos_ui/kit/kit.hpp"
#include "external_symbols.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace AniketosUI::Kit {

class PuiBackend final : public Backend {
public:
  PuiBackend() = default;
  ~PuiBackend() override { Detach(); }
  PuiBackend(const PuiBackend &) = delete;
  PuiBackend &operator=(const PuiBackend &) = delete;

  /* `parent`: a UI2 widget of the caller's (a Panel) the kit's widgets go
     under; it is kScreen and its origin is (0, 0) in units. `scene`: the UI2
     Scene it is in: the glass focus scene is added above it (null: the
     parent's own scene, ParentScene; none: a painted ring stands in). */
  bool Attach(MonoObject *parent, MonoObject *scene);
  /* Removes and frees everything the kit made. Call before `parent` goes.
     Safe to call twice. */
  void Detach();
  /* For a host tree that is already going (a game came in): frees the kit's
     pinned handles without touching the widgets, which go with the tree. */
  void Abandon();
  bool Attached() const { return !nodes_.empty(); }
  /* The glass focus's own UI3 scene: PUI's focus manager focuses it while the
     glass is shown, so a caller that follows "the focused scene" must treat it
     as its own and not as another scene taking over. */
  bool OwnsScene(const void *scene) const;
  /* v1.3: the UI2 widget behind `w` (Modern Aniketos measures its brand
     label with the label's own GetTextWidth); null when none. */
  MonoObject *Managed(Widget w) { return object(w); }

  Widget Panel(Widget parent, Box box, bool clip) override;
  Widget SkinBox(Widget parent, Box box, Skin kind, float radius) override;
  Widget Image(Widget parent, Box box, const std::string &uri) override;
  Widget Label(Widget parent, Box box, const TextStyle &style,
               const std::string &text) override;
  void Geometry(Widget w, Box box) override;
  void Show(Widget w, bool on) override;
  void Alpha(Widget w, float a) override;
  void Text(Widget w, const std::string &text) override;
  void Tint(Widget w, Rgb colour, float a) override;
  void Picture(Widget w, const std::string &uri) override;
  bool Focus(const FocusSpot &spot, int presses) override;
  void Play(Sound sound) override;
  bool Ok() const override { return ok_; }
  void Scale(Widget w, float s) override;
  void SetTrim(Widget w, int trim) override;

private:
  struct Node {
    uint32_t handle = 0; /* pinned widget; 0 for kScreen (the caller's) */
    uint32_t asset = 0;  /* an image asset of its own (Picture), pinned */
    MonoClass *klass = nullptr;
    std::string text, uri;
    float x = -9999, y = -9999, w = -1, h = -1, alpha = -1;
    float tint[4] = {-1, -1, -1, -1};
    int visible = -1;
    uint32_t transform = 0; /* Scale: its Transform, pinned */
    float scale = -1;
    bool pivot_centre = false;
    Box base{};             /* the unscaled box (screen px) Scale keeps centred */
  };
  struct Anchor {
    uint32_t handle = 0;
    float x = -1, y = -1, w = -1, h = -1, r = -1;
  };

  MonoObject *object(Widget w);
  Node *node(Widget w);
  Widget append(Widget parent, MonoClass *klass, Box box);
  bool set(Node &n, const char *setter, void *value, bool required = true);
  void release_asset(uint32_t &asset);
  uint32_t skin_asset(Skin kind, float w, float h, float radius);
  bool glass_attach();
  bool glass_place(const FocusSpot &spot, int presses);
  void glass_hide();
  void glass_detach();
  bool ring_place(const FocusSpot &spot);

  std::vector<Node> nodes_;
  std::unordered_map<uint64_t, uint32_t> skins_; /* key -> pinned ImageAsset */
  std::vector<uint32_t> textures_;               /* pinned, disposed at Detach */
  uint32_t scene_ = 0;                           /* the caller's UI2 scene, weak */
  float unit_ = 1, px_per_unit_ = 2;
  bool ok_ = false;
  /* glass focus */
  uint32_t ui3_scene_ = 0, ui3_root_ = 0;
  Anchor anchors_[64];
  float ui3_unit_ = 1;
  int bound_ = -1, presses_ = -1;
  bool glass_tried_ = false, glass_ok_ = false, glass_shown_ = false;
  bool scaling_ = true;
  Widget ring_ = kNone;
};

} // namespace AniketosUI::Kit
