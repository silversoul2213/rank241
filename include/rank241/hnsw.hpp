#pragma once

#include <functional>
#include <random>

#include "rank241/collection.hpp"
#include "rank241/detail/visits.hpp"

namespace rank241 {

inline constexpr std::uint32_t graph_version = 1;

struct GraphConfig {
    std::size_t m = 16;
    std::size_t ef_construction = 128;
    std::uint64_t seed = 241;
    bool diversify = true;
};

struct GraphWork {
    std::uint64_t distance_evaluations = 0;
    std::uint64_t distinct_scored_slots = 0;
    std::uint64_t expanded_nodes = 0;
    std::uint64_t edges_examined = 0;
};

enum class GraphEvent { start, descend, expand, score, admit, reject, evict, shortlist, filter, emit, switch_plan, stop };

struct GraphStep {
    GraphEvent kind;
    unsigned layer;
    std::optional<Hit> hit;
    std::optional<Slot> parent;
    std::string_view reason;
    std::size_t attempt = 1;
};

using GraphObserver = std::function<void(const GraphStep&)>;

struct GraphCandidates {
    std::vector<Hit> shortlist;
    GraphWork work;
    std::size_t dead_dropped = 0;
    std::string_view stop_reason = "no_live_rows";
};

struct GraphStats {
    std::size_t slots = 0;
    std::size_t reachable_slots = 0;
    std::size_t reachable_live = 0;
    std::size_t edges = 0;
    std::size_t adjacency_bytes = 0;
    std::size_t scratch_bytes = 0;
    int top_layer = -1;
};

[[nodiscard]] std::optional<Status> validate_graph_config(const GraphConfig& config) noexcept;

class Hnsw {
public:
    explicit Hnsw(GraphConfig config = {});
    void build(const Collection& collection);
    void append(const Collection& collection, Slot slot);

    [[nodiscard]] const GraphConfig& config() const noexcept { return config_; }
    [[nodiscard]] const std::optional<Slot>& entry() const noexcept { return entry_; }
    [[nodiscard]] std::size_t level(Slot slot) const noexcept { return nodes_[slot].layers.size() - 1; }
    [[nodiscard]] std::span<const Slot> links(Slot slot, unsigned layer) const noexcept {
        return nodes_[slot].layers[layer];
    }
    [[nodiscard]] std::optional<Status> invariant_error(const Collection& collection) const;
    [[nodiscard]] GraphStats stats(const Collection& collection) const;
    [[nodiscard]] std::string fingerprint(const Collection& collection) const;

    [[nodiscard]] Result<GraphCandidates> search(const Collection& collection,
        std::span<const float> vector, std::size_t limit, std::size_t breadth,
        const GraphObserver* observer = nullptr, ScoredSlots* scored = nullptr);

private:
    struct Node {
        std::vector<std::vector<Slot>> layers;
    };
    struct Scorer;

    [[nodiscard]] Slot descend(Slot entry, unsigned above, Scorer& score,
                               const GraphObserver* observer) const;
    [[nodiscard]] std::vector<Slot> select(const Collection& collection,
                                          std::span<const Hit> scored, std::size_t capacity) const;
    [[nodiscard]] std::vector<Slot> reverse_links(const Collection& collection,
        Slot from, Slot added, unsigned layer) const;

    GraphConfig config_;
    std::mt19937_64 random_;
    double log_m_;
    std::vector<Node> nodes_;
    std::optional<Slot> entry_;
    detail::Visits layer_visits_;
    detail::Visits scored_slots_;
};

} // namespace rank241
