#pragma once

#include <filesystem>
#include <memory>
#include <stdexcept>

#include "rank241/hnsw.hpp"

namespace rank241 {

struct DatabaseSettings {
    Settings collection;
    GraphConfig graph;
};

struct StorageError : std::runtime_error {
    StorageError(std::string code, std::string message, std::optional<std::uint64_t> offset = {});
    std::string code;
    std::optional<std::uint64_t> offset;
};

enum class StoragePoint {
    before_append, partial_append, after_append, after_sync, after_apply,
    snapshot_synced, snapshot_renamed, snapshot_published,
    wal_replacement_synced, wal_replacement_renamed, wal_replacement_published,
};

[[nodiscard]] std::string_view name(StoragePoint point) noexcept;
using StorageObserver = std::function<void(StoragePoint, std::uint64_t)>;

struct StorageStats {
    std::uint64_t wal_bytes = 0;
    std::uint64_t snapshot_bytes = 0;
    std::uint64_t truncated_tail_bytes = 0;
    std::uint64_t replayed_frames = 0;
    bool directory_sync = true;
};

// Owns the directory lock and the open log for one serial session.
class Journal {
public:
    static void create(const std::filesystem::path& path, DatabaseSettings settings);
    static Journal open(const std::filesystem::path& path, StorageObserver observer = {});
    Journal(Journal&&) noexcept;
    Journal& operator=(Journal&&) noexcept;
    ~Journal();

    [[nodiscard]] const DatabaseSettings& settings() const noexcept;
    [[nodiscard]] const std::filesystem::path& path() const noexcept;
    [[nodiscard]] Collection recover();
    [[nodiscard]] Result<Mutation> upsert(Collection& collection, Record record);
    [[nodiscard]] Result<Mutation> erase(Collection& collection, Id id);
    [[nodiscard]] StorageStats stats() const;
    void checkpoint(const Collection& collection);
    void poison() noexcept;

private:
    struct Impl;
    explicit Journal(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

} // namespace rank241
