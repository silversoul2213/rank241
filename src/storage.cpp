#include "rank241/storage.hpp"

#include <limits>

#include "storage_format.hpp"

namespace rank241 {
namespace {

using namespace storage;

constexpr auto metadata_name = "settings.r241";
constexpr auto snapshot_name = "snapshot.r241";
constexpr auto wal_name = "wal.r241";
constexpr auto snapshot_temp = "snapshot.tmp";
constexpr auto wal_temp = "wal.tmp";

void read_required(const File& file, std::span<Byte> data, std::string_view code, std::uint64_t offset) {
    if (read_bytes(file, data) != data.size()) {
        throw StorageError(std::string(code), "Unexpected end of storage file", offset);
    }
}

std::uint32_t settings_crc(const Bytes& metadata) {
    return crc32c(std::span(metadata).first(metadata_size - checksum_size));
}

void apply_recovered(Collection& rows, Operation operation, std::uint64_t offset, std::string_view code) {
    Result<Mutation> result = std::holds_alternative<Record>(operation)
        ? rows.upsert(std::get<Record>(std::move(operation))) : rows.erase(std::get<Id>(operation));
    if (const auto* error = std::get_if<Status>(&result)) {
        throw StorageError(std::string(code), std::string(error->message), offset);
    }
    if (!std::get<Mutation>(result).changed) {
        throw StorageError(std::string(code), "Stored erase refers to a missing row", offset);
    }
}

void read_snapshot(const File& directory, const Bytes& metadata, Collection& rows) {
    const auto file = open_file(directory, snapshot_name, O_RDONLY, true);
    if (file.fd() < 0) return;
    const auto size = file.size();
    if (size < snapshot_header_size + checksum_size) {
        throw StorageError("invalid_snapshot", "Truncated snapshot", 0);
    }
    std::array<Byte, snapshot_header_size> header;
    read_required(file, header, "invalid_snapshot", 0);
    Cursor cursor(header, "invalid_snapshot", 0);
    cursor.magic("R241SNAP");
    if (!std::ranges::equal(cursor.take(metadata_size), metadata)) {
        cursor.fail("Snapshot settings do not match the directory");
    }
    const auto sequence = cursor.get<std::uint64_t>();
    const auto count = cursor.get<std::uint64_t>();
    const auto record_minimum = 14 + 4 * rows.settings().dimensions;
    if (count > sequence || count > std::numeric_limits<Slot>::max() ||
        count > (size - snapshot_header_size - checksum_size) / record_minimum) {
        cursor.fail("Snapshot record count exceeds its size or sequence");
    }
    Crc32c checksum;
    checksum.update(header);
    std::uint64_t offset = snapshot_header_size;
    std::optional<Id> previous;
    for (std::uint64_t i = 0; i < count; ++i) {
        std::array<Byte, 4> length;
        read_required(file, length, "invalid_snapshot", offset);
        checksum.update(length);
        const auto payload_size = Cursor(length, "invalid_snapshot", offset).get<std::uint32_t>();
        offset += length.size();
        if (payload_size < record_minimum - length.size() || payload_size > maximum_payload ||
            offset > size - checksum_size || payload_size > size - checksum_size - offset) {
            throw StorageError("invalid_snapshot", "Invalid snapshot row length", offset - length.size());
        }
        Bytes bytes(payload_size);
        read_required(file, bytes, "invalid_snapshot", offset);
        checksum.update(bytes);
        auto row = decode_operation(bytes, rows.settings().dimensions, offset, "invalid_snapshot");
        const auto* record = std::get_if<Record>(&row);
        if (!record || (previous && record->id <= *previous)) {
            throw StorageError("invalid_snapshot", "Snapshot rows must be upserts in ascending ID order", offset);
        }
        previous = record->id;
        apply_recovered(rows, std::move(row), offset, "invalid_snapshot");
        offset += bytes.size();
    }
    std::array<Byte, checksum_size> trailer;
    read_required(file, trailer, "invalid_snapshot", offset);
    if (size - offset != checksum_size ||
        Cursor(trailer, "invalid_snapshot", offset).get<std::uint32_t>() != checksum.finish() ||
        !rows.restore_sequence(sequence)) {
        throw StorageError("invalid_snapshot", "Snapshot checksum, size or sequence mismatch", offset);
    }
}

} // namespace

StorageError::StorageError(std::string error_code, std::string message, std::optional<std::uint64_t> position)
    : std::runtime_error(std::move(message)), code(std::move(error_code)), offset(position) {}

std::string_view name(StoragePoint point) noexcept {
    switch (point) {
    case StoragePoint::before_append: return "before_append";
    case StoragePoint::partial_append: return "partial_append";
    case StoragePoint::after_append: return "after_append";
    case StoragePoint::after_sync: return "after_sync";
    case StoragePoint::after_apply: return "after_apply";
    case StoragePoint::snapshot_synced: return "snapshot_synced";
    case StoragePoint::snapshot_renamed: return "snapshot_renamed";
    case StoragePoint::snapshot_published: return "snapshot_published";
    case StoragePoint::wal_replacement_synced: return "wal_replacement_synced";
    case StoragePoint::wal_replacement_renamed: return "wal_replacement_renamed";
    case StoragePoint::wal_replacement_published: return "wal_replacement_published";
    }
    return "unknown";
}

struct Journal::Impl {
    std::filesystem::path path;
    File directory;
    File lock;
    File wal;
    DatabaseSettings settings;
    Bytes metadata;
    StorageObserver observer;
    StorageStats evidence;
    std::uint64_t sequence = 0;
    bool ready = false;
    bool faulted = false;

