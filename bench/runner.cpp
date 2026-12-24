#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <iostream>
#include <numeric>
#include <random>
#include <set>
#include <sys/resource.h>

#include "protocol.hpp"
#include "rank241/planner.hpp"

#ifdef RANK241_COMPARE_HNSWLIB
#include <hnswlib/hnswlib.h>
#endif

namespace rank241::cli {
namespace {

using Clock = std::chrono::steady_clock;

struct Task {
    std::string id;
    std::string slice;
    std::optional<std::string> tag;
    std::size_t vector;
};

struct Workload {
    std::vector<std::vector<float>> vectors;
    std::vector<Task> tasks;
};

struct Cell {
    std::string label;
    Query query;
    std::set<std::string> slices;
    std::string scope;
};

std::string safe_label(const Json& value) {
    const auto label = as_string(value, "CSV label");
    if (label.empty() || label.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != std::string::npos) {
        throw Failure("invalid_label", "Benchmark labels allow ASCII letters, digits, hyphen and underscore");
    }
    return label;
}

Collection load_base(const std::filesystem::path& data, const Json& spec) {
    const auto dimension = static_cast<std::size_t>(as_unsigned(spec.at("dimensions"), max_dimensions,
        "invalid_dimension", "Benchmark dimension exceeds the supported range"));
    const auto metric = spec.at("metric");
    if (metric != "l2sq" && metric != "cosine") throw Failure("invalid_metric", "Unknown benchmark metric");
    Collection rows({dimension, metric == "l2sq" ? Metric::l2sq : Metric::cosine});
    const auto path = data / "vectors.f32";
    const auto count = as_unsigned(spec.at("base_rows"), std::numeric_limits<Slot>::max(),
                                   "invalid_base", "Invalid number of base records");
    static_assert(std::endian::native == std::endian::little);
    if (!count || std::filesystem::file_size(path) != count * dimension * sizeof(float)) {
        throw Failure("base_length", "Base vector byte length disagrees with the recorded shape");
    }
    std::ifstream vectors(path, std::ios::binary);
    Lines tags((data / "tags.jsonl").string());
    for (Id id = 0; id < count; ++id) {
        const auto item = tags.next();
        if (!item || parse_id(item->at("id")) != id) {
            throw Failure("base_order", "Base tag rows must have consecutive IDs in vector order");
        }
        std::vector<float> vector(dimension);
        vectors.read(reinterpret_cast<char*>(vector.data()), static_cast<std::streamsize>(dimension * sizeof(float)));
        if (!vectors) throw Failure("base_read", "Could not read base vector bytes", 3);
        (void)unwrap(rows.upsert({id, std::move(vector), item->at("tags").get<std::vector<std::string>>()}));
    }
    if (tags.next()) throw Failure("base_order", "Unexpected additional base tag rows");
    return rows;
}

Workload load_queries(const std::filesystem::path& data, std::string_view split, const Collection& rows) {
    Lines lines((data / ("workload-" + std::string(split) + ".jsonl")).string());
    Workload work;
    while (const auto payload = lines.next()) {
        const auto id = safe_label(payload->at("query_id"));
        const auto query = parse_query(Json{{"vector", payload->at("vector")}});
        (void)unwrap(rows.validate_vector(query.vector));
        const auto vector_slot = work.vectors.size();
        work.vectors.push_back(query.vector);
        for (const auto& request : payload->at("requests")) {
            auto tag = request.contains("tag") ? std::optional(as_string(request.at("tag"), "tag")) : std::nullopt;
            work.tasks.push_back(Task{id, safe_label(request.at("slice")), std::move(tag), vector_slot});
        }
    }
    return work;
}

std::vector<Cell> parse_cells(const Json& spec) {
    std::vector<Cell> cells;
    for (const auto& row : spec.at("cells")) {
        auto request = row.at("query");
        request["vector"] = Json::array();
        cells.push_back(Cell{safe_label(row.at("key")), parse_query(request),
                             row.value("slices", std::set<std::string>{}), row.value("scope", "all")});
    }
    return cells;
}

bool applies(const Cell& cell, const Task& task) {
    return (cell.slices.empty() || cell.slices.contains(task.slice)) &&
        (cell.scope == "all" || (cell.scope == "filtered" && task.tag) ||
         (cell.scope == "unfiltered" && !task.tag));
}

std::uint64_t peak_rss() {
    rusage info{};
    if (::getrusage(RUSAGE_SELF, &info) != 0) return 0;
#ifdef __APPLE__
    return static_cast<std::uint64_t>(info.ru_maxrss);
#else
    return static_cast<std::uint64_t>(info.ru_maxrss) * 1024;
#endif
}

#ifdef RANK241_COMPARE_HNSWLIB
class Competitor {
public:
    Competitor(const Collection& rows, GraphConfig config)
        : cosine_(rows.settings().metric == Metric::cosine),
          space_(cosine_
              ? std::unique_ptr<hnswlib::SpaceInterface<float>>(new hnswlib::InnerProductSpace(rows.settings().dimensions))
              : std::unique_ptr<hnswlib::SpaceInterface<float>>(new hnswlib::L2Space(rows.settings().dimensions))),
          index_(space_.get(), rows.size(), config.m, config.ef_construction, config.seed) {
        for (const Slot slot : rows.ordered_live_slots()) {
            const auto vector = rows.vector(slot);
            const auto storage = cosine_ ? normalized(vector, rows.row(slot).norm) : std::vector<float>{};
            index_.addPoint(cosine_ ? storage.data() : vector.data(), rows.row(slot).id);
        }
    }

