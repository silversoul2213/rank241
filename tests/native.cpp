#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <set>

#include "rank241/collection.hpp"
#include "rank241/debugger.hpp"
#include "rank241/version.hpp"
#include "beam.hpp"
#include "storage_format.hpp"

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void collection_test() {
    using namespace rank241;
    Collection rows({2, Metric::l2sq});
    require(std::holds_alternative<Mutation>(rows.upsert({9, {0, 1}, {"tie"}})), "insert ID 9");
    require(std::holds_alternative<Mutation>(rows.upsert({3, {1, 0}, {"tie", "tie", "rare"}})), "insert ID 3");
    require(rows.posting("tie").size() == 2, "posting does not duplicate tags");
    const auto old = rows.find(3).value();
    Query query;
    query.vector = {0, 0};
    query.tag = "tie";
    query.k = 1;
    auto result = std::get<SearchResult>(rows.search(query));
    require(result.hits.size() == 1 && result.hits.front().id == 3, "heap uses ascending ID tie rule");
    require(result.counters.distance_evaluations == 2, "posting scan accounts for both rows");
    const auto invalid = rows.upsert({3, {std::numeric_limits<float>::infinity(), 0}, {"tie"}});
    require(std::holds_alternative<Status>(invalid) && rows.find(3) == old && rows.sequence() == 2,
            "invalid replacement leaves the old row live");
    require(std::get<Mutation>(rows.upsert({3, {0, 0}, {}})).sequence == 3, "replace ID 3");
    require(!rows.row(old).live && rows.find(3) != old && rows.posting("rare").empty(),
            "replacement retires slot and old tags");
    require(std::get<Mutation>(rows.erase(9)).changed, "erase ID 9");
    require(!std::get<Mutation>(rows.erase(9)).changed && rows.sequence() == 4, "erase is idempotent");
    result = std::get<SearchResult>(rows.search(query));
    require(result.hits.empty() && result.eligible_count == 0 && result.reason == "no_eligible",
            "empty posting returns a successful empty search");
}

void beam_test() {
    using namespace rank241;
    const std::array<std::vector<Slot>, 6> edges{{{1, 2, 5}, {4}, {3, 4}, {2}, {}, {}}};
    const std::array<double, 6> scores{25, 16, 9, 1, 4, 36};
    const std::array<Slot, 1> seeds{0};
    std::vector<Id> expanded;
    std::vector<Id> evicted;
    std::vector<Id> rejected;
    Id stopped_on = 0;
    GraphWork work;
    detail::Visits marks;
    const GraphObserver observer = [&](const GraphStep& step) {
        if (step.kind == GraphEvent::expand) {
            expanded.push_back(step.hit->id);
        } else if (step.kind == GraphEvent::evict) {
            evicted.push_back(step.hit->id);
        } else if (step.kind == GraphEvent::reject) {
            rejected.push_back(step.hit->id);
        } else if (step.kind == GraphEvent::stop && step.hit) {
            stopped_on = step.hit->id;
        }
    };
    const auto beam = detail::search_layer(seeds, 2, edges.size(), 0, marks, work,
        [&](Slot slot) { return std::span(edges[slot]); },
        [&](Slot slot) {
            ++work.distance_evaluations;
            return Hit{10 * (Id{slot} + 1), scores[slot], slot};
        }, &observer);
    require(expanded == std::vector<Id>{10, 30, 40, 50}, "nearest-first frontier order");
    require(evicted == std::vector<Id>{10, 20, 30}, "worst-first beam eviction");
    require(rejected == std::vector<Id>{60}, "worse candidate scored and rejected");
    require(beam.stop == "beam_bound" && stopped_on == 20, "stop before expanding evicted ID 20");
    require(beam.retained.size() == 2 && beam.retained[0].id == 40 && beam.retained[1].id == 50,
            "beam returns sorted retained IDs");
    require(work.distance_evaluations == 6 && work.edges_examined == 6 && work.expanded_nodes == 4,
            "six-node traversal work");
}

