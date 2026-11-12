/* The switch in the Toolbox went off (or the daemon is leaving): every loop
 * of the engine asks this and unwinds to its clean-up. */
#ifndef BT_AUDIO_STOP_H
#define BT_AUDIO_STOP_H

int bta_stop_requested(void);

#endif
