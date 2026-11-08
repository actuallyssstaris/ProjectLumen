## Added
- HEN Update Manager: a downloaded update now starts by itself the next time you load AniketosHEN, with any loader; if it fails to start your current version starts instead, and after two failed starts it waits for you to press Try again. While that update runs, the page says so and offers to remove it instead of a reboot.
- x5Guard™ App Dumper: Toolbox → x5Guard™ → App Dumper saves the system's React Native apps (Home, Control Center, notifications, Settings and others) decrypted and readable to /data/AniketosHEN/dumps/rnps, with a technical index and an x5Guard™ banner naming what was saved; Dump system apps now saves Home, Control Center and notifications at once, other apps are saved when you open them, and the page shows the folder's size with a Delete saved bundles button.

## Changed
- x5Guard™: the page now describes all it does (blockers, App Dumper, diagnostics) instead of only guarding the console.
- HEN Update Manager: a release without a signature now says it is not signed, instead of reporting an invalid signature.

## Fixed
- x5Guard™ Diagnostics: the report texts say first that console IDs, IP addresses and user names are left out, so a cut-off line no longer reads as if they were sent; lookups outside a feature show as "General" instead of "unscoped".
- Start-up: loading AniketosHEN again right after the system interface restarted (for example a quick reload) no longer crashes it; Home and Control Center are refreshed only once they have finished starting, and a slow start can no longer load the Toolbox twice.
- Home (firmware 5.50): Home no longer restarts when AniketosHEN starts; the custom clock, the HEN button in the top bar, custom tabs and rounded tiles now work there.
- Start-up: sending AniketosHEN again after a start that crashed the system interface now unloads the stuck start and loads again (the system interface restarts once, about 1.5 minutes) instead of refusing because it is already running.