    SearchResult search(const Collection& rows, const Query& query) {
        const auto norm = unwrap(rows.validate_vector(query.vector));
        const auto storage = cosine_ ? normalized(query.vector, norm) : std::vector<float>{};
        index_.setEf(query.ef_search);
        auto found = index_.searchKnn(cosine_ ? storage.data() : query.vector.data(), query.k);
        SearchResult result;
        result.eligible_count = rows.size();
        result.plan_used = Plan::graph_post;
        result.attempts = 1;
        result.stop_reason = "baseline_completed";
        while (!found.empty()) {
            const auto [distance, id] = found.top();
            result.hits.push_back({id, distance, 0});
            found.pop();
        }
        std::ranges::sort(result.hits, Better{});
        return result;
    }

    std::size_t bytes() const { return index_.indexFileSize(); }

private:
    static std::vector<float> normalized(std::span<const float> vector, double norm) {
        std::vector<float> transformed;
        transformed.reserve(vector.size());
        for (const float value : vector) transformed.push_back(static_cast<float>(value / norm));
        return transformed;
    }

    bool cosine_;
    std::unique_ptr<hnswlib::SpaceInterface<float>> space_;
    hnswlib::HierarchicalNSW<float> index_;
};
#endif

void write_hits(std::ostream& output, std::span<const Hit> hits, bool distance = false) {
    bool first = true;
    for (const auto& hit : hits) {
        if (!first) output << '|';
        first = false;
        if (distance) output << hit.distance;
        else output << hit.id;
    }
}

void run(const Arguments& arguments) {
    const std::filesystem::path data(arguments.require("data"));
    const auto split = arguments.require("split");
    if (split != "validation" && split != "test") throw Failure("invalid_split", "Use validation or test");
    const auto source = read_object(data / "dataset.json");
    const auto spec = read_object(arguments.require("spec"));
    const std::filesystem::path output(arguments.require("out"));
    std::filesystem::create_directories(output);
    const auto cells = parse_cells(spec);
    const auto load_start = Clock::now();
    const auto rows = load_base(data, source);
    const auto workload = load_queries(data, split, rows);
    const auto load_s = std::chrono::duration<double>(Clock::now() - load_start).count();
    GraphConfig config;
    config.seed = spec.at("seed").get<std::uint64_t>();
    const auto build_start = Clock::now();
    Json graph_report;
#ifdef RANK241_COMPARE_HNSWLIB
    constexpr std::string_view backend = "hnswlib-0.8.0";
    Competitor graph(rows, config);
    graph_report["serialized_index_bytes"] = graph.bytes();
#else
    constexpr std::string_view backend = "rank241";
    std::optional<Hnsw> graph;
    if (std::ranges::any_of(cells, [](const Cell& cell) {
        return cell.query.plan == Plan::graph_post || is_policy(cell.query.plan);
    })) {
        graph.emplace(config);
        graph->build(rows);
    }
    graph_report = Json::object();
#endif
    const auto build_s = std::chrono::duration<double>(Clock::now() - build_start).count();
#ifndef RANK241_COMPARE_HNSWLIB
    if (graph) {
        const auto structure = graph->stats(rows);
        graph_report = Json{{"adjacency_bytes", structure.adjacency_bytes}, {"scratch_bytes", structure.scratch_bytes},
                            {"reachable_live", structure.reachable_live}, {"fingerprint", graph->fingerprint(rows)}};
    }
#endif
    std::vector<std::pair<std::size_t, std::size_t>> schedule;
    std::vector<unsigned> warmed(cells.size());
    const auto warmups = spec.at("warmups").get<unsigned>();
    const auto passes = spec.at("passes").get<unsigned>();
    std::uint64_t consumed = 0;
    const auto query_for = [&](std::size_t i, std::size_t j) {
        auto query = cells[j].query;
        query.vector = workload.vectors[workload.tasks[i].vector];
        query.tag = workload.tasks[i].tag;
        return query;
    };
    const auto search = [&](const Query& query) {
#ifdef RANK241_COMPARE_HNSWLIB
        if (query.tag || query.plan != Plan::graph_post) throw Failure("invalid_baseline", "Use an unfiltered graph query");
        return graph.search(rows, query);
#else
        return unwrap(execute_query(rows, graph ? &*graph : nullptr, query));
#endif
    };
    for (std::size_t i = 0; i < workload.tasks.size(); ++i) {
        for (std::size_t j = 0; j < cells.size(); ++j) {
            if (applies(cells[j], workload.tasks[i])) {
                schedule.emplace_back(i, j);
                if (warmed[j] < warmups) {
                    const auto answer = search(query_for(i, j));
                    if (!answer.hits.empty()) consumed += answer.hits.front().id;
                    ++warmed[j];
                }
            }
        }
    }
    if (schedule.empty()) throw Failure("empty_benchmark", "No registered benchmark queries");
    std::ofstream csv(output / "timings.csv");
    if (!csv) throw Failure("bench_output", "Cannot open timing output", 3);
    csv.precision(17);
    csv << "pass,order,query_id,slice,cell,plan_used,reason,stop_reason,ns,eligible,returned,ids,distances,"
           "shortlist,distance_evaluations,distinct_slots,expanded_nodes,edges_examined,filter_checks,attempts,dead_dropped\n";
    std::mt19937_64 random(241 + config.seed);
    for (unsigned pass = 0; pass < passes; ++pass) {
        std::ranges::shuffle(schedule, random);
        std::size_t ordinal = 0;
        for (const auto& [i, j] : schedule) {
            const auto& task = workload.tasks[i];
            const auto query = query_for(i, j);
            const auto start = Clock::now();
            const auto answer = search(query);
            const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
            csv << pass << ',' << ordinal++ << ',' << task.id << ',' << task.slice << ',' << cells[j].label << ','
                << name(answer.plan_used) << ',' << answer.reason << ',' << answer.stop_reason << ',' << ns << ','
                << answer.eligible_count << ',' << answer.hits.size() << ',';
            write_hits(csv, answer.hits);
            csv << ',';
            write_hits(csv, answer.hits, true);
            csv << ',';
            write_hits(csv, answer.graph_shortlist);
#ifdef RANK241_COMPARE_HNSWLIB
            csv << ",,,,,,1,\n";
#else
            csv << ',' << answer.counters.distance_evaluations << ',' << answer.counters.distinct_scored_slots
                << ',' << answer.counters.expanded_nodes.value_or(0) << ',' << answer.counters.edges_examined.value_or(0)
                << ',' << answer.counters.filter_checks << ',' << answer.attempts << ',' << answer.dead_dropped.value_or(0) << '\n';
#endif
        }
        std::cout << source.at("preset") << ' ' << split << ' ' << backend << " seed " << config.seed
                  << " pass " << pass + 1 << '/' << passes << " (" << ordinal << " measurements)\n" << std::flush;
    }
    csv.close();
    if (!csv) throw Failure("bench_output", "Could not flush timing output", 3);
    const auto memory = rows.memory();
    const Json evidence{{"backend", backend}, {"compiler", __VERSION__}, {"seed", config.seed},
        {"threads", 1}, {"base_rows", rows.size()}, {"dead_rows", rows.slot_count() - rows.size()},
        {"load_seconds", load_s}, {"build_seconds", build_s}, {"peak_rss_bytes", peak_rss()},
        {"passes", passes}, {"warmups_by_cell", warmed}, {"timed_calls", passes * schedule.size()},
        {"warmup_checksum", consumed}, {"mode", "memory"},
        {"graph", graph_report}, {"collection_memory", {
            {"vectors", memory.vector_bytes}, {"vector_capacity", memory.vector_capacity_bytes},
            {"rows", memory.row_capacity_bytes}, {"tags_estimate", memory.tag_bytes},
            {"id_index_estimate", memory.id_index_estimated_bytes}, {"postings", memory.posting_slot_bytes},
            {"posting_capacity", memory.posting_capacity_bytes},
        }}};
    write_text(output / "native.json", evidence.dump(2) + '\n');
}

} // namespace
} // namespace rank241::cli

int main(int argc, char** argv) {
    using namespace rank241::cli;
    try {
        const Arguments arguments(argc, argv);
        arguments.allow({"data", "split", "spec", "out"});
        run(arguments);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
