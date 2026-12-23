#pragma once

#include <algorithm>
#include <queue>

#include "rank241/hnsw.hpp"

namespace rank241::detail {

inline void notify(const GraphObserver* observer, GraphEvent event, unsigned layer,
                   std::optional<Hit> hit = {}, std::optional<Slot> parent = {},
                   std::string_view reason = {}) {
    if (observer) {
        (*observer)(GraphStep{event, layer, hit, parent, reason});
    }
}

struct Worse {
    [[nodiscard]] bool operator()(const Hit& lhs, const Hit& rhs) const noexcept {
        return Better{}(rhs, lhs);
    }
};

struct Beam {
    std::vector<Hit> retained;
    std::string_view stop = "frontier_empty";
};

template <class Neighbors, class Score>
Beam search_layer(std::span<const Slot> seeds, std::size_t width, std::size_t slots,
                  unsigned layer, Visits& visited, GraphWork& work,
                  Neighbors&& neighbors, Score&& score, const GraphObserver* observer = nullptr) {
    Beam result;
    if (width == 0 || seeds.empty()) {
        return result;
    }
    visited.reset(slots);
    std::vector<Hit> beam_storage;
    std::vector<Hit> frontier_storage;
    beam_storage.reserve(width);
    frontier_storage.reserve(width);
    std::priority_queue<Hit, std::vector<Hit>, Better> best(Better{}, std::move(beam_storage));
    std::priority_queue<Hit, std::vector<Hit>, Worse> frontier(Worse{}, std::move(frontier_storage));

    const auto evaluate = [&](Slot slot, std::optional<Slot> parent) {
        if (!visited.mark(slot)) {
            return;
        }
        const auto hit = score(slot);
        notify(observer, GraphEvent::score, layer, hit, parent);
        if (best.size() == width && !Better{}(hit, best.top())) {
            notify(observer, GraphEvent::reject, layer, hit, parent, "beam_limit");
            return;
        }
        frontier.push(hit);
        notify(observer, GraphEvent::admit, layer, hit, parent);
        if (best.size() == width) {
            notify(observer, GraphEvent::evict, layer, best.top(), hit.slot, "beam_limit");
            best.pop();
        }
        best.push(hit);
    };
    for (const Slot slot : seeds) {
        evaluate(slot, {});
    }
    while (!frontier.empty()) {
        const auto next = frontier.top();
        frontier.pop();
        if (best.size() == width && Better{}(best.top(), next)) {
            result.stop = "beam_bound";
            notify(observer, GraphEvent::stop, layer, next, best.top().slot, result.stop);
            break;
        }
        ++work.expanded_nodes;
        notify(observer, GraphEvent::expand, layer, next);
        for (const Slot slot : neighbors(next.slot)) {
            ++work.edges_examined;
            evaluate(slot, next.slot);
        }
    }
    if (result.stop == "frontier_empty") {
        notify(observer, GraphEvent::stop, layer, {}, {}, result.stop);
    }
    result.retained.reserve(best.size());
    while (!best.empty()) {
        result.retained.push_back(best.top());
        best.pop();
    }
    std::ranges::reverse(result.retained);
    return result;
}

} // namespace rank241::detail
