#include "protocol.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <sstream>

#include "rank241/hnsw.hpp"

namespace rank241::cli {

void graph_smoke(const Arguments& args) {
    const auto settings = parse_settings(args);
    Collection collection(settings);
    load_rows(collection, args.require("input"));
    GraphConfig config;
    if (const auto variant = args.optional("variant")) {
        if (*variant != "diverse" && *variant != "nearest") {
            throw Failure("invalid_variant", "Use diverse or nearest graph selection");
        }
        config.diversify = *variant == "diverse";
    }
    Hnsw graph(config);
    graph.build(collection);
    if (const auto error = graph.invariant_error(collection)) {
        throw Failure(error->code, error->message, 4);
    }
    const auto stats = graph.stats(collection);
    auto towers = Json::array();
    for (std::size_t slot = 0; slot < collection.slot_count(); ++slot) {
        towers.push_back(graph.level(static_cast<Slot>(slot)));
    }
    const Json index{
        {"algorithm_version", graph_version}, {"seed", config.seed}, {"m", config.m},
        {"ef_construction", config.ef_construction}, {"diversify", config.diversify},
        {"fingerprint", graph.fingerprint(collection)}, {"row_slots", collection.slot_count()},
        {"reachable_slots", stats.reachable_slots}, {"reachable_live", stats.reachable_live},
        {"edges", stats.edges}, {"adjacency_bytes", stats.adjacency_bytes}, {"scratch_bytes", stats.scratch_bytes},
        {"top_layer", stats.top_layer}, {"entry", graph.entry() ? Json(*graph.entry()) : Json(nullptr)},
        {"build_order", "input slots"}, {"levels", towers},
    };
    const std::filesystem::path directory(args.require("out"));
    std::filesystem::create_directories(directory);
    write_text(directory / "graph.json", index.dump() + '\n');
    Lines requests(args.require("queries"));
    std::ofstream rows(directory / "unfiltered.jsonl");
    std::set<std::string, std::less<>> query_ids;
    constexpr std::array<std::size_t, 6> breadths{10, 20, 40, 80, 160, 320};
    while (const auto payload = requests.next()) {
        const auto id = as_string(required_field(*payload, "query_id"), "query_id");
        const auto query = parse_query(*payload);
        if (query.tag || query.k != 10 || query.plan != Plan::exact_filtered ||
            !query_ids.insert(id).second) {
            throw Failure("invalid_smoke_query", "Expected unfiltered, unique smoke query with k=10");
        }
        const auto gold = unwrap(collection.search(query));
        for (const auto breadth : breadths) {
            const auto found = unwrap(graph.search(collection, query.vector, query.k, breadth));
            const auto overlap = std::ranges::count_if(gold.hits, [&](const Hit& target) {
                return std::ranges::any_of(found.shortlist, [&](const Hit& hit) { return hit.id == target.id; });
            });
            rows << Json{{"query_id", id}, {"ef_search", breadth}, {"limit", query.k},
                         {"exact", hits_json(gold.hits)}, {"observed", hits_json(found.shortlist)},
                         {"overlap", overlap}, {"distance_evaluations", found.work.distance_evaluations},
                         {"distinct_scored_slots", found.work.distinct_scored_slots},
                         {"expanded_nodes", found.work.expanded_nodes}, {"edges_examined", found.work.edges_examined},
                         {"stop_reason", found.stop_reason}}.dump() << '\n';
        }
    }
    rows.close();
    if (!rows) {
        throw Failure("write_output", "Cannot write graph smoke rows", 3);
    }
}

} // namespace rank241::cli
