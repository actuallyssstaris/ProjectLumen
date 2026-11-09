#pragma once

#include "x5guard/dumper_format.hpp"

#include <cstddef>
#include <string>

/* x5Guard System UI Dumper: while Toolbox > x5Guard > System UI Dumper is on, every
   React Native system app bundle the system decrypts (Home, Control Center,
   notifications, Settings, ...) is saved readable, once per app and size, in
   Folder()/<firmware>/, with a technical line for each in index.txt and the
   ShellUI log, and an x5Guard banner on screen. Implementation: dumper.cpp. */
namespace X5Guard::Dumper {

/* The /data view of the dump folder, as shown to players. */
const char *Folder();
/* Bundles saved since ShellUI started. */
int SavedCount();
/* The RNPS decrypt ioctl's output (hook_functions.cpp): saved when on.
   Never fails the caller. */
void OnDecrypted(const unsigned char *data, size_t size);
/* The app whose bundle the current thread is about to load (script_injector,
   around the original RunScript), so its file gets the app's name; nullptr
   after. The string must outlive the call it is set around. */
void SetLoadingApp(const std::string *app);
/* Forget what this session saved (after the folder was emptied), so the next
   decrypt of an app writes it again. dumper.cpp. */
void ForgetSaved();
/* Bytes and files under the dump folder (all firmwares); false when it
   cannot be read. dumper_storage.cpp. */
bool FolderUsage(unsigned long long *bytes, int *files);
/* Removes everything under the dump folder and ForgetSaved(); false on a
   failure. dumper_storage.cpp. */
bool DeleteAll();
/* The x5Guard banner for what was saved (or failed) since the last one; a
   burst of apps is one banner. UI thread (PsnShield::Tick). dumper.cpp. */
void ShowPendingBanner();

} // namespace X5Guard::Dumper
