#pragma once

#include "protocol.hpp"
#include "rank241/debugger.hpp"
#include "rank241/storage.hpp"

namespace rank241::cli {

struct Session {
    Collection collection;
    GraphConfig config;
    std::string fixture = "private";
    std::optional<Hnsw> index;
    std::optional<Journal> storage;
    std::uint64_t generation = 0;
    double recovery_ms = 0.0;
    double startup_rebuild_ms = 0.0;
    bool warned_dead = false;
    Hnsw& graph();
    [[nodiscard]] SearchResult search(const Query& query, const GraphObserver* observer = nullptr);
    [[nodiscard]] Mutation upsert(Record record);
    [[nodiscard]] Mutation erase(Id id);
    [[nodiscard]] Json stats();
    [[nodiscard]] Json rebuild();
    [[nodiscard]] std::string_view mode() const noexcept;
    void stamp(Json& result) const;
    void report_dead();
};

[[nodiscard]] GraphConfig parse_graph_config(const Arguments& arguments);
[[nodiscard]] Json graph_config_json(const GraphConfig& config);
[[nodiscard]] Session open_memory(const Arguments& args, std::string_view rows_key, bool canonical);
[[nodiscard]] Session open_session(const Arguments& args, std::string_view rows_key, bool canonical);

} // namespace rank241::cli