    void signal(StoragePoint point, std::uint64_t seq) const {
        if (observer) observer(point, seq);
    }

    void verify_session(const Collection& collection) const {
        if (!ready || faulted) {
            throw StorageError("reopen_required", "Journal must be recovered or reopened before another write");
        }
        if (sequence != collection.sequence() || settings.collection.dimensions != collection.settings().dimensions ||
            settings.collection.metric != collection.settings().metric) {
            throw StorageError("wrong_snapshot", "Collection does not match the journal sequence or settings");
        }
    }

    void append(std::span<const Byte> payload, std::uint64_t seq) {
        try {
            const auto frame = encode_frame(payload, seq);
            signal(StoragePoint::before_append, seq);
            if (observer) {
                const auto first = frame.size() / 2;
                write_bytes(wal, std::span(frame).first(first));
                signal(StoragePoint::partial_append, seq);
                write_bytes(wal, std::span(frame).subspan(first));
            } else {
                write_bytes(wal, frame);
            }
            signal(StoragePoint::after_append, seq);
            (void)storage::sync(wal);
            signal(StoragePoint::after_sync, seq);
        } catch (...) {
            faulted = true;
            throw;
        }
    }

    void applied(std::uint64_t seq) {
        sequence = seq;
        try {
            signal(StoragePoint::after_apply, seq);
        } catch (...) {
            faulted = true;
            throw;
        }
    }
};

Journal::Journal(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
Journal::Journal(Journal&&) noexcept = default;
Journal& Journal::operator=(Journal&&) noexcept = default;
Journal::~Journal() = default;

void Journal::create(const std::filesystem::path& path, DatabaseSettings settings) {
    if (settings.collection.dimensions == 0 || settings.collection.dimensions > max_dimensions ||
        (settings.collection.metric != Metric::l2sq && settings.collection.metric != Metric::cosine) ||
        validate_graph_config(settings.graph)) {
        throw StorageError("invalid_metadata", "Cannot initialize unsupported settings");
    }
    const auto parent = path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
    std::error_code error;
    std::filesystem::create_directories(parent, error);
    if (error) throw StorageError("create_directory", error.message());
    if (!std::filesystem::create_directory(path, error)) {
        throw StorageError("create_directory", error ? error.message() : "Database directory already exists");
    }
    const auto directory = open_directory(path);
    const auto lock = lock_directory(directory, true);
    const auto data = encode_metadata(settings);
    const auto wal = open_file(directory, wal_name, O_WRONLY | O_CREAT | O_EXCL);
    write_bytes(wal, encode_log_header(0, settings_crc(data)));
    (void)storage::sync(wal);
    const auto tmp = temporary(directory, "settings.tmp");
    write_bytes(tmp, data);
    (void)storage::sync(tmp);
    storage::rename(directory, "settings.tmp", metadata_name);
    (void)storage::sync(directory, true);
    (void)storage::sync(open_directory(parent), true);
}

Journal Journal::open(const std::filesystem::path& path, StorageObserver observer) {
    auto directory = open_directory(path);
    auto lock = lock_directory(directory, false);
    const auto metadata_file = open_file(directory, metadata_name, O_RDONLY);
    if (metadata_file.size() != metadata_size) {
        throw StorageError("invalid_metadata", "Collection settings have an incompatible length", 0);
    }
    Bytes bytes(metadata_size);
    read_required(metadata_file, bytes, "invalid_metadata", 0);
    const auto settings = decode_metadata(bytes);
    auto wal = open_file(directory, wal_name, O_RDWR | O_APPEND);
    (void)wal.size();
    return Journal(std::make_unique<Impl>(Impl{path, std::move(directory), std::move(lock),
        std::move(wal), settings, std::move(bytes), std::move(observer), {}, 0, false, false}));
}

const DatabaseSettings& Journal::settings() const noexcept { return impl_->settings; }
const std::filesystem::path& Journal::path() const noexcept { return impl_->path; }

Collection Journal::recover() {
    auto& state = *impl_;
    if (state.ready || state.faulted) {
        throw StorageError("reopen_required", "Recovery uses a newly opened journal");
    }
    // An unsuccessful recovery leaves this instance closed to writes.
    state.faulted = true;
    Collection rows(state.settings.collection);
    read_snapshot(state.directory, state.metadata, rows);
    const auto snapshot_sequence = rows.sequence();
    std::array<Byte, log_header_size> log_header;
    read_required(state.wal, log_header, "invalid_wal_header", 0);
    Cursor header(log_header, "invalid_wal_header", 0);
    header.magic("R241LOG1");
    auto preceding = header.get<std::uint64_t>();
    const auto metadata_checksum = header.get<std::uint32_t>();
    const auto log_checksum = header.get<std::uint32_t>();
    if (preceding > snapshot_sequence || metadata_checksum != settings_crc(state.metadata) ||
        log_checksum != crc32c(std::span(log_header).first(log_header_size - checksum_size))) {
        header.fail("WAL header does not match its settings, snapshot or checksum");
    }

    std::uint64_t offset = log_header_size;
    const auto size = state.wal.size();
    while (offset < size) {
        std::array<Byte, frame_header_size> frame_header;
        if (read_bytes(state.wal, frame_header) != frame_header.size()) break;
        Cursor frame(frame_header, "invalid_wal_frame", offset);
        frame.magic("R241");
        if (frame.get<std::uint16_t>() != storage_version || frame.get<std::uint16_t>() != 0) {
            frame.fail("Unsupported WAL frame version or flags");
        }
        const auto sequence = frame.get<std::uint64_t>();
        const auto length = frame.get<std::uint32_t>();
        const auto frame_checksum = frame.get<std::uint32_t>();
        if (frame_checksum != crc32c(std::span(frame_header).first(frame_header_size - checksum_size)) ||
            length < 9 || length > maximum_payload) {
            frame.fail("WAL header checksum or length is invalid");
        }
        if (preceding == std::numeric_limits<std::uint64_t>::max() || sequence != preceding + 1) {
            throw StorageError("wal_sequence_gap", "WAL sequences must be consecutive", offset);
        }
        Bytes payload(length);
        std::array<Byte, checksum_size> trailer;
        if (read_bytes(state.wal, payload) != payload.size() ||
            read_bytes(state.wal, trailer) != trailer.size()) break;
        if (Cursor(trailer, "invalid_wal_frame", offset).get<std::uint32_t>() != crc32c(payload)) {
            throw StorageError("wal_payload_checksum", "Complete WAL payload checksum mismatch", offset);
        }
        auto operation = decode_operation(payload, rows.settings().dimensions,
                                          offset + frame_header_size, "invalid_wal_payload");
        if (sequence > snapshot_sequence) {
            apply_recovered(rows, std::move(operation), offset, "invalid_wal_payload");
            ++state.evidence.replayed_frames;
        } else if (const auto* record = std::get_if<Record>(&operation)) {
            const auto valid = rows.validate_vector(record->vector);
            if (const auto* error = std::get_if<Status>(&valid)) {
                throw StorageError("invalid_wal_payload", std::string(error->message), offset);
            }
        }
        preceding = sequence;
        offset += frame_header_size + payload.size() + checksum_size;
    }
    if (preceding < snapshot_sequence || rows.sequence() != preceding) {
        throw StorageError("wal_snapshot_mismatch", "Verified WAL prefix ends before the installed snapshot", offset);
    }
    if (offset != size) {
        storage::truncate(state.wal, offset);
        (void)storage::sync(state.wal);
        state.evidence.truncated_tail_bytes = size - offset;
    }
    state.sequence = rows.sequence();
    state.faulted = false;
    state.ready = true;
    return rows;
}

Result<Mutation> Journal::upsert(Collection& collection, Record record) {
    impl_->verify_session(collection);
    const CommitUpsert commit = [&](const Record& row, std::uint64_t sequence) {
        impl_->append(encode_upsert(row.id, row.vector, row.tags), sequence);
    };
    auto result = collection.upsert(std::move(record), &commit);
    if (const auto* mutation = std::get_if<Mutation>(&result)) impl_->applied(mutation->sequence);
    return result;
}

Result<Mutation> Journal::erase(Collection& collection, Id id) {
    impl_->verify_session(collection);
    const CommitErase commit = [&](Id record, std::uint64_t sequence) {
        impl_->append(encode_erase(record), sequence);
    };
    auto result = collection.erase(id, &commit);
    if (const auto* mutation = std::get_if<Mutation>(&result); mutation && mutation->changed) {
        impl_->applied(mutation->sequence);
    }
    return result;
}

StorageStats Journal::stats() const {
    auto stats = impl_->evidence;
    stats.wal_bytes = impl_->wal.size();
    const auto snapshot = open_file(impl_->directory, snapshot_name, O_RDONLY, true);
    if (snapshot.fd() >= 0) stats.snapshot_bytes = snapshot.size();
    return stats;
}

void Journal::checkpoint(const Collection& collection) {
    auto& state = *impl_;
    state.verify_session(collection);
    try {
        const auto sequence = state.sequence;
        const auto snapshot = temporary(state.directory, snapshot_temp);
        Crc32c checksum;
        const auto write_snapshot = [&](std::span<const Byte> bytes) {
            write_bytes(snapshot, bytes);
            checksum.update(bytes);
        };
        Bytes header;
        header.reserve(snapshot_header_size);
        put_text(header, "R241SNAP");
        header.insert(header.end(), state.metadata.begin(), state.metadata.end());
        put(header, sequence);
        put(header, static_cast<std::uint64_t>(collection.size()));
        write_snapshot(header);
        for (const Slot slot : collection.ordered_live_slots()) {
            const auto& row = collection.row(slot);
            const auto record = encode_upsert(row.id, collection.vector(slot), row.tags);
            Bytes length;
            put(length, static_cast<std::uint32_t>(record.size()));
            write_snapshot(length);
            write_snapshot(record);
        }
        Bytes trailer;
        put(trailer, checksum.finish());
        write_bytes(snapshot, trailer);
        (void)storage::sync(snapshot);
        state.signal(StoragePoint::snapshot_synced, sequence);
        storage::rename(state.directory, snapshot_temp, snapshot_name);
        state.signal(StoragePoint::snapshot_renamed, sequence);
        state.evidence.directory_sync &= storage::sync(state.directory, true);
        state.signal(StoragePoint::snapshot_published, sequence);

        const auto replacement = temporary(state.directory, wal_temp);
        write_bytes(replacement, encode_log_header(sequence, settings_crc(state.metadata)));
        (void)storage::sync(replacement);
        state.signal(StoragePoint::wal_replacement_synced, sequence);
        storage::rename(state.directory, wal_temp, wal_name);
        state.signal(StoragePoint::wal_replacement_renamed, sequence);
        state.evidence.directory_sync &= storage::sync(state.directory, true);
        state.signal(StoragePoint::wal_replacement_published, sequence);
        state.wal = open_file(state.directory, wal_name, O_RDWR | O_APPEND);
    } catch (...) {
        state.faulted = true;
        throw;
    }
}

void Journal::poison() noexcept { impl_->faulted = true; }

} // namespace rank241
