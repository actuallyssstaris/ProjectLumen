/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */

/* Theme packs (.zip): the layout of Zhi's editor (savePack, zipStore) and
   zt_install.cpp, read and written by util with miniz through our own file
   descriptors. Nothing of the server here: themes.cpp streams the upload
   and serves the result; util/tests/test_themes_api.cpp checks these. */
#include "themes_internal.hpp"

/* miniz.h's static helpers trip the PS5 build's -Werror in C++ */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include <miniz.h>
#pragma GCC diagnostic pop

#include "onion_cjson.hpp"

#include <cerrno>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace web::themes {
namespace {

using AkThemes::Asset;

struct Fd {
  int fd = -1;
  int err = 0;
  uint64_t limit = UINT64_MAX; /* an entry's declared size: never more */
  std::string *text = nullptr; /* to memory instead of fd */
};

size_t write_at(void *o, mz_uint64 ofs, const void *buf, size_t n) {
  Fd *f = static_cast<Fd *>(o);
  if (ofs > f->limit || n > f->limit - ofs) {
    f->err = EFBIG;
    return 0;
  }
  if (f->text) {
    if (ofs != f->text->size()) {
      f->err = EIO;
      return 0;
    }
    f->text->append(static_cast<const char *>(buf), n);
    return n;
  }
  for (size_t done = 0; done < n;) {
    const ssize_t k = pwrite(f->fd, static_cast<const char *>(buf) + done, n - done,
                             static_cast<off_t>(ofs + done));
    if (k <= 0) {
      f->err = k == 0 ? EIO : errno;
      return 0;
    }
    done += static_cast<size_t>(k);
  }
  return n;
}

size_t read_at(void *o, mz_uint64 ofs, void *buf, size_t n) {
  Fd *f = static_cast<Fd *>(o);
  const ssize_t k = pread(f->fd, buf, n, static_cast<off_t>(ofs));
  if (k < 0) {
    f->err = errno;
    return 0;
  }
  return static_cast<size_t>(k);
}

struct Reader {
  mz_zip_archive zip{};
  Fd in;
  bool open = false;
  ~Reader() {
    if (open)
      mz_zip_reader_end(&zip);
    if (in.fd >= 0)
      close(in.fd);
  }
};

uint64_t free_bytes(const std::string &path) {
  struct statvfs vfs {};
  if (statvfs(path.c_str(), &vfs) != 0)
    return 0;
  return static_cast<uint64_t>(vfs.f_bavail) * static_cast<uint64_t>(vfs.f_frsize);
}

const char *kind_name(Asset asset) {
  for (const Kind &kind : kKinds)
    if (kind.asset == asset)
      return kind.name;
  return nullptr;
}

std::string base_name(const std::string &path) { return path.substr(path.find_last_of('/') + 1); }

} // namespace

void remove_tree(const std::string &path) {
  struct stat st {};
  if (lstat(path.c_str(), &st) != 0)
    return;
  if (S_ISDIR(st.st_mode)) {
    if (DIR *dir = opendir(path.c_str())) {
      std::vector<std::string> names;
      while (const dirent *d = readdir(dir))
        if (std::strcmp(d->d_name, ".") && std::strcmp(d->d_name, ".."))
          names.emplace_back(d->d_name);
      closedir(dir);
      for (const std::string &name : names)
        remove_tree(path + "/" + name);
    }
    rmdir(path.c_str());
  } else {
    unlink(path.c_str());
  }
}

