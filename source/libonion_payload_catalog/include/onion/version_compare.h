/* Version order shared by the Payload Center, the HEN Update Manager and the
 * unpacker's chain-load (C, no C++ runtime). */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* <0, 0 or >0 as @first is older than, equal to or newer than @second.
 * Leading whitespace and one leading v/V are ignored; digit runs compare as
 * numbers, letter runs case-insensitively, a letter run sorts before a digit
 * run, and "1.0-beta" < "1.0" < "1.0.1". NULL counts as "". */
int onion_version_compare(const char *first, const char *second);

#ifdef __cplusplus
}
#endif
