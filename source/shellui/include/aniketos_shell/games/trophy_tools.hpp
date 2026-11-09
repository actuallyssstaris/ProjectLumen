#pragma once

#include <cstdint>
#include <string>
#include <vector>

/* Trophy tools: unlock and lock trophies with the system's own calls, the
   ones its developer trophy screens make (sceNpTrophy2System* for PS5
   titles, sceNpTrophySystem* for PS4 ones), found by name at run time.

   Two ways in, both through one worker thread so the UI never waits on the
   trophy service:
   - "Unlock all trophies" in a game's options menu on Home (kUnlockAllUri,
     opened through the boot URI hook), asked for confirmation first;
   - the Trophies app's options menus, where a script adds View, Unlock and
     Lock (see trophy_inject_js.inc); its choices arrive as console lines;
   - the web remote (shellui/src/remote/trophies_remote.cpp), through the
     functions at the end. */
namespace TrophyTools {

/* The boot URI of "Unlock all trophies" in a game's options menu. */
constexpr const char kUnlockAllUri[] = "OnionHEN?TrophyUnlockAll";

/* Once a frame, on ShellUI's UI thread: confirmations and results. */
void Tick();

/* "Unlock all trophies" of the game whose options menu was opened last
   (`title_id` as in its URL: CUSA12345, PPSA01234). */
void RequestUnlockAll(const std::string &title_id);

/* A request from the Trophies app's script: "op|type|id|user|trophy". */
void HandleScriptMessage(const std::string &message);

/* The script for the Trophies app, and the settings it is given. */
const char *InjectedScript();
std::string ScriptConfig();

/* ---- for the web remote: the foreground user's played trophy sets ------
   Native trophy calls only (no Mono), any thread but the UI thread: they may
   take a while. A set is named by its NP communication id, NPWR12345_00. */

struct Counts {
  int platinum = 0, gold = 0, silver = 0, bronze = 0;
  int all() const { return platinum + gold + silver + bronze; }
};

struct SetInfo {
  std::string id;
  bool ps5 = true;
  std::string name;
  Counts total, earned;
  uint64_t updated = 0; /* SceRtcTick of the last change */
};

struct TrophyInfo {
  int id = 0, grade = 0, group = 0; /* grade: 1 platinum .. 4 bronze */
  bool hidden = false, unlocked = false;
  uint64_t unlocked_at = 0; /* SceRtcTick */
  std::string name, description;
};

enum class Status { Ok, NoUser, Unsupported, NotFound, Failed };

/* Every set the foreground user has played, PS5 ones first. */
Status ListSets(std::vector<SetInfo> *sets);

/* One played set and its trophies. */
Status ReadSet(const std::string &id, SetInfo *set,
               std::vector<TrophyInfo> *trophies);

/* The set's icon (`trophy` < 0) or a trophy's, as PNG bytes. */
Status ReadIcon(const std::string &id, int trophy, std::string *png);

struct UnlockResult {
  int trophy = -1; /* -1: the whole set */
  int error = 0;   /* the system's code, 0 = done */
  bool already = false; /* it was already unlocked (locked, for a lock) */
};

/* Called on the trophy worker after each trophy and once more with
   `finished` set; `results` holds every result so far. */
using UnlockListener = void (*)(uint32_t job, const SetInfo &set,
                                const std::vector<UnlockResult> &results,
                                size_t total, bool finished);

/* Queues an unlock (`unlock` false: a lock) of `trophies` of a played set
   (all of it when empty) on the trophy worker; the TV shows one notification
   at the end. The listener is not called when this does not answer Ok. */
Status RequestUnlock(uint32_t job, const std::string &id,
                     std::vector<int> trophies, UnlockListener listener,
                     bool unlock = true);

/* Discord Rich Presence: a game's trophy progress by its title id
   (CUSA12345, PPSA01234): its first trophy set with what the foreground user
   earned, and the newest unlocked trophy. Remembered per title: while the
   played list shows no change it costs one list lookup, so it can be asked
   every few seconds. NotFound: the game has no trophy set. */
struct TitleProgress {
  SetInfo set;
  std::string last_name; /* "" when nothing is unlocked */
  uint64_t last_at = 0;  /* SceRtcTick */
};
Status ReadProgress(const std::string &title_id, TitleProgress *progress);

} // namespace TrophyTools
