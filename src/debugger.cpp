#include "rank241/debugger.hpp"

#include <algorithm>
#include <unordered_set>

#include "beam.hpp"

namespace rank241 {

Result<SearchResult> graph_post(const Collection& collection, Hnsw& graph, const Query& query,
                               const GraphObserver* observer, ScoredSlots* scored) {
    if (query.plan != Plan::graph_post) {
        return Status{"invalid_plan", "graph_post requires a graph_post query"};
    }
    const auto valid = collection.validate_query(query);
    if (const auto* error = std::get_if<Status>(&valid)) {
        return *error;
    }
    SearchResult result;
    result.plan_used = Plan::graph_post;
    result.eligible_count = collection.eligible_count(query.tag);
    const auto target = std::min(query.k, result.eligible_count);
    result.counters.expanded_nodes = 0;
    result.counters.edges_examined = 0;
    result.dead_dropped = 0;
    if (!target) {
        result.reason = result.stop_reason = "no_eligible";
        detail::notify(observer, GraphEvent::stop, 0, {}, {}, result.stop_reason);
        return result;
    }

    auto found = graph.search(collection, query.vector, query.limit, query.ef_search, observer, scored);
    if (const auto* error = std::get_if<Status>(&found)) {
        return *error;
    }
    auto candidates = std::get<GraphCandidates>(std::move(found));
    result.graph_shortlist = std::move(candidates.shortlist);
    result.shortlist_size = result.graph_shortlist.size();
    result.dead_dropped = candidates.dead_dropped;
    result.counters.distance_evaluations = candidates.work.distance_evaluations;
    result.counters.distinct_scored_slots = candidates.work.distinct_scored_slots;
    result.counters.expanded_nodes = candidates.work.expanded_nodes;
    result.counters.edges_examined = candidates.work.edges_examined;
    result.attempts = 1;
    result.stop_reason = candidates.stop_reason;
    result.hits.reserve(target);
    for (const auto& candidate : result.graph_shortlist) {
        bool eligible = true;
        if (query.tag) {
            ++result.counters.filter_checks;
            eligible = collection.has_tag(candidate.slot, *query.tag);
            detail::notify(observer, GraphEvent::filter, 0, candidate, {}, eligible ? "eligible" : "ineligible");
        }
        if (eligible) {
            ++result.eligible_in_shortlist;
            if (result.hits.size() < target) {
                result.hits.push_back(candidate);
                detail::notify(observer, GraphEvent::emit, 0, candidate);
            }
        }
    }
    return result;
}

Result<std::vector<TargetOutcome>> compare_lists(std::span<const Id> truth, std::span<const Id> prefix,
    std::optional<std::span<const Id>> shortlist, std::span<const Id> returned) {
    const std::unordered_set<Id> exact_prefix(prefix.begin(), prefix.end());
    std::unordered_set<Id> graph_prefix;
    if (shortlist) {
        graph_prefix.insert(shortlist->begin(), shortlist->end());
    }
    const std::unordered_set<Id> observed(returned.begin(), returned.end());
    std::vector<TargetOutcome> analysis;
    analysis.reserve(truth.size());
    for (const auto id : truth) {
        const bool in_prefix = exact_prefix.contains(id);
        const bool is_returned = observed.contains(id);
        const auto in_shortlist = shortlist ? std::optional(graph_prefix.contains(id)) : std::nullopt;
        if (in_shortlist && *in_shortlist != is_returned) {
            return Status{"inconsistent_result", "An exact target's shortlist membership disagrees with the result"};
        }
        std::string_view cause = "unknown";
        if (is_returned) {
            cause = !in_prefix && in_shortlist ? "approximate_recovery" : "returned";
        } else if (!in_prefix) {
            cause = "exact_prefix_loss";
        } else if (in_shortlist) {
            cause = "graph_shortlist_miss";
        }
        analysis.push_back({id, in_prefix, in_shortlist, is_returned, cause});
    }
    return analysis;
}

} // namespace rank241
