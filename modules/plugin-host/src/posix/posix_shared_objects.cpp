// SPDX-License-Identifier: AGPL-3.0-only
//
// 名前付きの共有メモリと合図の POSIX 実装と、そのファクトリー関数。

#include "posix/posix_shared_objects.h"

#include <cerrno>
#include <ctime>
#include <string>
#include <utility>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "vocroz/plugin_host/factories.h"

#include "detail/shared_object_name.h"

namespace vocroz::plugin_host {
namespace {

using common::make_unexpected;

// 作ったオブジェクトは自分のユーザーだけが開けるようにする。
constexpr mode_t kOwnerOnly = 0600;

[[nodiscard]] SharedObjectError error_of(int error) noexcept {
    switch (error) {
        case EEXIST:
            return SharedObjectError::kAlreadyExists;
        case ENOENT:
            return SharedObjectError::kNotFound;
        default:
            return SharedObjectError::kSystemError;
    }
}

}  // namespace

PosixSharedBlockMemory::PosixSharedBlockMemory(std::string name, std::span<std::byte> data,
                                               bool owner) noexcept
    : name_(std::move(name)), data_(data), owner_(owner) {}

PosixSharedBlockMemory::~PosixSharedBlockMemory() {
    ::munmap(data_.data(), data_.size());
    if (owner_) {
        ::shm_unlink(name_.c_str());
    }
}

std::span<std::byte> PosixSharedBlockMemory::bytes() const noexcept {
    return data_;
}

PosixBlockSignal::PosixBlockSignal(std::string name, sem_t* semaphore, bool owner) noexcept
    : name_(std::move(name)), semaphore_(semaphore), owner_(owner) {}

PosixBlockSignal::~PosixBlockSignal() {
    ::sem_close(semaphore_);
    if (owner_) {
        ::sem_unlink(name_.c_str());
    }
}

void PosixBlockSignal::notify() noexcept VOCROZ_NONBLOCKING {
    // 待つ側が遅れて合図が溜まっても、待つ側は番号で届いたブロックを数えるので害はない。
    // 上限（SEM_VALUE_MAX）に達したときの失敗は無視する。
    (void)::sem_post(semaphore_);
}

bool PosixBlockSignal::wait_for(std::chrono::milliseconds timeout) noexcept {
    timespec deadline{};
    if (::clock_gettime(CLOCK_REALTIME, &deadline) != 0) {
        return false;
    }
    const auto total_ns = static_cast<long long>(deadline.tv_nsec) +
                          std::chrono::duration_cast<std::chrono::nanoseconds>(timeout).count();
    deadline.tv_sec += static_cast<time_t>(total_ns / 1'000'000'000LL);
    deadline.tv_nsec = static_cast<long>(total_ns % 1'000'000'000LL);
    while (::sem_timedwait(semaphore_, &deadline) != 0) {
        if (errno != EINTR) {
            return false;
        }
    }
    return true;
}

common::Result<std::unique_ptr<SharedBlockMemory>, SharedObjectError> make_shared_block_memory(
    std::string_view name, std::size_t bytes, SharedObjectMode mode) {
    if (!detail::is_valid_shared_object_name(name) || bytes == 0) {
        return make_unexpected(SharedObjectError::kInvalidName);
    }
    std::string path = "/vocroz-" + std::string(name);
    const bool create = mode == SharedObjectMode::kCreate;
    const int flags = create ? (O_CREAT | O_EXCL | O_RDWR) : O_RDWR;
    const int fd = ::shm_open(path.c_str(), flags, kOwnerOnly);
    if (fd < 0) {
        return make_unexpected(error_of(errno));
    }
    if (create && ::ftruncate(fd, static_cast<off_t>(bytes)) != 0) {
        const int error = errno;
        ::close(fd);
        ::shm_unlink(path.c_str());
        return make_unexpected(error_of(error));
    }
    if (!create) {
        struct stat info {};
        if (::fstat(fd, &info) != 0 || static_cast<std::size_t>(info.st_size) < bytes) {
            ::close(fd);
            return make_unexpected(SharedObjectError::kSystemError);
        }
    }
    void* data = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (data == MAP_FAILED) {
        if (create) {
            ::shm_unlink(path.c_str());
        }
        return make_unexpected(SharedObjectError::kSystemError);
    }
    return std::unique_ptr<SharedBlockMemory>(std::make_unique<PosixSharedBlockMemory>(
        std::move(path), std::span(static_cast<std::byte*>(data), bytes), create));
}

common::Result<std::unique_ptr<BlockSignal>, SharedObjectError> make_block_signal(
    std::string_view name, SharedObjectMode mode) {
    if (!detail::is_valid_shared_object_name(name)) {
        return make_unexpected(SharedObjectError::kInvalidName);
    }
    std::string path = "/vocroz-" + std::string(name);
    const bool create = mode == SharedObjectMode::kCreate;
    sem_t* semaphore = create ? ::sem_open(path.c_str(), O_CREAT | O_EXCL, kOwnerOnly, 0U)
                              : ::sem_open(path.c_str(), 0);
    if (semaphore == SEM_FAILED) {
        return make_unexpected(error_of(errno));
    }
    return std::unique_ptr<BlockSignal>(
        std::make_unique<PosixBlockSignal>(std::move(path), semaphore, create));
}

}  // namespace vocroz::plugin_host
