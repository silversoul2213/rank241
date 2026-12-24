#pragma once

#include "rank241/debugger.hpp"

namespace rank241 {

[[nodiscard]] bool needs_graph(const Collection& collection, const Query& query);
[[nodiscard]] Result<SearchResult> execute_query(const Collection& collection, Hnsw* graph,
    const Query& query, const GraphObserver* observer = nullptr);

} // namespace rank241
