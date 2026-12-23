#pragma once

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <span>
#include <system_error>
#include <utility>

#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include "rank241/storage.hpp"

namespace rank241::storage {

using Byte = std::uint8_t;
using Bytes = std::vector<Byte>;

[[noreturn]] inline void io_error(std::string code, std::string context) {
    const int status = errno;
    throw StorageError(std::move(code), std::move(context) + ": " +
        std::error_code(status, std::generic_category()).message());
}

class File {
public:
    explicit File(int descriptor = -1) noexcept : fd_(descriptor) {}
    ~File() { if (fd_ >= 0) (void)::close(fd_); }
    File(File&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
    File& operator=(File&& other) noexcept {
        if (this != &other) {
            if (fd_ >= 0) (void)::close(fd_);
            fd_ = std::exchange(other.fd_, -1);
        }
        return *this;
    }
    [[nodiscard]] int fd() const noexcept { return fd_; }
    [[nodiscard]] std::uint64_t size() const {
        struct stat bounds {};
        if (::fstat(fd_, &bounds) != 0) io_error("stat_failed", "stat storage file");
        if (!S_ISREG(bounds.st_mode) || bounds.st_size < 0) {
            throw StorageError("invalid_file", "Storage data must be a regular file");
        }
        return static_cast<std::uint64_t>(bounds.st_size);
    }
private:
    int fd_;
};

inline File open_directory(const std::filesystem::path& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) io_error("open_directory", "open " + path.string());
    return File(fd);
}

inline File open_file(const File& directory, const char* name, int flags, bool missing_ok = false) {
    const int fd = ::openat(directory.fd(), name, flags | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0 && !(missing_ok && errno == ENOENT)) io_error("open_storage_file", "open " + std::string(name));
    return File(fd);
}

inline File lock_directory(const File& directory, bool initialize) {
    auto lock = open_file(directory, "LOCK", O_RDWR | (initialize ? O_CREAT | O_EXCL : 0));
    (void)lock.size();
    if (::flock(lock.fd(), LOCK_EX | LOCK_NB) != 0) io_error("database_locked", "acquire exclusive lock");
    return lock;
}

inline File temporary(const File& directory, const char* name) {
    if (::unlinkat(directory.fd(), name, 0) != 0 && errno != ENOENT) {
        io_error("remove_temporary", "clear temporary " + std::string(name));
    }
    return open_file(directory, name, O_WRONLY | O_CREAT | O_EXCL);
}

inline std::size_t read_bytes(const File& file, std::span<Byte> bytes) {
    std::size_t read = 0;
    while (read < bytes.size()) {
        const auto result = ::read(file.fd(), bytes.data() + read, bytes.size() - read);
        if (result < 0 && errno == EINTR) continue;
        if (result < 0) io_error("read_failed", "read storage file");
        if (result == 0) break;
        read += static_cast<std::size_t>(result);
    }
    return read;
}

inline void write_bytes(const File& file, std::span<const Byte> bytes) {
    while (!bytes.empty()) {
        const auto result = ::write(file.fd(), bytes.data(), bytes.size());
        if (result < 0 && errno == EINTR) continue;
        if (result < 0) io_error("write_failed", "write storage file");
        if (result == 0) throw StorageError("write_failed", "Write returned zero bytes");
        bytes = bytes.subspan(static_cast<std::size_t>(result));
    }
}

inline bool sync(const File& file, bool directory = false) {
    while (::fsync(file.fd()) != 0) {
        if (errno == EINTR) continue;
        if (directory && (errno == EINVAL || errno == ENOTSUP)) return false;
        io_error("sync_failed", "fsync storage file");
    }
    return true;
}

inline void rename(const File& directory, const char* original, const char* installed) {
    if (::renameat(directory.fd(), original, directory.fd(), installed) != 0) {
        io_error("publish_failed", "rename " + std::string(installed));
    }
}

inline void truncate(const File& file, std::uint64_t offset) {
    if (::ftruncate(file.fd(), static_cast<off_t>(offset)) != 0) {
        io_error("truncate_failed", "truncate incomplete WAL tail");
    }
}

} // namespace rank241::storage
