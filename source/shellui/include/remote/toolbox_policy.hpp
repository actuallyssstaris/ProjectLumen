/* What the web remote may do with a Toolbox row (pure, host-tested).
 *
 * The classes follow the research note R1: most rows behave on the web as on
 * the TV; rows that start code (payloads, plugins, SPRX, jailbreak) or reload
 * Home need a trusted session; one-shot actions ask the web to confirm first
 * (and need one too); rows that push or pop the TV's page stack, open the TV
 * keyboard or read the pad stay on the console (the KBM pages instead tell
 * the web which page to open or close); the Connect rows restart the web
 * server the request came through. SDK plugin rows run plugin code: trusted. */
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace remote_toolbox {

enum class RowClass { Plain, Trusted, Confirm, ConsoleOnly, Disconnects };

/** Control ids on SDK plugin pages (dynamic_ui_xml.cpp control_id). */
inline constexpr std::string_view kPluginUiPrefix = "id_onion_ui_";

RowClass classify(std::string_view id);

/** An element of a page's XML that carries an id. */
struct Row {
  std::string id;
  std::string kind;  /* the tag: toggle_switch, list, button, label, ... */
  std::string title; /* unescaped */
};

/** Every element with an id, in document order. */
std::vector<Row> rows(std::string_view xml);

/** A row the TV presses (not a label, link, group or custom card). */
bool actionable(std::string_view kind);

/** The Legacy resource a request names: "" or "root" is `root`, a file such
 * as "pldc_center.xml" gets the Settings.Plugins prefix, a full name stays.
 * Empty when it is none of these. */
std::string resource_for(std::string_view requested, std::string_view root);

} // namespace remote_toolbox
