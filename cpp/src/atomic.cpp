// atomic.cpp — port of patcher/utils/atomic.py
#include "atomic.hpp"

#include <stdexcept>

#include "fileutil.hpp"

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#else
#include <filesystem>
#endif

namespace patcher {

static void validate_patch_params(const std::string& bdata, const std::vector<Patch>& patches) {
    for (const Patch& p : patches) {
        const std::string& fix = p.gate->fix;
        // Gate carries no original bytes; verify bounds against fix length.
        if (p.off + fix.size() > bdata.size()) {
            throw std::runtime_error("Patch offset out of bounds: offset=" + std::to_string(p.off) +
                                     ", patch_size=" + std::to_string(fix.size()) +
                                     ", file_size=" + std::to_string(bdata.size()));
        }
    }
}

void apply_patches_to_data(std::string& bdata, const std::vector<Patch>& patches) {
    validate_patch_params(bdata, patches);
    for (const Patch& p : patches) {
        const std::string& fix = p.gate->fix;
        for (std::size_t k = 0; k < fix.size(); ++k) bdata[p.off + k] = fix[k];
    }
}

#ifndef _WIN32
static void fsync_dir(const std::string& dirpath) {
    int flags = O_RDONLY;
#ifdef O_DIRECTORY
    flags |= O_DIRECTORY;
#endif
    int fd = ::open(dirpath.c_str(), flags);
    if (fd < 0) return;
    ::fsync(fd);
    ::close(fd);
}

void atomic_replace_posix(const std::string& path_in, const std::string& data,
                          const std::string& meta_source_in) {
    std::string path = path_abspath(path_in);
    if (path_islink(path)) throw std::runtime_error("Refusing to patch symlink");
    if (!path_isfile(path)) throw std::runtime_error("Target is not a regular file");

    std::string meta_source = meta_source_in.empty() ? path : meta_source_in;
    struct stat st{};
    if (::stat(meta_source.c_str(), &st) != 0)
        throw std::runtime_error("stat failed on meta source");

    std::string directory = path_dirname(path);
    std::string base = path_basename(path);
    std::string tmpl = directory + "/." + base + ".XXXXXX";
    std::vector<char> tmpbuf(tmpl.begin(), tmpl.end());
    tmpbuf.push_back('\0');

    int fd = ::mkstemp(tmpbuf.data());
    if (fd < 0) throw std::runtime_error("mkstemp failed");
    std::string tmp_path(tmpbuf.data());

    bool keep_tmp = true;
    try {
        std::size_t written = 0;
        while (written < data.size()) {
            ssize_t n = ::write(fd, data.data() + written, data.size() - written);
            if (n < 0) throw std::runtime_error("write to temp failed");
            written += static_cast<std::size_t>(n);
        }
        ::fsync(fd);
        // Preserve owner BEFORE chmod (chown can clear setuid/setgid).
        if (::fchown(fd, st.st_uid, st.st_gid) != 0) { /* may fail without privilege; ignored */ }
        ::fchmod(fd, st.st_mode & 07777);
        ::close(fd);
        fd = -1;

        if (::rename(tmp_path.c_str(), path.c_str()) != 0)
            throw std::runtime_error("atomic rename failed");
        keep_tmp = false;
        fsync_dir(directory);
    } catch (...) {
        if (fd >= 0) ::close(fd);
        if (keep_tmp) ::unlink(tmp_path.c_str());
        throw;
    }
}
#else
void atomic_replace_posix(const std::string& path, const std::string& data,
                          const std::string& meta_source) {
    (void)meta_source;
    std::string tmp = path + ".tmp-replace";
    if (!write_file(tmp, data)) throw std::runtime_error("write to temp failed");
    std::error_code ec;
    std::filesystem::rename(std::filesystem::path(tmp), std::filesystem::path(path), ec);
    if (ec) {
        std::filesystem::remove(std::filesystem::path(tmp), ec);
        throw std::runtime_error("atomic rename failed");
    }
}
#endif

}  // namespace patcher
