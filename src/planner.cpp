#include "rank241/planner.hpp"

#include <algorithm>

namespace rank241 {
namespace {

bool use_posting(const Query& query, std::size_t eligible) {
    return (query.plan == Plan::static_threshold || query.plan == Plan::adaptive) &&
           eligible <= query.planner.threshold;
}

void add_work(SearchResult& total, const Query& query, const SearchResult& answer, bool keep_candidates) {
    total.counters.distance_evaluations += answer.counters.distance_evaluations;
    total.counters.filter_checks += answer.counters.filter_checks;
    if (answer.counters.expanded_nodes) {
        total.counters.expanded_nodes = total.counters.expanded_nodes.value_or(0) + *answer.counters.expanded_nodes;
        total.counters.edges_examined = total.counters.edges_examined.value_or(0) + *answer.counters.edges_examined;
        total.dead_dropped = total.dead_dropped.value_or(0) + answer.dead_dropped.value_or(0);
    }
    total.attempt_work.push_back(AttemptWork{
        query.plan, query.plan == Plan::graph_post ? query.limit : 0,
        query.plan == Plan::graph_post ? query.ef_search : 0, answer.shortlist_size,
        answer.eligible_in_shortlist, answer.hits.size(), answer.dead_dropped,
        answer.counters, answer.stop_reason,
        keep_candidates ? answer.graph_shortlist : std::vector<Hit>{},
        keep_candidates ? answer.hits : std::vector<Hit>{},
    });
    total.attempts = total.attempt_work.size();
}

SearchResult finish(SearchResult total, SearchResult last, const ScoredSlots& scored,
                    std::string_view reason, std::string_view stop) {
    total.hits = std::move(last.hits);
    total.graph_shortlist = std::move(last.graph_shortlist);
    total.shortlist_size = last.shortlist_size;
    total.eligible_in_shortlist = last.eligible_in_shortlist;
    total.counters.distinct_scored_slots = scored.size();
    total.plan_used = last.plan_used;
    total.reason = reason;
    total.stop_reason = stop;
    return total;
}

} // namespace

bool needs_graph(const Collection& collection, const Query& query) {
    if (query.plan == Plan::graph_post) return true;
    if (!is_policy(query.plan)) return false;
    const auto eligible = collection.eligible_count(query.tag);
    return eligible != 0 && !use_posting(query, eligible);
}

Result<SearchResult> execute_query(const Collection& collection, Hnsw* graph, const Query& query,
                                   const GraphObserver* observer) {
    if (!is_policy(query.plan)) {
        if (query.plan != Plan::graph_post) return collection.search(query);
        if (!graph) return Status{"graph_required", "Graph index is required for graph_post"};
        return graph_post(collection, *graph, query, observer);
    }
    const auto valid = collection.validate_query(query);
    if (const auto* error = std::get_if<Status>(&valid)) return *error;
    SearchResult total;
    total.eligible_count = collection.eligible_count(query.tag);
    const auto target = std::min(total.eligible_count, query.k);
    if (target == 0) {
        total.plan_used = query.plan;
        total.reason = total.stop_reason = "no_eligible";
        return total;
    }
    auto exact = query;
    exact.plan = Plan::exact_filtered;
    if (use_posting(query, total.eligible_count)) {
        auto result = collection.search(exact);
        if (auto* answer = std::get_if<SearchResult>(&result)) answer->reason = "small_posting";
        return result;
    }
    if (!graph) return Status{"graph_required", "Graph index is required for retries"};

    ScoredSlots scored(collection.slot_count());
    const auto maximum = std::min(query.planner.max_limit, collection.size());
    auto attempt = query;
    attempt.plan = Plan::graph_post;
    attempt.k = target;
    attempt.limit = std::min(query.limit, maximum);
    std::string_view fallback = "retry_cap";
    SearchResult last;
    for (std::size_t i = 0; i < query.planner.max_attempts; ++i) {
        attempt.ef_search = std::min(max_limit, 2 * attempt.limit);
        const GraphObserver labeled = [&](const GraphStep& observed) {
            auto step = observed;
            step.attempt = i + 1;
            (*observer)(step);
        };
        auto run = graph_post(collection, *graph, attempt, observer ? &labeled : nullptr, &scored);
        if (const auto* error = std::get_if<Status>(&run)) return *error;
        last = std::get<SearchResult>(std::move(run));
        add_work(total, attempt, last, observer != nullptr);
        if (last.hits.size() == target) {
            return finish(std::move(total), std::move(last), scored, "graph_filled", "filled");
        }
        if (query.plan == Plan::adaptive && i == 0) {
            const auto m = last.eligible_in_shortlist;
            const auto s = last.shortlist_size;
            const auto estimate = (target * (s + 2) + m) / (m + 1);
            if (s == 0 || estimate > maximum || estimate >= total.eligible_count) {
                fallback = "low_local_yield";
                break;
            }
        }
        if (attempt.limit == maximum) break;
        attempt.limit = std::min(maximum, 2 * attempt.limit);
    }
    if (query.plan == Plan::expand) {
        return finish(std::move(total), std::move(last), scored, "retry_cap", "retry_cap");
    }
    if (observer) {
        (*observer)(GraphStep{GraphEvent::switch_plan, 0, {}, {}, fallback, total.attempts + 1});
    }
    auto final = collection.search(exact, &scored);
    if (const auto* error = std::get_if<Status>(&final)) return *error;
    auto answer = std::get<SearchResult>(std::move(final));
    add_work(total, exact, answer, observer != nullptr);
    return finish(std::move(total), std::move(answer), scored, fallback, "scan_complete");
}

} // namespace rank241
