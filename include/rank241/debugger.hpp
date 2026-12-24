#pragma once

#include "rank241/hnsw.hpp"

namespace rank241 {

[[nodiscard]] Result<SearchResult> graph_post(const Collection& collection, Hnsw& graph,
    const Query& query, const GraphObserver* observer = nullptr, ScoredSlots* scored = nullptr);

struct TargetOutcome {
    Id id;
    bool in_prefix;
    std::optional<bool> in_shortlist;
    bool returned;
    std::string_view cause;
};

// The four ordered lists must represent one corpus and query.
[[nodiscard]] Result<std::vector<TargetOutcome>> compare_lists(std::span<const Id> truth,
    std::span<const Id> prefix, std::optional<std::span<const Id>> shortlist,
    std::span<const Id> returned);

} // namespace rank241
