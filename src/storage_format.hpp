#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>

#include "storage_io.hpp"

namespace rank241::storage {

inline constexpr std::uint16_t storage_version = 1;
inline constexpr std::size_t metadata_size = 40;
inline constexpr std::size_t log_header_size = 24;
inline constexpr std::size_t frame_header_size = 24;
inline constexpr std::size_t snapshot_header_size = 64;
inline constexpr std::size_t checksum_size = 4;
inline constexpr std::size_t maximum_payload = 10 + 4 * max_dimensions + max_tags * (1 + max_tag_bytes);

inline constexpr auto crc_table = [] {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < table.size(); ++i) {
        auto crc = i;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1U) ? 0x82f63b78U : 0U);
        }
        table[i] = crc;
    }
    return table;
}();

class Crc32c {
public:
    void update(std::span<const Byte> bytes) noexcept {
        for (const auto byte : bytes) {
            value_ = (value_ >> 8) ^ crc_table[(value_ ^ byte) & 0xffU];
        }
    }
    [[nodiscard]] std::uint32_t finish() const noexcept { return value_ ^ 0xffffffffU; }
private:
    std::uint32_t value_ = 0xffffffffU;
};

inline std::uint32_t crc32c(std::span<const Byte> bytes) noexcept {
    Crc32c checksum;
    checksum.update(bytes);
    return checksum.finish();
}

template <std::unsigned_integral T>
void put(Bytes& out, T value) {
    for (std::size_t shift = 0; shift < sizeof(T) * 8; shift += 8) {
        out.push_back(static_cast<Byte>(value >> shift));
    }
}

inline void put_text(Bytes& out, std::string_view value) {
    out.insert(out.end(), value.begin(), value.end());
}

class Cursor {
public:
    Cursor(std::span<const Byte> data, std::string_view code, std::uint64_t offset)
        : data_(data), code_(code), offset_(offset) {}

    [[nodiscard]] std::span<const Byte> take(std::size_t size) {
        if (size > data_.size() - position_) fail("Record is shorter than its declared fields");
        const auto result = data_.subspan(position_, size);
        position_ += size;
        return result;
    }

    template <std::unsigned_integral T>
    [[nodiscard]] T get() {
        std::uint64_t result = 0;
        const auto bytes = take(sizeof(T));
        for (std::size_t i = 0; i < bytes.size(); ++i) {
            result |= static_cast<std::uint64_t>(bytes[i]) << (8 * i);
        }
        return static_cast<T>(result);
    }

    void magic(std::string_view expected) {
        const auto bytes = take(expected.size());
        if (!std::ranges::equal(bytes, expected)) fail("Unrecognized storage magic");
    }

    void require_end() const {
        if (position_ != data_.size()) fail("Unexpected trailing bytes in record");
    }

    [[noreturn]] void fail(std::string message) const {
        throw StorageError(std::string(code_), std::move(message), offset_ + position_);
    }

private:
    std::span<const Byte> data_;
    std::string_view code_;
    std::uint64_t offset_;
    std::size_t position_ = 0;
};

inline Bytes encode_metadata(DatabaseSettings config) {
    Bytes out;
    out.reserve(metadata_size);
    put_text(out, "R241META");
    put(out, storage_version);
    put(out, static_cast<Byte>(config.collection.metric == Metric::cosine));
    put(out, static_cast<Byte>(config.graph.diversify));
    put(out, static_cast<std::uint32_t>(config.collection.dimensions));
    put(out, static_cast<std::uint32_t>(config.graph.m));
    put(out, static_cast<std::uint32_t>(config.graph.ef_construction));
    put(out, graph_version);
    put(out, config.graph.seed);
    put(out, crc32c(out));
    return out;
}

