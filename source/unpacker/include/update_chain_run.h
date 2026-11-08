/* Copyright (C) 2026 OnionHEN / LightningMods */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the staged update when it is newer and verifies (update_chain.h).
 * True when the elfldr took it: this unpacker then exits. False: start our
 * own bootstrapper as always. */
bool update_chain_run(void);

#ifdef __cplusplus
}
#endif
