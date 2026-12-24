#include "rank241/hnsw.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

#include "beam.hpp"
#include "rank241/fingerprint.hpp"

namespace rank241 {

std::optional<Status> validate_graph_config(const GraphConfig& config) noexcept {
    if (config.m < 2 || config.m > max_limit / 2) {
        return Status{"invalid_m", "M must be between 2 and 32768"};
    }
    if (config.ef_construction < config.m || config.ef_construction > max_limit) {
        return Status{"invalid_ef_construction", "ef_construction must be between M and 65536"};
    }
    return {};
}

struct Hnsw::Scorer {
    const Collection& collection;
    std::span<const float> vector;
    double norm;
    detail::Visits& marks;
    GraphWork work;
    ScoredSlots* combined = nullptr;

    Hit operator()(Slot slot) {
        if (combined) combined->mark(slot);
        ++work.distance_evaluations;
        work.distinct_scored_slots += static_cast<std::uint64_t>(marks.mark(slot));
        return Hit{collection.row(slot).id, collection.distance(vector, norm, slot), slot};
    }
};

Hnsw::Hnsw(GraphConfig config) : config_(config), random_(config.seed), log_m_(0.0) {
    if (const auto error = validate_graph_config(config)) {
        throw std::invalid_argument(std::string(error->message));
    }
    log_m_ = std::log(static_cast<double>(config.m));
}

void Hnsw::build(const Collection& collection) {
    Hnsw rebuilt(config_);
    rebuilt.nodes_.reserve(collection.slot_count());
    for (std::size_t i = 0; i < collection.slot_count(); ++i) {
        rebuilt.append(collection, static_cast<Slot>(i));
    }
    *this = std::move(rebuilt);
}

Slot Hnsw::descend(Slot entry, unsigned above, Scorer& score, const GraphObserver* observer) const {
    for (auto layer = static_cast<unsigned>(level(entry)); layer > above; --layer) {
        auto current = score(entry);
        detail::notify(observer, GraphEvent::score, layer, current);
        while (true) {
            auto best = current;
            ++score.work.expanded_nodes;
            detail::notify(observer, GraphEvent::expand, layer, current);
            for (const Slot neighbor : links(current.slot, layer)) {
                ++score.work.edges_examined;
                const auto candidate = score(neighbor);
                detail::notify(observer, GraphEvent::score, layer, candidate, current.slot);
                if (Better{}(candidate, best)) {
                    best = candidate;
                }
            }
            if (best.slot == current.slot) {
                break;
            }
            current = best;
        }
        detail::notify(observer, GraphEvent::descend, layer, current, entry);
        entry = current.slot;
    }
    return entry;
}

std::vector<Slot> Hnsw::select(const Collection& collection, std::span<const Hit> scored,
                               std::size_t capacity) const {
    std::vector<Slot> selected;
    selected.reserve(std::min(capacity, scored.size()));
    std::vector<Slot> discarded;
    for (const auto& candidate : scored) {
        if (selected.size() == capacity) {
            break;
        }
        const bool redundant = config_.diversify && std::ranges::any_of(selected, [&](Slot neighbor) {
            return collection.distance(collection.vector(candidate.slot), collection.row(candidate.slot).norm,
                                       neighbor) < candidate.distance;
        });
        if (redundant) {
            if (discarded.size() < capacity) {
                discarded.push_back(candidate.slot);
            }
        } else {
            selected.push_back(candidate.slot);
        }
    }
    const auto fill = std::min(capacity - selected.size(), discarded.size());
    selected.insert(selected.end(), discarded.begin(), discarded.begin() + static_cast<std::ptrdiff_t>(fill));
    return selected;
}

std::vector<Slot> Hnsw::reverse_links(const Collection& collection,
                                     Slot from, Slot added, unsigned layer) const {
    const auto earlier = links(from, layer);
    const auto capacity = layer == 0 ? 2 * config_.m : config_.m;
    if (earlier.size() < capacity) {
        std::vector<Slot> result;
        result.reserve(earlier.size() + 1);
        result.assign(earlier.begin(), earlier.end());
        result.push_back(added);
        return result;
    }
    std::vector<Hit> candidates;
    candidates.reserve(earlier.size() + 1);
    const auto vector = collection.vector(from);
    const auto norm = collection.row(from).norm;
    for (const Slot slot : earlier) {
        candidates.push_back({collection.row(slot).id, collection.distance(vector, norm, slot), slot});
    }
    candidates.push_back({collection.row(added).id, collection.distance(vector, norm, added), added});
    std::ranges::sort(candidates, Better{});
    return select(collection, candidates, capacity);
}

void Hnsw::append(const Collection& collection, Slot slot) {
    if (slot != nodes_.size() || slot >= collection.slot_count()) {
        throw std::invalid_argument("Graph slots must be appended in row storage order");
    }
    auto next_random = random_;
    const auto uniform = (static_cast<double>(next_random() >> 12) + 0.5) * 0x1p-52;
    const auto height = static_cast<unsigned>(std::min(32.0, std::floor(-std::log(uniform) / log_m_)));
    Node node{std::vector<std::vector<Slot>>(height + 1)};
    struct ReverseUpdate {
        Slot slot;
        unsigned layer;
        std::vector<Slot> links;
    };
    std::vector<ReverseUpdate> reverse;
    const bool promote = !entry_ || height > level(*entry_);
    if (entry_) {
        const auto last_layer = static_cast<unsigned>(std::min<std::size_t>(height, level(*entry_)));
        scored_slots_.reset(nodes_.size());
        Scorer score{collection, collection.vector(slot), collection.row(slot).norm, scored_slots_, {}};
        std::vector<Slot> seeds{descend(*entry_, last_layer, score, nullptr)};
        const auto breadth = std::min(config_.ef_construction, nodes_.size());
        for (auto layer = last_layer + 1; layer-- > 0;) {
            auto beam = detail::search_layer(seeds, breadth, nodes_.size(), layer, layer_visits_, score.work,
                [&](Slot neighbor) { return links(neighbor, layer); }, score);
            node.layers[layer] = select(collection, beam.retained, config_.m);
            for (const Slot neighbor : node.layers[layer]) {
                reverse.push_back({neighbor, layer, reverse_links(collection, neighbor, slot, layer)});
            }
            seeds.clear();
            for (const auto& hit : beam.retained) {
                seeds.push_back(hit.slot);
            }
        }
    }
    nodes_.push_back(std::move(node));
    for (auto& update : reverse) {
        nodes_[update.slot].layers[update.layer] = std::move(update.links);
    }
    random_ = std::move(next_random);
    if (promote) {
        entry_ = slot;
    }
#ifdef RANK241_GRAPH_INVARIANTS
    if (const auto error = invariant_error(collection)) {
        throw std::logic_error(std::string(error->message));
    }
#endif
}

Result<GraphCandidates> Hnsw::search(const Collection& collection, std::span<const float> vector,
                                    std::size_t limit, std::size_t breadth, const GraphObserver* observer,
                                    ScoredSlots* scored) {
    if (limit == 0 || limit > max_limit) {
        return Status{"invalid_limit", "graph limit must be between 1 and 65536"};
    }
    if (breadth < limit || breadth > max_limit) {
        return Status{"invalid_ef_search", "ef_search must be between limit and 65536"};
    }
    if (nodes_.size() != collection.slot_count()) {
        return Status{"graph_stale", "graph generations must match row storage"};
    }
    const auto norm = collection.validate_vector(vector);
    if (const auto* error = std::get_if<Status>(&norm)) {
        return *error;
    }
    GraphCandidates answer;
    if (!entry_ || collection.size() == 0) {
        detail::notify(observer, GraphEvent::stop, 0, {}, {}, answer.stop_reason);
        return answer;
    }
    scored_slots_.reset(nodes_.size());
    Scorer score{collection, vector, std::get<double>(norm), scored_slots_, {}, scored};
    detail::notify(observer, GraphEvent::start, static_cast<unsigned>(level(*entry_)), {}, *entry_);
    const std::array seeds{descend(*entry_, 0, score, observer)};
    const auto beam = detail::search_layer(seeds, std::min(breadth, nodes_.size()), nodes_.size(), 0,
        layer_visits_, score.work, [&](Slot slot) { return links(slot, 0); }, score, observer);
    answer.shortlist.reserve(std::min(limit, collection.size()));
    for (const auto& hit : beam.retained) {
        if (!collection.row(hit.slot).live) {
            ++answer.dead_dropped;
        } else if (answer.shortlist.size() < limit) {
            answer.shortlist.push_back(hit);
            detail::notify(observer, GraphEvent::shortlist, 0, hit);
        }
    }
    answer.work = score.work;
    answer.stop_reason = beam.stop;
    return answer;
}

std::optional<Status> Hnsw::invariant_error(const Collection& collection) const {
    if (nodes_.size() > collection.slot_count() || nodes_.empty() != !entry_ ||
        (entry_ && *entry_ >= nodes_.size())) {
        return Status{"graph_entry", "Invalid entry or slot count"};
    }
    std::size_t tallest = 0;
    for (std::size_t slot = 0; slot < nodes_.size(); ++slot) {
        const auto& layers = nodes_[slot].layers;
        if (layers.empty() || layers.size() > 33) {
            return Status{"graph_height", "Invalid graph tower height"};
        }
        tallest = std::max(tallest, layers.size() - 1);
        for (std::size_t layer = 0; layer < layers.size(); ++layer) {
            const auto& edges = layers[layer];
            if (edges.size() > (layer == 0 ? 2 * config_.m : config_.m)) {
                return Status{"graph_degree", "Layer degree exceeds its configured cap"};
            }
            for (auto edge = edges.begin(); edge != edges.end(); ++edge) {
                if (*edge == slot || *edge >= nodes_.size() || nodes_[*edge].layers.size() <= layer ||
                    std::find(edges.begin(), edge, *edge) != edge) {
                    return Status{"graph_edge", "Invalid, duplicate or wrong-layer edge"};
                }
            }
        }
    }
    if (entry_ && level(*entry_) != tallest) {
        return Status{"graph_entry", "Entry does not have the maximum height"};
    }
    return {};
}

GraphStats Hnsw::stats(const Collection& collection) const {
    GraphStats result;
    result.slots = nodes_.size();
    result.adjacency_bytes = nodes_.capacity() * sizeof(Node);
    result.scratch_bytes = layer_visits_.bytes() + scored_slots_.bytes();
    for (const auto& node : nodes_) {
        result.adjacency_bytes += node.layers.capacity() * sizeof(std::vector<Slot>);
        for (const auto& layer : node.layers) {
            result.edges += layer.size();
            result.adjacency_bytes += layer.capacity() * sizeof(Slot);
        }
    }
    if (!entry_) {
        return result;
    }
    result.top_layer = static_cast<int>(level(*entry_));
    std::vector<Slot> stack{*entry_};
    std::vector<bool> seen(nodes_.size());
    seen[*entry_] = true;
    while (!stack.empty()) {
        const auto slot = stack.back();
        stack.pop_back();
        ++result.reachable_slots;
        result.reachable_live += static_cast<std::size_t>(collection.row(slot).live);
        for (const Slot neighbor : links(slot, 0)) {
            if (!seen[neighbor]) {
                seen[neighbor] = true;
                stack.push_back(neighbor);
            }
        }
    }
    return result;
}

std::string Hnsw::fingerprint(const Collection& collection) const {
    Fingerprint digest;
    digest.text("rank241-hnsw");
    digest.integer(graph_version);
    digest.integer(config_.m);
    digest.integer(config_.ef_construction);
    digest.integer(config_.seed);
    digest.byte(static_cast<std::uint8_t>(config_.diversify));
    digest.integer(nodes_.size());
    digest.integer(entry_.value_or(0));
    for (std::size_t slot = 0; slot < nodes_.size(); ++slot) {
        digest.integer(collection.row(static_cast<Slot>(slot)).id);
        const auto& layers = nodes_[slot].layers;
        digest.integer(layers.size());
        for (const auto& edges : layers) {
            digest.integer(edges.size());
            for (const Slot neighbor : edges) {
                digest.integer(neighbor);
            }
        }
    }
    return "fnv1a64:" + digest.hex();
}

} // namespace rank241
