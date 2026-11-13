#pragma once
/* Themes: the theme page scripts put into Home, the game hub, the Library,
 * Settings, Trophies and Media before their bundles run (themes contract,
 * 4.4). script_injector.cpp owns the RunScript and ConsoleLog hooks and
 * calls in here; the theme has its own pending url, its own restart counters
 * and its own unconfirmed record, so a theme that brings an app down is left
 * out alone and today's look stays. */
#include "external_symbols.hpp"

#include <string>

struct cJSON;

namespace ThemeInjection {

/* The url the theme scripts are evaluated under, and what the shared
   pending marker holds while they go in. */
constexpr const char kScriptUrl[] = "aniketos-theme.js";

/* script_injector.cpp's EvalScript call: false with *error on a failure. */
using Eval = bool (*)(MonoObject *executor, const char *source, const char *url,
                      std::string *error);

/* ShellUI start, before the hooks go in. `pending` is what the shared
   pending marker held ("" when none): kScriptUrl means ShellUI died putting
   the theme in, which leaves it out for this start. */
void Install(const char *pending);

/* Before an app's bundle runs (its RunScript, the app's JS thread): the
   prelude, the theme config, the runtime and the modules of that app, when
   the app is themed and nothing holds the theme out. True when they went in;
   the prelude was then evaluated too. Never holds a lock over an eval. */
bool Inject(MonoObject *executor, const std::string &app, Eval eval,
            const char *prelude);

/* True for "ANIKETOS:theme|..." lines, which it handles (any JS thread). */
bool HandleConsole(const std::string &text);

/* The HEN reloads this app itself (title id): not a restart after a fall. */
void NoteRequestedReload(const char *title_id);

/* The theme went into the Home start now running. Any thread. */
bool HomeThemed();

/* {home: {injected, alive, left_out, errors, done, off}, hub: {...}, ...} */
void AppsJson(cJSON *apps);

} // namespace ThemeInjection
