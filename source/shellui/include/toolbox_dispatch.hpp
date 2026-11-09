/* The Toolbox's page generators and press handlers, shared by the Settings
 * hooks (TV) and the web remote (remote/toolbox_remote.cpp). UI thread. */
#pragma once

#include "onpress.hpp"
#include "onpress_policy.hpp"
#include "toolbox_route.hpp"

#include <string>

/** The XML of one of our pages (hook_manifest.cpp); false when the route is
 * not ours. The root page expects LoadSettings() first on the TV. */
bool toolbox_render_page(const toolbox::RouteResult &route,
                         const std::string &resource, bool cheats_shortcut,
                         bool cheats_shortcut_not_open, std::string &xml);

/** Runs a press through the handler tables of `domain` (hook_onpress.cpp);
 * the caller commits when the result asks for it. */
OnPressResult dispatch_toolbox_press(toolbox::OnPressDomain domain,
                                     OnPressContext &ctx);
