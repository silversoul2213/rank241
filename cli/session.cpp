#include "session.hpp"

#include <chrono>
#include <iostream>
#include <limits>

namespace rank241::cli {
namespace {

using Clock = std::chrono::steady_clock;

double milliseconds(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

} // namespace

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
        return Session{std::move(collection), config, *fixture, {}, {}};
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
    return Session{std::move(collection), config, "private", {}, {}};
}

Session open_session(const Arguments& args, std::string_view rows_key, bool canonical) {
    const auto database = args.optional("db");
    if (!database) return open_memory(args, rows_key, canonical);
    for (const std::string_view conflict : {"fixture", "dim", "metric", "m", "ef-construction", "seed", "variant"}) {
        if (args.optional(conflict)) {
            throw Failure("conflicting_source", "A database directory supplies its own collection and graph settings");
        }
    }
    if (!rows_key.empty() && args.optional(rows_key)) {
        throw Failure("conflicting_source", "Specify a database or a row file");
    }
    const auto start = Clock::now();
    auto storage = Journal::open(*database);
    auto collection = storage.recover();
    const auto recovery_ms = milliseconds(start);
    if (const auto torn = storage.stats().truncated_tail_bytes) {
        std::cerr << Json{{"warning", "truncated_wal_tail"}, {"bytes", torn}}.dump() << '\n';
    }
    const auto rebuild_start = Clock::now();
    collection = collection.canonical_copy();
    const auto config = storage.settings().graph;
    Hnsw graph(config);
    graph.build(collection);
    return Session{std::move(collection), config, "private", std::move(graph), std::move(storage),
                   1, recovery_ms, milliseconds(rebuild_start), false};
}

Hnsw& Session::graph() {
    if (!index) {
        Hnsw next(config);
        next.build(collection);
        index = std::move(next);
        ++generation;
    }
    return *index;
}

SearchResult Session::search(const Query& query, const GraphObserver* observer) {
    Hnsw* active = nullptr;
    if (needs_graph(collection, query)) {
        if (!index) (void)unwrap(collection.validate_query(query));
        active = &graph();
    }
    return unwrap(execute_query(collection, active, query, observer));
}

Mutation Session::upsert(Record record) {
    const auto mutation = storage ? unwrap(storage->upsert(collection, std::move(record)))
                                  : unwrap(collection.upsert(std::move(record)));
    try {
        if (index) {
            index->append(collection, static_cast<Slot>(collection.slot_count() - 1));
        }
    } catch (...) {
        if (storage) storage->poison();
        throw;
    }
    report_dead();
    return mutation;
}

Mutation Session::erase(Id id) {
    const auto mutation = storage ? unwrap(storage->erase(collection, id)) : unwrap(collection.erase(id));
    report_dead();
    return mutation;
}

std::string_view Session::mode() const noexcept {
    return storage ? "durable_sync_per_row" : "memory";
}

void Session::stamp(Json& result) const {
    result["mode"] = mode();
    result["generation"] = generation;
}

void Session::report_dead() {
    const auto dead = collection.slot_count() - collection.size();
    if (!warned_dead && dead > collection.slot_count() / 5) {
        warned_dead = true;
        std::cerr << Json{{"warning", "dead_slots_over_20_percent"}, {"dead", dead},
                          {"slots", collection.slot_count()}}.dump() << '\n';
    }
}

Json Session::stats() {
    const auto topology = graph().stats(collection);
    const auto disk = storage ? storage->stats() : StorageStats{};
    Json report{
        {"version", 1}, {"metric", name(collection.settings().metric)}, {"dimensions", collection.settings().dimensions},
        {"sequence", collection.sequence()}, {"live", collection.size()}, {"slots", collection.slot_count()},
        {"dead", collection.slot_count() - collection.size()}, {"dataset_fingerprint", collection.fingerprint()},
        {"graph_fingerprint", graph().fingerprint(collection)}, {"graph_config", graph_config_json(config)},
        {"reachable_live", topology.reachable_live}, {"adjacency_bytes", topology.adjacency_bytes},
        {"graph_scratch_bytes", topology.scratch_bytes},
        {"wal_bytes", storage ? Json(disk.wal_bytes) : Json(nullptr)},
        {"snapshot_bytes", storage ? Json(disk.snapshot_bytes) : Json(nullptr)},
        {"truncated_tail_bytes", storage ? Json(disk.truncated_tail_bytes) : Json(nullptr)},
        {"wal_replayed_frames", storage ? Json(disk.replayed_frames) : Json(nullptr)},
        {"directory_sync", storage ? Json(disk.directory_sync) : Json(nullptr)},
        {"startup_rebuild_ms", storage ? Json(startup_rebuild_ms) : Json(nullptr)},
        {"recovery_ms", storage ? Json(recovery_ms) : Json(nullptr)},
    };
    stamp(report);
    return report;
}

Json Session::rebuild() {
    const auto old = graph().fingerprint(collection);
    const auto start = Clock::now();
    auto compact = collection.canonical_copy();
    Hnsw rebuilt(config);
    rebuilt.build(compact);
    collection = std::move(compact);
    index = std::move(rebuilt);
    ++generation;
    const auto elapsed = milliseconds(start);
    auto report = stats();
    report["previous_graph_fingerprint"] = old;
    report["rebuild_ms"] = elapsed;
    return report;
}

} // namespace rank241::cli