void graph_test() {
    using namespace rank241;
    for (const bool diversify : {true, false}) {
        Collection rows({2, Metric::l2sq});
        const GraphConfig config{4, 25, 241, diversify};
        Hnsw graph(config);
        const std::array query{2.0F, 2.0F};
        require(std::get<GraphCandidates>(graph.search(rows, query, 1, 1)).shortlist.empty(), "empty graph");
        for (Slot i = 0; i < 160; ++i) {
            const auto outcome = rows.upsert({1000 - i, {static_cast<float>(i % 11), static_cast<float>(i % 7)}, {"all"}});
            require(std::holds_alternative<Mutation>(outcome), "append graph row");
            graph.append(rows, i);
            require(!graph.invariant_error(rows), "invariants after graph insertion");
        }
        require(graph.stats(rows).top_layer > 0, "sample reached upper layers");
        Hnsw duplicate(config);
        duplicate.build(rows);
        require(duplicate.fingerprint(rows) == graph.fingerprint(rows), "identical replay graph fingerprint");
        const auto first = std::get<GraphCandidates>(graph.search(rows, query, 10, 40));
        const auto repeat = std::get<GraphCandidates>(duplicate.search(rows, query, 10, 40));
        require(first.shortlist.size() == 10 && repeat.shortlist.size() == 10, "graph candidate count");
        std::set<Id> unique;
        for (std::size_t i = 0; i < first.shortlist.size(); ++i) {
            require(first.shortlist[i].id == repeat.shortlist[i].id &&
                    first.shortlist[i].distance == repeat.shortlist[i].distance, "identical replay hits");
            require(unique.insert(first.shortlist[i].id).second, "unique graph shortlist IDs");
        }
        require(first.work.distance_evaluations == repeat.work.distance_evaluations &&
                first.work.distinct_scored_slots <= first.work.distance_evaluations &&
                first.work.edges_examined == repeat.work.edges_examined, "deterministic native work");
        require(std::holds_alternative<Status>(graph.search(rows, query, 10, 9)), "reject invalid graph breadth");
    }

    Collection rows({1, Metric::l2sq});
    (void)std::get<Mutation>(rows.upsert({4, {0.0F}, {"x"}}));
    (void)std::get<Mutation>(rows.upsert({8, {2.0F}, {"x"}}));
    (void)std::get<Mutation>(rows.upsert({4, {0.0F}, {"x"}}));
    Hnsw graph;
    graph.build(rows);
    const std::array origin{0.0F};
    const auto narrow = std::get<GraphCandidates>(graph.search(rows, origin, 1, 1));
    require(narrow.shortlist.empty() && narrow.dead_dropped == 1, "tombstone consumes narrow beam");
    const auto broad = std::get<GraphCandidates>(graph.search(rows, origin, 2, 3));
    require(broad.shortlist.size() == 2 && broad.shortlist[0].id == 4 && broad.shortlist[0].slot == 2,
            "graph emits the live replacement only");
    require(std::get<Mutation>(rows.erase(8)).changed, "erase through live map");
    auto compact = rows.canonical_copy();
    Hnsw rebuilt;
    rebuilt.build(compact);
    require(compact.size() == 1 && compact.slot_count() == 1 && compact.sequence() == rows.sequence(),
            "canonical rebuild preserves live state and sequence");
    const auto clean = std::get<GraphCandidates>(rebuilt.search(compact, origin, 1, 1));
    require(clean.shortlist.size() == 1 && clean.shortlist.front().id == 4 &&
            rebuilt.fingerprint(compact) != graph.fingerprint(rows), "canonical rebuild removes tombstone underfill");
}

void debugger_test() {
    using namespace rank241;
    constexpr std::array<Id, 5> order{1, 2, 3, 4, 5};
    constexpr std::array<Id, 2> truth{3, 5};
    constexpr std::array<Id, 3> approximate{1, 2, 5};
    const auto prefix = std::span(order).first(3);
    const auto comparison = std::get<std::vector<TargetOutcome>>(
        compare_lists(truth, prefix, approximate, std::span(approximate).last(1)));
    require(comparison[0].cause == "graph_shortlist_miss" && comparison[1].cause == "approximate_recovery",
            "equal recall can miss different target IDs");
    constexpr std::array<Id, 3> improved{1, 3, 5};
    const auto recovery = std::get<std::vector<TargetOutcome>>(
        compare_lists(truth, prefix, improved, truth));
    require(recovery[0].returned && recovery[1].returned && recovery[1].cause == "approximate_recovery",
            "approximate prefix can recover both exact targets");
    require(std::holds_alternative<Status>(compare_lists(truth, prefix, improved, std::span(truth).first(1))),
            "an exact target in A cannot disappear during filtering");

    Collection collection({2, Metric::l2sq});
    Hnsw graph({4, 20, 241, true});
    std::mt19937 rng(241);
    const auto upsert = [&](Id id) {
        const std::vector<float> values{static_cast<float>(rng() % 9), static_cast<float>(rng() % 9)};
        (void)std::get<Mutation>(collection.upsert({id, values, id % 3 == 0 ? std::vector<std::string>{"tag"} : std::vector<std::string>{}}));
        graph.append(collection, static_cast<Slot>(collection.slot_count() - 1));
    };
    for (Id id = 0; id < 70; ++id) upsert(id);
    for (unsigned i = 0; i < 1000; ++i) {
        if (i % 19 == 0) (void)std::get<Mutation>(collection.erase(rng() % 70));
        if (i % 17 == 0) upsert(rng() % 70);
        Query query;
        query.plan = Plan::graph_post;
        query.k = 5;
        query.limit = 10;
        query.ef_search = 10 + i % 20;
        if (i % 3 == 0) query.tag = "tag";
        query.vector = {static_cast<float>(rng() % 9), static_cast<float>(rng() % 9)};
        const auto untraced = std::get<SearchResult>(graph_post(collection, graph, query));
        unsigned scores = 0;
        const GraphObserver observer = [&](const GraphStep& step) {
            if (step.kind == GraphEvent::score) ++scores;
        };
        const auto traced = std::get<SearchResult>(graph_post(collection, graph, query, &observer));
        require(untraced.hits.size() == traced.hits.size() &&
                untraced.counters.filter_checks == traced.counters.filter_checks &&
                untraced.counters.distance_evaluations == scores &&
                traced.counters.distance_evaluations == scores, "tracing preserves work and result size");
        for (std::size_t j = 0; j < traced.hits.size(); ++j) {
            const auto& hit = traced.hits[j];
            require(hit.id == untraced.hits[j].id && hit.distance == untraced.hits[j].distance &&
                    collection.row(hit.slot).live, "trace preserves sorted live results");
        }
    }
}

} // namespace

int main() {
    require(rank241::version() == "0.1.0", "Engine version disagrees with phase 0 contract");
    collection_test();
    beam_test();
    graph_test();
    debugger_test();
    constexpr std::array<rank241::storage::Byte, 9> checksum_input{'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    require(rank241::storage::crc32c(checksum_input) == 0xe3069283U, "CRC32C reference value");
    return EXIT_SUCCESS;
}
