/* Our rows of the Toolbox, inside toolbox_xml.cpp's anonymous namespace. */

void append_cheats_visual_options(ps5ui::Group& g) {
  g.label("id_cheats_visual_about",
          toolbox_i18n::tr("cheats.visual_menu.about"))
      .toggle("id_cheats_visual_menu",
              toolbox_i18n::tr("cheats.visual_menu.enabled"),
              toolbox_on("id_cheats_visual_menu"), std::nullopt,
              toolbox_i18n::tr("cheats.visual_menu.enabled.desc"))
      .list("id_cheats_visual_render",
            toolbox_i18n::tr("cheats.visual_menu.render"),
            [](ps5ui::ListBuilder& L) {
              L.item("id_cheats_visual_render_pui2",
                     toolbox_i18n::tr("cheats.visual_menu.render.pui2"), "0")
                  .item("id_cheats_visual_render_pui3",
                        toolbox_i18n::tr("cheats.visual_menu.render.pui3"),
                        "1");
            },
            toolbox_i18n::tr("cheats.visual_menu.render.sub"),
            toolbox_val("id_cheats_visual_render"));
}
