/* The HEN Toolbox over the web remote: ops toolbox.page and toolbox.press.
 * Pages are the XML the TV gets; presses run the TV's own handlers. */
#pragma once

#include "onpress.hpp"

#include <string>

/** Registers the ops with the bridge (once, UI thread). */
void toolbox_remote_register();

/** True while toolbox_remote_press runs (UI thread): a handler that would
 * push or pop the TV's Settings pages tells the web where to go instead. */
bool toolbox_remote_pressing();
/** The web opens @file (a Toolbox resource such as "kbm-1.xml") next. */
void toolbox_remote_open(const std::string &file);
/** The web closes @pages pages (the item they showed is gone). */
void toolbox_remote_back(int pages);

/** One press, as if the row had been pressed on `resource`'s page on the TV.
 * UI thread. The caller has checked that the row is on the page and allowed. */
OnPressResult toolbox_remote_press(const std::string &resource,
                                   const std::string &id,
                                   const std::string &value,
                                   const std::string &title);
