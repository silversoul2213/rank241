#include "rank241/collection.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <queue>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "rank241/fingerprint.hpp"

namespace rank241 {
namespace {

constexpr Status invalid_id{"invalid_id", "id must be an integer from 0 through 9007199254740991"};
constexpr Status invalid_tag{"invalid_tag", "tags must be valid UTF-8 and contain 1 to 64 bytes"};
constexpr Status sequence_full{"sequence_full", "mutation sequence is exhausted"};

template <class T>
void reserve_for(std::vector<T>& buffer, std::size_t required) {
    if (required <= buffer.capacity()) {
        return;
    }
    const auto growth = std::min(buffer.capacity(), buffer.max_size() - buffer.capacity());
    buffer.reserve(std::max(required, buffer.capacity() + growth));
}

} // namespace

std::string_view name(Metric metric) noexcept {
    return metric == Metric::l2sq ? "l2sq" : "cosine";
}

std::string_view name(Plan plan) noexcept {
    switch (plan) {
    case Plan::exact_filtered: return "exact_filtered";
    case Plan::exact_post: return "exact_post";
    case Plan::graph_post: return "graph_post";
    case Plan::expand: return "expand";
    case Plan::static_threshold: return "static";
    case Plan::adaptive: return "adaptive";
    }
    return "unknown";
}

bool is_policy(Plan plan) noexcept {
    return plan == Plan::expand || plan == Plan::static_threshold || plan == Plan::adaptive;
}

bool Better::operator()(const Hit& lhs, const Hit& rhs) const noexcept {
    return std::tie(lhs.distance, lhs.id, lhs.slot) < std::tie(rhs.distance, rhs.id, rhs.slot);
}

bool valid_tag(std::string_view tag) noexcept {
    if (tag.empty() || tag.size() > max_tag_bytes) {
        return false;
    }
    for (std::size_t i = 0; i < tag.size();) {
        const auto lead = static_cast<unsigned char>(tag[i++]);
        if (lead < 0x80) {
            continue;
        }
        if (lead < 0xc2 || lead > 0xf4) {
            return false;
        }
        const std::size_t following = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
        if (following > tag.size() - i) {
            return false;
        }
        const auto second = static_cast<unsigned char>(tag[i]);
        if ((lead == 0xe0 && second < 0xa0) || (lead == 0xed && second >= 0xa0) ||
            (lead == 0xf0 && second < 0x90) || (lead == 0xf4 && second >= 0x90)) {
            return false;
        }
        for (std::size_t j = 0; j < following; ++j) {
            if ((static_cast<unsigned char>(tag[i++]) & 0xc0) != 0x80) {
                return false;
            }
        }
    }
    return true;
}

Collection::Collection(Settings settings) : settings_(settings) {
    if (settings.dimensions == 0 || settings.dimensions > max_dimensions ||
        (settings.metric != Metric::l2sq && settings.metric != Metric::cosine)) {
        throw std::invalid_argument("invalid collection settings");
    }
}

std::span<const float> Collection::vector(Slot slot) const noexcept {
    return std::span(vectors_).subspan(static_cast<std::size_t>(slot) * settings_.dimensions,
                                     settings_.dimensions);
}

std::optional<Slot> Collection::find(Id id) const {
    const auto found = live_.find(id);
    return found == live_.end() ? std::nullopt : std::optional{found->second};
}

std::span<const Slot> Collection::posting(const std::string& tag) const {
    const auto found = postings_.find(tag);
    return found == postings_.end() ? std::span<const Slot>{} : std::span(found->second);
}

std::size_t Collection::eligible_count(const std::optional<std::string>& tag) const {
    return tag ? posting(*tag).size() : size();
}

bool Collection::has_tag(Slot slot, std::string_view tag) const noexcept {
    const auto& tags = row(slot).tags;
    return std::ranges::find(tags, tag) != tags.end();
}

std::vector<Slot> Collection::ordered_live_slots() const {
    std::vector<Slot> slots;
    slots.reserve(size());
    for (const auto& [id, slot] : live_) {
        slots.push_back(slot);
    }
    std::ranges::sort(slots, {}, [this](Slot slot) { return row(slot).id; });
    return slots;
}

Collection Collection::canonical_copy() const {
    Collection compact(settings_);
    for (const Slot slot : ordered_live_slots()) {
        const auto& metadata = row(slot);
        const auto values = vector(slot);
        if (std::holds_alternative<Status>(compact.upsert(
                Record{metadata.id, {values.begin(), values.end()}, metadata.tags}))) {
            throw std::logic_error("Invalid live row during rebuild");
        }
    }
    compact.sequence_ = sequence_;
    return compact;
}

std::string Collection::fingerprint() const {
    Fingerprint digest;
    digest.text("rank241-corpus-v1");
    digest.text(name(settings_.metric));
    digest.integer(settings_.dimensions);
    digest.integer(size());
    for (const Slot slot : ordered_live_slots()) {
        const auto& metadata = row(slot);
        digest.integer(metadata.id);
        for (const float value : vector(slot)) {
            const auto bits = std::bit_cast<std::uint32_t>(value);
            for (unsigned shift = 0; shift < 32; shift += 8) {
                digest.byte(static_cast<std::uint8_t>(bits >> shift));
            }
        }
        digest.integer(metadata.tags.size());
        for (const auto& tag : metadata.tags) {
            digest.text(tag);
        }
    }
    return "fnv1a64:" + digest.hex();
}

CollectionMemory Collection::memory() const noexcept {
    CollectionMemory result{vectors_.size() * sizeof(float), vectors_.capacity() * sizeof(float),
        rows_.capacity() * sizeof(Row), 0,
        live_.size() * sizeof(decltype(live_)::value_type) + live_.bucket_count() * sizeof(void*), 0, 0};
    for (const auto& row : rows_) {
        result.tag_bytes += row.tags.capacity() * sizeof(std::string);
        for (const auto& tag : row.tags) result.tag_bytes += tag.size();
    }
    for (const auto& [tag, slots] : postings_) {
        result.tag_bytes += tag.size();
        result.posting_slot_bytes += slots.size() * sizeof(Slot);
        result.posting_capacity_bytes += slots.capacity() * sizeof(Slot);
    }
    return result;
}

Result<double> Collection::validate_vector(std::span<const float> values) const {
    if (values.size() != settings_.dimensions) {
        return Status{"dimension_mismatch", "vector dimension must match the collection"};
    }
    double sum_squares = 0.0;
    for (const float value : values) {
        if (!std::isfinite(value) || std::abs(value) > max_value) {
            return Status{"invalid_vector", "vector entries must be finite and in [-1e10, 1e10]"};
        }
        if (settings_.metric == Metric::cosine) {
            const double precise = value;
            sum_squares += precise * precise;
        }
    }
    if (settings_.metric == Metric::cosine && sum_squares == 0.0) {
        return Status{"zero_norm", "cosine requires a nonzero vector"};
    }
    return std::sqrt(sum_squares);
}

Result<Mutation> Collection::upsert(Record input, const CommitUpsert* commit) {
    if (input.id > max_id) {
        return invalid_id;
    }
    const auto norm = validate_vector(input.vector);
    if (const auto* error = std::get_if<Status>(&norm)) {
        return *error;
    }
    std::vector<std::string> tags;
    tags.reserve(std::min(input.tags.size(), max_tags));
    for (auto& tag : input.tags) {
        if (!valid_tag(tag)) {
            return invalid_tag;
        }
        if (std::ranges::find(tags, tag) == tags.end()) {
            if (tags.size() == max_tags) {
                return Status{"too_many_tags", "a record can have at most 32 unique tags"};
            }
            tags.push_back(std::move(tag));
        }
    }
    if (rows_.size() >= std::numeric_limits<Slot>::max() ||
        input.vector.size() > vectors_.max_size() - vectors_.size() ||
        rows_.size() == rows_.max_size()) {
        return Status{"slot_capacity", "row storage capacity reached"};
    }
    if (sequence_ == std::numeric_limits<std::uint64_t>::max()) {
        return sequence_full;
    }
    input.tags = std::move(tags);

    const auto old_slot = find(input.id);
    const auto slot = static_cast<Slot>(rows_.size());
    reserve_for(rows_, rows_.size() + 1);
    reserve_for(vectors_, vectors_.size() + input.vector.size());
    try {
        for (const auto& tag : input.tags) {
            auto& slots = postings_[tag];
            reserve_for(slots, slots.size() + 1);
        }
        const auto [entry, inserted] = live_.try_emplace(input.id, slot);
        try {
            if (commit) {
                (*commit)(input, sequence_ + 1);
            }
        } catch (...) {
            if (inserted) live_.erase(entry);
            throw;
        }
        entry->second = slot;
    } catch (...) {
        for (const auto& tag : input.tags) {
            const auto found = postings_.find(tag);
            if (found != postings_.end() && found->second.empty()) {
                postings_.erase(found);
            }
        }
        throw;
    }

    vectors_.insert(vectors_.end(), input.vector.begin(), input.vector.end());
    rows_.push_back(Row{input.id, std::get<double>(norm), std::move(input.tags)});
    for (const auto& tag : rows_.back().tags) {
        postings_.at(tag).push_back(slot);
        ++posting_work_.updates;
    }
    if (old_slot) {
        unlink(*old_slot);
    }
    return Mutation{true, ++sequence_};
}

Result<Mutation> Collection::erase(Id id, const CommitErase* commit) {
    if (id > max_id) {
        return invalid_id;
    }
    const auto found = live_.find(id);
    if (found == live_.end()) {
        return Mutation{false, sequence_};
    }
    if (sequence_ == std::numeric_limits<std::uint64_t>::max()) {
        return sequence_full;
    }
    if (commit) {
        (*commit)(id, sequence_ + 1);
    }
    unlink(found->second);
    live_.erase(found);
    return Mutation{true, ++sequence_};
}

bool Collection::restore_sequence(std::uint64_t sequence) noexcept {
    if (sequence < sequence_) return false;
    sequence_ = sequence;
    return true;
}

void Collection::unlink(Slot slot) {
    auto& stale = rows_[slot];
    for (const auto& tag : stale.tags) {
        const auto found = postings_.find(tag);
        auto& slots = found->second;
        const auto member = std::ranges::lower_bound(slots, slot);
        posting_work_.shifted_slots += static_cast<std::uint64_t>(slots.end() - member - 1);
        slots.erase(member);
        ++posting_work_.updates;
        if (slots.empty()) {
            postings_.erase(found);
        }
    }
    stale.live = false;
}

Result<double> Collection::validate_query(const Query& query) const {
    if (query.k == 0 || query.k > max_k) {
        return Status{"invalid_k", "k must be between 1 and 100"};
    }
    if (query.plan != Plan::exact_filtered && query.plan != Plan::exact_post &&
        query.plan != Plan::graph_post && !is_policy(query.plan)) {
        return Status{"invalid_plan", "unsupported plan"};
    }
    if (query.plan != Plan::exact_filtered && (query.limit < query.k || query.limit > max_limit)) {
        return Status{"invalid_limit", "limit must be between k and 65536"};
    }
    if (query.plan == Plan::graph_post && (query.ef_search < query.limit || query.ef_search > max_limit)) {
        return Status{"invalid_ef_search", "ef_search must be between limit and 65536"};
    }
    if (is_policy(query.plan) &&
        (query.planner.max_limit < query.k || query.planner.max_limit > max_limit ||
         query.planner.max_attempts == 0 || query.planner.max_attempts > 6)) {
        return Status{"invalid_planner", "Planner caps require max_limit between k and 65536 and 1 to 6 graph calls"};
    }
    if (query.tag && !valid_tag(*query.tag)) {
        return invalid_tag;
    }
    return validate_vector(query.vector);
}

double Collection::distance(std::span<const float> query, double norm, Slot slot) const noexcept {
    const auto candidate = vector(slot);
    double total = 0.0;
    if (settings_.metric == Metric::l2sq) {
        for (std::size_t i = 0; i < query.size(); ++i) {
            const double delta = static_cast<double>(query[i]) - candidate[i];
            total += delta * delta;
        }
        return total;
    }
    for (std::size_t i = 0; i < query.size(); ++i) {
        total += static_cast<double>(query[i]) * candidate[i];
    }
    return 1.0 - std::clamp(total / (norm * row(slot).norm), -1.0, 1.0);
}

Result<SearchResult> Collection::search(const Query& query, ScoredSlots* scored) const {
    if (query.plan != Plan::exact_filtered && query.plan != Plan::exact_post) {
        return Status{"graph_required", "Use the query planner for a graph plan"};
    }
    const auto prepared = validate_query(query);
    if (const auto* error = std::get_if<Status>(&prepared)) {
        return *error;
    }
    const auto norm = std::get<double>(prepared);
    SearchResult result;
    result.plan_used = query.plan;
    result.eligible_count = eligible_count(query.tag);
    const auto target = std::min(query.k, result.eligible_count);
    if (target == 0) {
        result.reason = result.stop_reason = "no_eligible";
        return result;
    }

    const auto post_filter = query.plan == Plan::exact_post;
    const auto capacity = post_filter ? std::min(query.limit, size()) : target;
    std::vector<Hit> storage;
    storage.reserve(capacity);
    std::priority_queue<Hit, std::vector<Hit>, Better> best(Better{}, std::move(storage));
    const auto consider = [&](Slot slot) {
        const Hit hit{row(slot).id, distance(query.vector, norm, slot), slot};
        if (scored) scored->mark(slot);
        ++result.counters.distance_evaluations;
        if (best.size() < capacity) {
            best.push(hit);
        } else if (Better{}(hit, best.top())) {
            best.pop();
            best.push(hit);
        }
    };
    if (query.tag && !post_filter) {
        for (const Slot slot : posting(*query.tag)) {
            consider(slot);
        }
    } else {
        for (const auto& [id, slot] : live_) {
            consider(slot);
        }
    }
    result.counters.distinct_scored_slots = result.counters.distance_evaluations;
    const auto retained = best.size();
    result.hits.reserve(target);
    while (!best.empty()) {
        const auto hit = best.top();
        best.pop();
        if (post_filter && query.tag) {
            ++result.counters.filter_checks;
            if (!has_tag(hit.slot, *query.tag)) {
                continue;
            }
        }
        result.hits.push_back(hit);
    }
    std::ranges::reverse(result.hits);
    if (post_filter) {
        result.shortlist_size = retained;
        result.eligible_in_shortlist = result.hits.size();
        result.hits.resize(std::min(target, result.hits.size()));
        result.stop_reason = result.hits.size() == target ? "filled" : "shortlist_exhausted";
    }
    result.attempts = 1;
    return result;
}

Result<std::vector<Hit>> Collection::global_rank(const Query& query) const {
    const auto prepared = validate_query(query);
    if (const auto* error = std::get_if<Status>(&prepared)) {
        return *error;
    }
    const auto norm = std::get<double>(prepared);
    std::vector<Hit> order;
    order.reserve(size());
    for (const auto& [id, slot] : live_) {
        order.push_back(Hit{id, distance(query.vector, norm, slot), slot});
    }
    std::ranges::sort(order, Better{});
    return order;
}

} // namespace rank241