inline DatabaseSettings decode_metadata(std::span<const Byte> bytes) {
    Cursor cursor(bytes, "invalid_metadata", 0);
    cursor.magic("R241META");
    if (cursor.get<std::uint16_t>() != storage_version) cursor.fail("Unsupported storage version");
    const auto metric = cursor.get<Byte>();
    const auto diversify = cursor.get<Byte>();
    const auto dimensions = cursor.get<std::uint32_t>();
    const auto m = cursor.get<std::uint32_t>();
    const auto breadth = cursor.get<std::uint32_t>();
    const auto algorithm = cursor.get<std::uint32_t>();
    const auto seed = cursor.get<std::uint64_t>();
    const auto checksum = cursor.get<std::uint32_t>();
    cursor.require_end();
    if (checksum != crc32c(bytes.first(metadata_size - checksum_size))) cursor.fail("Metadata checksum mismatch");
    if (metric > 1 || diversify > 1 || dimensions == 0 || dimensions > max_dimensions ||
        algorithm != graph_version) cursor.fail("Unsupported collection settings");
    const GraphConfig graph{m, breadth, seed, diversify != 0};
    if (validate_graph_config(graph)) cursor.fail("Invalid saved graph settings");
    return {{dimensions, metric == 0 ? Metric::l2sq : Metric::cosine}, graph};
}

inline Bytes encode_log_header(std::uint64_t base_sequence, std::uint32_t settings_checksum) {
    Bytes bytes;
    bytes.reserve(log_header_size);
    put_text(bytes, "R241LOG1");
    put(bytes, base_sequence);
    put(bytes, settings_checksum);
    put(bytes, crc32c(bytes));
    return bytes;
}

inline Bytes encode_upsert(Id id, std::span<const float> values, std::span<const std::string> tags) {
    Bytes bytes;
    bytes.reserve(10 + sizeof(float) * values.size() + tags.size());
    put(bytes, Byte{1});
    put(bytes, id);
    for (const auto value : values) put(bytes, std::bit_cast<std::uint32_t>(value));
    put(bytes, static_cast<Byte>(tags.size()));
    for (const auto& tag : tags) {
        put(bytes, static_cast<Byte>(tag.size()));
        put_text(bytes, tag);
    }
    return bytes;
}

inline Bytes encode_erase(Id id) {
    Bytes bytes;
    bytes.reserve(9);
    put(bytes, Byte{2});
    put(bytes, id);
    return bytes;
}

using Operation = std::variant<Record, Id>;

inline Operation decode_operation(std::span<const Byte> bytes, std::size_t dimensions,
                                  std::uint64_t offset, std::string_view code) {
    Cursor cursor(bytes, code, offset);
    const auto operation = cursor.get<Byte>();
    const auto id = cursor.get<Id>();
    if (id > max_id) cursor.fail("Stored ID is outside the supported range");
    if (operation == 2) {
        cursor.require_end();
        return id;
    }
    if (operation != 1) cursor.fail("Unsupported mutation opcode");
    Record record{id, {}, {}};
    record.vector.reserve(dimensions);
    for (std::size_t i = 0; i < dimensions; ++i) {
        record.vector.push_back(std::bit_cast<float>(cursor.get<std::uint32_t>()));
    }
    const auto count = cursor.get<Byte>();
    if (count > max_tags) cursor.fail("Stored tag count exceeds the format limit");
    record.tags.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        const auto raw = cursor.take(cursor.get<Byte>());
        const std::string tag(raw.begin(), raw.end());
        if (!valid_tag(tag) || std::ranges::find(record.tags, tag) != record.tags.end()) {
            cursor.fail("Stored tag is invalid or repeated");
        }
        record.tags.push_back(tag);
    }
    cursor.require_end();
    return record;
}

inline Bytes encode_frame(std::span<const Byte> payload, std::uint64_t sequence) {
    Bytes frame;
    frame.reserve(frame_header_size + payload.size() + checksum_size);
    put_text(frame, "R241");
    put(frame, storage_version);
    put(frame, std::uint16_t{0});
    put(frame, sequence);
    put(frame, static_cast<std::uint32_t>(payload.size()));
    put(frame, crc32c(frame));
    frame.insert(frame.end(), payload.begin(), payload.end());
    put(frame, crc32c(payload));
    return frame;
}

} // namespace rank241::storage
