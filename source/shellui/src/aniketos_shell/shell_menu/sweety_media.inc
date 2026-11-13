/* Sweety: what a focused file row picks (the Home picture, the Home video,
 * the avatar), for the preview beside the card (Sweety::MediaPane in
 * sweety_layout.hpp). The file on screen follows the row's value, so
 * stepping through the files with Left and Right previews each one.
 *
 * A picture is shown from its file through the kit's Image, which decodes it
 * no larger than the preview and as a still. A video shows the console's
 * play icon, its name and its length from the MP4 header: the console's
 * frame grabber (QuickVideoEdit's ThumbnailGenerator) belongs to the capture
 * editor, and the video player's core cannot open our files.
 */
namespace SweetyMedia {

/* Past this a picture is not loaded for the preview: its icon shows. */
constexpr long long kMostPictureBytes = 32ll * 1024 * 1024;

uint32_t be32(const uint8_t *p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
uint64_t be64(const uint8_t *p) { return uint64_t(be32(p)) << 32 | be32(p + 4); }

/* The length in seconds from an MP4's movie header (moov/mvhd), -1 when
   unknown. Reads box headers only: moov may sit after gigabytes of data. */
double mp4_seconds(const std::string &path) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return -1;
  double seconds = -1;
  uint8_t head[16];
  uint64_t at = 0;
  for (int boxes = 0; boxes < 64 && seconds < 0; ++boxes) {
    if (std::fseek(file, static_cast<long>(at), SEEK_SET) != 0 ||
        std::fread(head, 1, 8, file) != 8)
      break;
    uint64_t size = be32(head), header = 8;
    if (size == 1) {
      if (std::fread(head + 8, 1, 8, file) != 8)
        break;
      size = be64(head + 8);
      header = 16;
    }
    if (std::memcmp(head + 4, "moov", 4) == 0) {
      uint8_t moov[4096]; /* mvhd comes first in practice */
      const size_t n = std::fread(moov, 1, sizeof moov, file);
      for (size_t c = 0; c + 8 <= n;) {
        const uint32_t child = be32(moov + c);
        if (std::memcmp(moov + c + 4, "mvhd", 4) == 0) {
          const uint8_t *m = moov + c + 8;
          const bool v1 = m[0] == 1; /* 64-bit times */
          if (c + 8 + (v1 ? 32 : 20) > n)
            break;
          const uint32_t scale = be32(m + (v1 ? 20 : 12));
          const uint64_t length = v1 ? be64(m + 24) : be32(m + 16);
          if (scale && length != (v1 ? ~0ull : 0xFFFFFFFFull)) /* all ones: unknown */
            seconds = static_cast<double>(length) / scale;
          break;
        }
        if (child < 8)
          break;
        c += child;
      }
      break;
    }
    if (size < header) /* 0: the last box, to the end of the file */
      break;
    at += size;
  }
  std::fclose(file);
  return seconds;
}

/* "0:42", "12:05", "1:02:03"; "" when unknown. */
std::string length_text(double seconds) {
  if (seconds < 0)
    return "";
  const long s = std::lround(seconds);
  char text[32];
  if (s >= 3600)
    std::snprintf(text, sizeof text, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
  else
    std::snprintf(text, sizeof text, "%ld:%02ld", s / 60, s % 60);
  return text;
}

/* A video's length, read again only when the file changes. */
std::string video_length(const std::string &path, const struct stat &info) {
  static std::string last_path, last_text;
  static time_t last_mtime = 0;
  static off_t last_size = -1;
  if (path != last_path || info.st_mtime != last_mtime || info.st_size != last_size) {
    last_path = path;
    last_mtime = info.st_mtime;
    last_size = info.st_size;
    last_text = length_text(mp4_seconds(path));
  }
  return last_text;
}

/* The preview for the focused row; empty (no name) for any other row. */
Sweety::Media Of(const Option &option) {
  Sweety::Media media;
  const std::vector<std::string> *files = nullptr;
  int index = 0;
  const char *icon = "iconid_photo";
  switch (option.id) {
  case OptionId::HomeImageFile:
    files = &HomeVideo::Images();
    index = home_image_index();
    break;
  case OptionId::AccountAvatarFile:
    files = &AccountAvatar::Files();
    index = account_avatar_index();
    icon = "iconid_person";
    break;
  case OptionId::HomeVideoFile:
    files = &HomeVideo::Videos();
    index = home_video_index();
    icon = "iconid_control_play";
    media.video = true;
    break;
  default:
    return media;
  }
  if (!files || files->empty())
    return media;
  const std::string &path = (*files)[static_cast<size_t>(
      std::clamp(index, 0, static_cast<int>(files->size()) - 1))];
  struct stat info {};
  if (stat(path.c_str(), &info) != 0)
    return media;
  media.name = AniketosUI::FileName(path);
  media.icon = AniketosUI::Kit::Icon(icon);
  if (media.video)
    media.detail = video_length(path, info);
  else if (info.st_size > 0 && info.st_size <= kMostPictureBytes)
    media.picture = path;
  return media;
}

} // namespace SweetyMedia
