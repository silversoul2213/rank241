#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace rank241 {

using Id = std::uint64_t;
using Slot = std::uint32_t;
inline constexpr Id max_id = (Id{1} << 53) - 1;
inline constexpr std::size_t max_dimensions = 4096;
inline constexpr std::size_t max_tags = 32;
inline constexpr std::size_t max_tag_bytes = 64;
inline constexpr std::size_t max_limit = 65'536;
inline constexpr std::size_t max_k = 100;
inline constexpr float max_value = 1e10F;

struct Status {
    std::string_view code;
    std::string_view message;
};

template <class T>
using Result = std::variant<T, Status>;

enum class Metric { l2sq, cosine };
enum class Plan { exact_filtered, exact_post, graph_post, expand, static_threshold, adaptive };
[[nodiscard]] std::string_view name(Metric metric) noexcept;
[[nodiscard]] std::string_view name(Plan plan) noexcept;
[[nodiscard]] bool is_policy(Plan plan) noexcept;

struct PlannerConfig {
    std::size_t threshold = 256;
    std::size_t max_limit = 1280;
    std::size_t max_attempts = 6;
};

struct Settings {
    std::size_t dimensions;
    Metric metric;
};

struct Record {
    Id id;
    std::vector<float> vector;
    std::vector<std::string> tags;
};

struct Row {
    Id id;
    double norm;
    std::vector<std::string> tags;
    bool live = true;
};

struct Query {
    std::vector<float> vector;
    std::optional<std::string> tag;
    std::size_t k = 10;
    Plan plan = Plan::exact_filtered;
    std::size_t limit = 40;
    std::size_t ef_search = 80;
    PlannerConfig planner;
};

struct Hit {
    Id id;
    double distance;
    Slot slot;
};

// Also provides a total order for graph queries through old versions.
struct Better {
    [[nodiscard]] bool operator()(const Hit& lhs, const Hit& rhs) const noexcept;
};

struct Counters {
    std::uint64_t distance_evaluations = 0;
    std::uint64_t distinct_scored_slots = 0;
    std::uint64_t filter_checks = 0;
    std::optional<std::uint64_t> expanded_nodes;
    std::optional<std::uint64_t> edges_examined;
};

class ScoredSlots {
public:
    explicit ScoredSlots(std::size_t size) : seen_(size) {}
    void mark(Slot slot) {
        if (!seen_[slot]) {
            seen_[slot] = true;
            ++size_;
        }
    }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
private:
    std::vector<bool> seen_;
    std::size_t size_ = 0;
};

struct AttemptWork {
    Plan plan;
    std::size_t limit;
    std::size_t ef_search;
    std::size_t shortlist_size;
    std::size_t eligible_in_shortlist;
    std::size_t returned;
    std::optional<std::size_t> dead_dropped;
    Counters counters;
    std::string_view stop_reason;
    std::vector<Hit> shortlist;
    std::vector<Hit> hits;
};

struct SearchResult {
    std::vector<Hit> hits;
    std::vector<Hit> graph_shortlist;
    std::size_t eligible_count = 0;
    std::size_t shortlist_size = 0;
    std::size_t eligible_in_shortlist = 0;
    Counters counters;
    std::size_t attempts = 0;
    std::optional<std::size_t> dead_dropped;
    Plan plan_used = Plan::exact_filtered;
    std::vector<AttemptWork> attempt_work;
    std::string_view reason = "requested";
    std::string_view stop_reason = "scan_complete";
};

struct Mutation {
    bool changed;
    std::uint64_t sequence;
};

struct PostingWork {
    std::uint64_t updates = 0;
    std::uint64_t shifted_slots = 0;
};

struct CollectionMemory {
    std::size_t vector_bytes;
    std::size_t vector_capacity_bytes;
    std::size_t row_capacity_bytes;
    std::size_t tag_bytes;
    std::size_t id_index_estimated_bytes;
    std::size_t posting_slot_bytes;
    std::size_t posting_capacity_bytes;
};

using CommitUpsert = std::function<void(const Record&, std::uint64_t)>;
using CommitErase = std::function<void(Id, std::uint64_t)>;

[[nodiscard]] bool valid_tag(std::string_view tag) noexcept;

class Collection {
public:
    explicit Collection(Settings settings);

    [[nodiscard]] const Settings& settings() const noexcept { return settings_; }
    [[nodiscard]] const Row& row(Slot slot) const noexcept { return rows_[slot]; }
    [[nodiscard]] std::span<const float> vector(Slot slot) const noexcept;
    [[nodiscard]] std::size_t size() const noexcept { return live_.size(); }
    [[nodiscard]] std::size_t slot_count() const noexcept { return rows_.size(); }
    [[nodiscard]] std::uint64_t sequence() const noexcept { return sequence_; }
    [[nodiscard]] PostingWork posting_work() const noexcept { return posting_work_; }
    [[nodiscard]] std::optional<Slot> find(Id id) const;
    [[nodiscard]] std::span<const Slot> posting(const std::string& tag) const;
    [[nodiscard]] std::size_t eligible_count(const std::optional<std::string>& tag) const;
    [[nodiscard]] bool has_tag(Slot slot, std::string_view tag) const noexcept;
    [[nodiscard]] std::vector<Slot> ordered_live_slots() const;
    [[nodiscard]] Collection canonical_copy() const;
    [[nodiscard]] std::string fingerprint() const;
    [[nodiscard]] CollectionMemory memory() const noexcept;

    [[nodiscard]] Result<Mutation> upsert(Record record, const CommitUpsert* commit = nullptr);
    [[nodiscard]] Result<Mutation> erase(Id id, const CommitErase* commit = nullptr);
    [[nodiscard]] bool restore_sequence(std::uint64_t sequence) noexcept;
    [[nodiscard]] Result<double> validate_vector(std::span<const float> vector) const;
    [[nodiscard]] Result<double> validate_query(const Query& query) const;
    [[nodiscard]] double distance(std::span<const float> query, double norm, Slot slot) const noexcept;
    [[nodiscard]] Result<SearchResult> search(const Query& query, ScoredSlots* scored = nullptr) const;
    [[nodiscard]] Result<std::vector<Hit>> global_rank(const Query& query) const;

private:
    void unlink(Slot slot);

    Settings settings_;
    std::vector<float> vectors_;
    std::vector<Row> rows_;
    std::unordered_map<Id, Slot> live_;
    std::unordered_map<std::string, std::vector<Slot>> postings_;
    std::uint64_t sequence_ = 0;
    PostingWork posting_work_;
};

} // namespace rank241
