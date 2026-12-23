#pragma once

#include "protocol.hpp"
#include "rank241/debugger.hpp"

namespace rank241::cli {

struct Session {
    Collection collection;
    GraphConfig config;
    std::string fixture = "private";
    std::optional<Hnsw> index;
    Hnsw& graph();
    [[nodiscard]] SearchResult search(const Query& query, const GraphObserver* observer = nullptr);
    [[nodiscard]] Mutation upsert(Record record);
};

[[nodiscard]] GraphConfig parse_graph_config(const Arguments& arguments);
[[nodiscard]] Json graph_config_json(const GraphConfig& config);
[[nodiscard]] Session open_memory(const Arguments& args, std::string_view rows_key, bool canonical);

} // namespace rank241::cli