bool unpack(const std::string &zip_path, const std::string &staging, Unpacked *out) {
  Reader r;
  r.in.fd = open(zip_path.c_str(), O_RDONLY | O_NOFOLLOW);
  struct stat st {};
  if (r.in.fd < 0 || fstat(r.in.fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    out->error = "The pack could not be opened.";
    return false;
  }
  r.zip.m_pRead = read_at;
  r.zip.m_pIO_opaque = &r.in;
  if (!mz_zip_reader_init(&r.zip, static_cast<mz_uint64>(st.st_size), 0)) {
    out->error = "This is not a zip file, or it is damaged.";
    return false;
  }
  r.open = true;
  const mz_uint count = mz_zip_reader_get_num_files(&r.zip);
  if (count > kMaxPackEntries) {
    out->error = "The pack has more than 512 entries.";
    return false;
  }
  /* every entry checked before anything is written */
  struct Planned {
    mz_uint index;
    PackEntry entry;
    uint64_t size;
  };
  std::vector<Planned> plan;
  int themes = 0;
  uint64_t total = 0;
  for (mz_uint i = 0; i < count; ++i) {
    mz_zip_archive_file_stat s{};
    if (!mz_zip_reader_file_stat(&r.zip, i, &s)) {
      out->error = "The pack's file list is damaged.";
      return false;
    }
    if (s.m_is_encrypted) {
      out->error = "The pack is encrypted.";
      return false;
    }
    const unsigned mode = static_cast<unsigned>(s.m_external_attr >> 16) & 0170000u;
    PackEntry e = classify_entry(s.m_filename, s.m_is_directory, mode, s.m_method,
                                 s.m_comp_size, s.m_uncomp_size);
    if (e.use == EntryUse::Refuse) {
      out->error = e.why;
      return false;
    }
    if (e.use == EntryUse::Skip) {
      if (!s.m_is_directory)
        ++out->skipped;
      continue;
    }
    if (e.use == EntryUse::Theme && ++themes > 1) {
      out->error = "The pack holds theme.ztheme twice.";
      return false;
    }
    if (e.use == EntryUse::Asset) {
      bool twice = false;
      for (const Planned &p : plan)
        twice |= p.entry.use == EntryUse::Asset && p.entry.kind == e.kind && p.entry.file == e.file;
      if (twice) {
        ++out->skipped;
        continue;
      }
      total += s.m_uncomp_size;
    }
    plan.push_back({i, std::move(e), s.m_uncomp_size});
  }
  if (!themes) {
    out->error = "The pack has no theme.ztheme.";
    return false;
  }
  if (mkdir(staging.c_str(), 0777) != 0 && errno != EEXIST) {
    out->error = "The console could not make a temporary folder.";
    return false;
  }
  if (free_bytes(staging) < total + 256 * kMiB) {
    out->error = "no_space";
    return false;
  }
  for (const Planned &p : plan) {
    Fd sink;
    sink.limit = p.size;
    if (p.entry.use != EntryUse::Asset) {
      std::string *text = p.entry.use == EntryUse::Theme ? &out->theme_text : nullptr;
      std::string info;
      sink.text = text ? text : &info;
      if (!mz_zip_reader_extract_to_callback(&r.zip, p.index, write_at, &sink, 0)) {
        out->error = "An entry of the pack is damaged.";
        return false;
      }
      if (!text) {
        cJSON *root = onion_cjson::parse_exact(info.data(), info.size());
        const cJSON *name = onion_cjson::item(root, "name");
        if (cJSON_IsString(name))
          out->info_name = name->valuestring;
        cJSON_Delete(root);
      }
      continue;
    }
    const std::string dir = staging + "/" + p.entry.kind->name;
    if (mkdir(dir.c_str(), 0777) != 0 && errno != EEXIST) {
      out->error = "The console could not make a temporary folder.";
      return false;
    }
    sink.fd = open((dir + "/" + p.entry.file).c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
    if (sink.fd < 0) {
      out->error = "The console could not write a file of the pack.";
      return false;
    }
    const bool good = mz_zip_reader_extract_to_callback(&r.zip, p.index, write_at, &sink, 0);
    const bool synced = good && fsync(sink.fd) == 0;
    close(sink.fd);
    if (!synced) {
      out->error = sink.err == ENOSPC ? "no_space" : "An entry of the pack is damaged.";
      return false;
    }
    out->assets.push_back({p.entry.kind, p.entry.file, p.entry.original});
  }
  return true;
}

bool write_pack(const AkThemes::Theme &theme, const std::string &root,
                const std::string &data_root, const std::string &zip_path, Packed *out) {
  AkThemes::Theme copy = theme;
  struct File {
    std::string entry, path;
  };
  std::vector<File> files;
  const auto add = [&](const char *kind, const std::string &path) {
    const std::string entry = std::string("assets/") + kind + "/" + base_name(path);
    for (const File &f : files)
      if (f.entry == entry)
        return;
    files.push_back({entry, path});
  };
  for (const AkThemes::Field &field : AkThemes::Fields()) {
    if (field.type != AkThemes::Type::File || field.asset == Asset::None ||
        field.asset == Asset::Avatars)
      continue;
    const std::string value = theme.Str(field.key);
    if (value.empty())
      continue;
    /* a system icon name ('game', 'l1') is no file: nothing to pack, and the
       name stays (Themes r2 integrate: it was blanked with unused features) */
    if (field.asset == Asset::Icons && value.find('.') == std::string::npos)
      continue;
    if (!pack_used(theme, field.key)) {
      std::string ignored;
      copy.Set(field.key, "''", &ignored); /* left out: not named in the pack's text either */
      continue;
    }
    /* Themes r2 (F1): only a media file ResolveFile accepts, of a type and
       size the kind takes */
    const std::string path = AkThemes::Store::ResolveFile(root, data_root, theme.name, field.asset, value);
    const Kind *kind = find_kind(kind_name(field.asset));
    const uint64_t cap = kind && !path.empty() ? asset_cap(*kind, extension(path)) : 0;
    struct stat st {};
    if (!cap || lstat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) ||
        static_cast<uint64_t>(st.st_size) > cap) {
      ++out->missing;
      continue;
    }
    add(kind_name(field.asset), path);
    if (field.asset == Asset::Fonts) { /* its -Bold / -Italic files (Zhi's packAssets) */
      std::string stem = base_name(path);
      stem = stem.substr(0, stem.find_last_of('.'));
      for (const char *tail : {"-Regular", "-Roman"})
        if (ends_with(stem, tail))
          stem.resize(stem.size() - std::strlen(tail));
      const std::string dir = path.substr(0, path.find_last_of('/'));
      if (DIR *d = opendir(dir.c_str())) {
        while (const dirent *e = readdir(d)) {
          const std::string name = e->d_name;
          const uint64_t font_cap = asset_cap(*find_kind("fonts"), extension(name));
          struct stat sibling {};
          if (name.compare(0, stem.size() + 1, stem + "-") == 0 && AkThemes::ValidAssetName(name) &&
              font_cap && lstat((dir + "/" + name).c_str(), &sibling) == 0 &&
              S_ISREG(sibling.st_mode) && static_cast<uint64_t>(sibling.st_size) <= font_cap)
            add("fonts", dir + "/" + name);
        }
        closedir(d);
      }
    }
  }

  const std::string text = AkThemes::Serialize(copy, true);
  cJSON *info = cJSON_CreateObject();
  cJSON_AddNumberToObject(info, "format", 1);
  cJSON_AddStringToObject(info, "name", theme.name.c_str());
  cJSON_AddStringToObject(info, "zhithemes", "compatible");
  char made[32];
  const time_t now = time(nullptr);
  struct tm utc {};
  gmtime_r(&now, &utc);
  strftime(made, sizeof(made), "%Y-%m-%dT%H:%M:%SZ", &utc);
  cJSON_AddStringToObject(info, "made", made);
  cJSON *ours = cJSON_AddObjectToObject(info, "aniketos");
  cJSON_AddNumberToObject(ours, "format", 1);
  int our_fields = 0;
  for (const AkThemes::Field &field : AkThemes::Fields())
    our_fields += (field.flags & AkThemes::kOurs) ? 1 : 0;
  cJSON_AddNumberToObject(ours, "fields", our_fields);
  cJSON *list = cJSON_AddArrayToObject(info, "files");
  for (const File &f : files)
    cJSON_AddItemToArray(list, cJSON_CreateString(f.entry.c_str()));
  const std::string info_text = onion_cjson::print_owned(info, true);

  Fd sink;
  sink.fd = open(zip_path.c_str(), O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
  if (sink.fd < 0) {
    out->error = "The console could not make the pack file.";
    return false;
  }
  mz_zip_archive zip{};
  zip.m_pWrite = write_at;
  zip.m_pIO_opaque = &sink;
  bool good = mz_zip_writer_init_v2(&zip, 0, 0);
  good = good && mz_zip_writer_add_mem(&zip, "theme.ztheme", text.data(), text.size(), MZ_BEST_SPEED);
  good = good && mz_zip_writer_add_mem(&zip, "zhitheme.json", info_text.data(), info_text.size(), MZ_BEST_SPEED);
  for (const File &f : files) {
    if (!good)
      break;
    Fd in;
    in.fd = open(f.path.c_str(), O_RDONLY | O_NOFOLLOW);
    struct stat st {};
    if (in.fd < 0 || fstat(in.fd, &st) != 0 || !S_ISREG(st.st_mode)) {
      if (in.fd >= 0)
        close(in.fd);
      ++out->missing;
      continue;
    }
    /* pictures, videos and fonts are compressed already: stored, like Zhi's zipStore */
    good = mz_zip_writer_add_read_buf_callback(&zip, f.entry.c_str(), read_at, &in,
                                               static_cast<mz_uint64>(st.st_size), nullptr,
                                               nullptr, 0, MZ_NO_COMPRESSION, nullptr, 0,
                                               nullptr, 0);
    close(in.fd);
    if (good)
      ++out->files;
  }
  good = good && mz_zip_writer_finalize_archive(&zip);
  mz_zip_writer_end(&zip);
  good = good && fsync(sink.fd) == 0;
  close(sink.fd);
  if (!good) {
    unlink(zip_path.c_str());
    out->error = sink.err == ENOSPC ? "no_space" : "The pack could not be written.";
    return false;
  }
  return true;
}

} // namespace web::themes
