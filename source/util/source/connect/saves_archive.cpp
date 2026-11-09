/* Save game zips, see connect/saves_archive.hpp. */
#include "connect/saves_archive.hpp"

#include <miniz.h>

#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>

namespace web::saves {
namespace {

bool is_link(const mz_zip_archive_file_stat &st) {
  return (static_cast<mode_t>(st.m_external_attr >> 16) & S_IFMT) == S_IFLNK;
}

/* Opens @path and plans it; the archive stays open on success. */
bool open_checked(mz_zip_archive *zip, const std::string &path, const std::string &title,
                  bool ps4_target, remote_saves::Plan *plan, std::string *error) {
  if (!mz_zip_reader_init_file(zip, path.c_str(), 0)) {
    *error = "This is not a zip file, or it is damaged.";
    return false;
  }
  const mz_uint count = mz_zip_reader_get_num_files(zip);
  std::vector<remote_saves::Entry> entries;
  for (mz_uint i = 0; i < count && i <= remote_saves::kMaxEntries; ++i) {
    mz_zip_archive_file_stat st {};
    if (!mz_zip_reader_file_stat(zip, i, &st)) {
      *error = "The zip's file list is damaged.";
      mz_zip_reader_end(zip);
      return false;
    }
    remote_saves::Entry e;
    e.name = st.m_filename;
    e.size = st.m_uncomp_size;
    e.dir = st.m_is_directory;
    e.link = is_link(st);
    e.encrypted = st.m_is_encrypted;
    e.supported = st.m_is_supported;
    entries.push_back(std::move(e));
  }
  *plan = remote_saves::plan_zip(entries, title, ps4_target);
  if (!plan->error.empty()) {
    *error = plan->error;
    mz_zip_reader_end(zip);
    return false;
  }
  return true;
}

} // namespace

bool write_zip(const std::string &zip_path, const std::string &dir, const std::string &title,
               const std::vector<std::string> &names, const std::string &manifest,
               Progress progress, void *user, std::string *error) {
  const std::string part = zip_path + ".part";
  mz_zip_archive zip {};
  if (!mz_zip_writer_init_file(&zip, part.c_str(), 0)) {
    *error = "The backup file could not be made.";
    return false;
  }
  bool good = mz_zip_writer_add_mem(&zip, remote_saves::kManifest, manifest.data(),
                                    manifest.size(), MZ_NO_COMPRESSION);
  uint64_t done = 0;
  for (size_t i = 0; good && i < names.size(); ++i) {
    const std::string src = dir + "/" + names[i];
    struct stat st {};
    good = stat(src.c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
           mz_zip_writer_add_file(&zip, (title + "/" + names[i]).c_str(), src.c_str(), nullptr, 0,
                                  MZ_NO_COMPRESSION);
    if (!good)
      *error = "Could not copy " + names[i] + ".";
    done += static_cast<uint64_t>(st.st_size);
    if (good && progress)
      progress(done, user);
  }
  if (good && !mz_zip_writer_finalize_archive(&zip)) {
    *error = "The backup file could not be finished (is /data full?).";
    good = false;
  }
  mz_zip_writer_end(&zip);
  if (good && rename(part.c_str(), zip_path.c_str()) != 0) {
    *error = "The backup file could not be saved.";
    good = false;
  }
  if (!good)
    (void)unlink(part.c_str());
  return good;
}

bool check_zip(const std::string &zip_path, const std::string &title, bool ps4_target,
               remote_saves::Plan *plan, std::string *manifest, std::string *error) {
  mz_zip_archive zip {};
  if (!open_checked(&zip, zip_path, title, ps4_target, plan, error))
    return false;
  manifest->clear();
  bool good = true;
  if (plan->manifest >= 0) {
    size_t size = 0;
    void *data = mz_zip_reader_extract_to_heap(&zip, static_cast<mz_uint>(plan->manifest), &size, 0);
    if (data && size <= remote_saves::kMaxManifest)
      manifest->assign(static_cast<const char *>(data), size);
    else {
      *error = "The zip's aniketos-save.json could not be read.";
      good = false;
    }
    mz_free(data);
  }
  mz_zip_reader_end(&zip);
  return good;
}

bool extract_zip(const std::string &zip_path, const std::string &title, bool ps4_target,
                 const std::string &dest_dir, Progress progress, void *user,
                 std::vector<std::string> *names, std::string *error) {
  names->clear();
  mz_zip_archive zip {};
  remote_saves::Plan plan;
  if (!open_checked(&zip, zip_path, title, ps4_target, &plan, error))
    return false;
  uint64_t done = 0;
  bool good = true;
  for (size_t i = 0; good && i < plan.files.size(); ++i) {
    const std::string dest = dest_dir + "/" + plan.names[i];
    if (!mz_zip_reader_extract_to_file(&zip, static_cast<mz_uint>(plan.files[i]), dest.c_str(), 0)) {
      (void)unlink(dest.c_str());
      *error = "Could not unpack " + plan.names[i] + " (damaged zip or the disk is full).";
      good = false;
      break;
    }
    names->push_back(plan.names[i]);
    mz_zip_archive_file_stat st {};
    if (mz_zip_reader_file_stat(&zip, static_cast<mz_uint>(plan.files[i]), &st))
      done += st.m_uncomp_size;
    if (progress)
      progress(done, user);
  }
  mz_zip_reader_end(&zip);
  return good;
}

} // namespace web::saves
