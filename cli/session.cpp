#include "session.hpp"

#include <limits>

namespace rank241::cli {

GraphConfig parse_graph_config(const Arguments& args) {
    GraphConfig config;
    if (const auto m = args.optional("m")) {
        config.m = static_cast<std::size_t>(parse_unsigned(*m, max_limit / 2, "m"));
    }
    if (const auto breadth = args.optional("ef-construction")) {
        config.ef_construction = static_cast<std::size_t>(
            parse_unsigned(*breadth, max_limit, "ef-construction"));
    }
    if (const auto seed = args.optional("seed")) {
        config.seed = parse_unsigned(*seed, std::numeric_limits<std::uint64_t>::max(), "seed");
    }
    if (const auto variant = args.optional("variant")) {
        if (*variant != "diverse" && *variant != "nearest") {
            throw Failure("invalid_variant", "Use diverse or nearest graph selection");
        }
        config.diversify = *variant == "diverse";
    }
    if (const auto error = validate_graph_config(config)) {
        throw Failure(error->code, error->message);
    }
    return config;
}

Json graph_config_json(const GraphConfig& config) {
    return Json{{"m", config.m}, {"ef_construction", config.ef_construction},
                {"seed", std::to_string(config.seed)}, {"diversify", config.diversify},
                {"algorithm_version", graph_version}, {"build_order", "canonical_public_id"}};
}

Session open_memory(const Arguments& args, std::string_view rows_key, bool canonical) {
    const auto config = parse_graph_config(args);
    const auto fixture = args.optional("fixture");
    if (fixture) {
        if (args.optional(rows_key) || args.optional("dim") || args.optional("metric")) {
            throw Failure("conflicting_source", "A named fixture supplies its own rows, dimension and metric");
        }
        if (*fixture != "grid" && *fixture != "tiny" && *fixture != "smoke") {
            throw Failure("unknown_fixture", "Use fixture grid, tiny or smoke");
        }
        Collection collection({*fixture == "smoke" ? 32U : 2U, Metric::l2sq});
        const auto path = *fixture == "smoke" ? "data/smoke/base.jsonl" : "fixtures/" + *fixture + ".jsonl";
        load_rows(collection, path);
        if (canonical) {
            collection = collection.canonical_copy();
        }
        return Session{std::move(collection), config, *fixture, {}};
    }
    Collection collection(parse_settings(args));
    if (const auto rows = args.optional(rows_key)) {
        load_rows(collection, *rows);
    } else if (!rows_key.empty()) {
        throw Failure("missing_option", "Specify --" + std::string(rows_key) + " or --fixture");
    }
    if (canonical) {
        collection = collection.canonical_copy();
    }
    return Session{std::move(collection), config, "private", {}};
}

Hnsw& Session::graph() {
    if (!index) {
        Hnsw next(config);
        next.build(collection);
        index = std::move(next);
    }
    return *index;
}

SearchResult Session::search(const Query& query, const GraphObserver* observer) {
    return query.plan == Plan::graph_post
        ? unwrap(graph_post(collection, graph(), query, observer))
        : unwrap(collection.search(query));
}

Mutation Session::upsert(Record record) {
    const auto mutation = unwrap(collection.upsert(std::move(record)));
    if (index) {
        index->append(collection, static_cast<Slot>(collection.slot_count() - 1));
    }
    return mutation;
}

} // namespace rank241::cli
