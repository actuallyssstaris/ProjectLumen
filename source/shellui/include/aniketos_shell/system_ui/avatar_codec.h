#ifndef ANIKETOS_SHELL_AVATAR_CODEC_H
#define ANIKETOS_SHELL_AVATAR_CODEC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Themes: the square of the picture to keep, in its pixels (ZhiThemes'
   avatarCrop); side 0 = the middle square. */
typedef struct {
  int x, y, side;
} AvatarCrop;

int avatar_codec_should_fit(const char *path);
int avatar_codec_should_fit_crop(const char *path, const AvatarCrop *crop);
int avatar_codec_cache_valid_crop(const char *source, const char *cache,
                                  const AvatarCrop *crop);
int avatar_codec_fit_crop(const char *source, const char *cache,
                          const AvatarCrop *crop, char *error,
                          unsigned long error_size);
int avatar_codec_cache_valid(const char *source, const char *cache);
int avatar_codec_fit(const char *source, const char *cache, char *error,
                     unsigned long error_size);
/* Whether the GIF in data is small enough to decode whole. In
   account_avatar.cpp, as the check is C++ and this file is not. */
int avatar_codec_decode_fits(const unsigned char *data, size_t size);

#ifdef __cplusplus
}
#endif

#endif
