## Added

## Changed

## Fixed
- Game plugins (SPRX/PRX): a plugin for a retail game (for example a PS4 game) no longer fails with `policy-denied`: AniketosHEN now gives the game the rights it needs right before it loads the plugin (it waited for a request only homebrew sends), and for a PS4 game it waits until the game has finished restarting itself at launch, so the plugin is no longer sent into a process that is about to go away. Plugins written for GoldHEN that call GoldHEN's own system call can still stop the game.
