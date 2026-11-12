/* The engine's log lines go to the util daemon's log at info level. */
#ifndef BT_AUDIO_LOG_H
#define BT_AUDIO_LOG_H

#include <onion/log.h>

#define bta_log(...) LOG_INFO("[BTAUDIO] " __VA_ARGS__)
/* lines repeated while a stream runs */
#define bta_log_debug(...) LOG_DEBUG("[BTAUDIO] " __VA_ARGS__)

#endif
