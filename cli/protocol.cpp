#include "protocol.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>

namespace rank241::cli {
namespace {

std::vector<float> parse_vector(const Json& vector) {
    if (!vector.is_array() || vector.size() > max_dimensions) {
        throw Failure("invalid_vector", "vector must be an array of at most 4096 numbers");
    }
    std::vector<float> values;
    values.reserve(vector.size());
    for (const auto& entry : vector) {
        if (!entry.is_number()) {
            throw Failure("invalid_vector", "vector entries must be numbers");
        }
        const auto value = entry.get<double>();
        if (!std::isfinite(value) || std::abs(value) > static_cast<double>(max_value)) {
            throw Failure("invalid_vector", "vector entries must be finite and in [-1e10, 1e10]");
        }
        values.push_back(static_cast<float>(value));
    }
    return values;
}

} // namespace

Arguments::Arguments(int argc, char** argv) {
    for (int i = 2; i < argc; i += 2) {
        const std::string_view flag(argv[i]);
        if (!flag.starts_with("--") || flag.size() < 3 || i + 1 >= argc) {
            throw Failure("invalid_option", "Expected --name value");
        }
        if (!values_.emplace(flag.substr(2), argv[i + 1]).second) {
            throw Failure("duplicate_option", "Duplicate option " + std::string(flag));
        }
    }
}

void Arguments::allow(std::initializer_list<std::string_view> keys) const {
    for (const auto& [key, value] : values_) {
        if (std::ranges::find(keys, key) == keys.end()) {
            throw Failure("unknown_option", "Unexpected option --" + key);
        }
    }
}

std::optional<std::string> Arguments::optional(std::string_view key) const {
    const auto found = values_.find(key);
    return found == values_.end() ? std::nullopt : std::optional(found->second);
}

std::string Arguments::require(std::string_view key) const {
    auto result = optional(key);
    if (!result) {
        throw Failure("missing_option", "Required option --" + std::string(key));
    }
    return std::move(*result);
}

Lines::Lines(const std::string& path)
    : stream_(&std::cin), buffer_(max_line_bytes + 2) {
    if (path != "-") {
        file_.open(path, std::ios::binary);
        if (!file_) {
            throw Failure("open_input", "Cannot open " + path, 3);
        }
        stream_ = &file_;
    }
}

std::optional<Json> Lines::next() {
    if (stream_->peek() == std::char_traits<char>::eof()) {
        if (!stream_->eof() || stream_->bad()) {
            throw Failure("read_input", "Error reading JSON Lines input", 3);
        }
        return std::nullopt;
    }
    ++line_;
    stream_->getline(buffer_.data(), static_cast<std::streamsize>(buffer_.size()));
    if (stream_->bad()) {
        throw Failure("read_input", "Error reading JSON Lines input", 3);
    }
    const auto length = static_cast<std::size_t>(stream_->gcount()) - (stream_->eof() ? 0U : 1U);
    if (stream_->fail() || length > max_line_bytes) {
        throw Failure("line_too_long", "JSON Lines records may contain at most 262144 bytes");
    }
    return parse_object(std::string_view(buffer_.data(), length));
}

Json parse_object(std::string_view content) {
    if (content.find('\0') != std::string_view::npos) {
        throw Failure("invalid_json", "JSON inputs cannot contain raw NUL bytes");
    }
    std::array<std::set<std::string, std::less<>>, 17> keys;
    const auto check = [&](int depth, Json::parse_event_t event, Json& value) {
        if (depth < 0 || static_cast<std::size_t>(depth) >= keys.size()) {
            throw Failure("json_depth", "Nesting may contain at most 16 levels");
        }
        const auto level = static_cast<std::size_t>(depth);
        if (event == Json::parse_event_t::object_start && level + 1 < keys.size()) {
            keys[level + 1].clear();
        }
        if (event == Json::parse_event_t::key &&
            !keys[level].insert(value.get_ref<const std::string&>()).second) {
            throw Failure("duplicate_field", "Duplicate JSON object key");
        }
        return true;
    };
    try {
        auto parsed = Json::parse(content.begin(), content.end(), check);
        if (!parsed.is_object()) {
            throw Failure("expected_object", "Expected a JSON object");
        }
        return parsed;
    } catch (const Json::exception& exception) {
        throw Failure("invalid_json", exception.what());
    }
}

std::string read_text(const std::filesystem::path& path, std::size_t max_bytes) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw Failure("open_input", "Cannot open " + path.string(), 3);
    }
    std::string content;
    std::array<char, 4096> chunk;
    while (stream.read(chunk.data(), static_cast<std::streamsize>(chunk.size())) || stream.gcount()) {
        const auto count = static_cast<std::size_t>(stream.gcount());
        if (count > max_bytes - content.size()) {
            throw Failure("document_too_large", "JSON document exceeds the input byte limit");
        }
        content.append(chunk.data(), count);
    }
    if (stream.bad() || !stream.eof()) {
        throw Failure("read_input", "Cannot read " + path.string(), 3);
    }
    return content;
}

Json read_object(const std::filesystem::path& path, std::size_t max_bytes) {
    return parse_object(read_text(path, max_bytes));
}

void write_text(const std::filesystem::path& path, std::string_view content) {
    std::ofstream stream(path, std::ios::binary);
    stream.write(content.data(), static_cast<std::streamsize>(content.size()));
    stream.close();
    if (!stream) {
        throw Failure("write_output", "Cannot write " + path.string(), 3);
    }
}

const Json& required_field(const Json& object, std::string_view field) {
    const auto found = object.find(field);
    if (found == object.end()) {
        throw Failure("missing_field", "Required field " + std::string(field));
    }
    return *found;
}

std::string as_string(const Json& value, std::string_view field) {
    if (!value.is_string()) {
        throw Failure("invalid_field", "Expected a string for " + std::string(field));
    }
    return value.get<std::string>();
}

std::uint64_t as_unsigned(const Json& value, std::uint64_t maximum,
                          std::string_view error_code, std::string_view message) {
    if (value.is_number_unsigned() ||
        (value.is_number_integer() && value.get<std::int64_t>() >= 0)) {
        const auto number = value.get<std::uint64_t>();
        if (number <= maximum) {
            return number;
        }
    }
    throw Failure(error_code, message);
}

std::uint64_t parse_unsigned(std::string_view value, std::uint64_t maximum, std::string_view field) {
    std::uint64_t number = 0;
    const auto* end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end || number > maximum) {
        throw Failure("invalid_option", "Invalid integer for --" + std::string(field));
    }
    return number;
}

Id parse_id(const Json& value) {
    return as_unsigned(value, max_id, "invalid_id", "id must be an integer from 0 through 9007199254740991");
}

Settings parse_settings(const Arguments& arguments) {
    const auto dimension = parse_unsigned(arguments.require("dim"), max_dimensions, "dim");
    if (dimension == 0) {
        throw Failure("invalid_dimension", "dim must be between 1 and 4096");
    }
    const auto metric = arguments.optional("metric").value_or("l2sq");
    if (metric != "l2sq" && metric != "cosine") {
        throw Failure("invalid_metric", "metric must be l2sq or cosine");
    }
    return Settings{static_cast<std::size_t>(dimension), metric == "l2sq" ? Metric::l2sq : Metric::cosine};
}

Query parse_query(const Json& payload) {
    Query result;
    if (payload.contains("op") && payload.at("op") != "query") {
        throw Failure("invalid_op", "Expected a query object");
    }
    result.vector = parse_vector(required_field(payload, "vector"));
    if (const auto tag = payload.find("tag"); tag != payload.end()) {
        result.tag = as_string(*tag, "tag");
    }
    if (const auto k = payload.find("k"); k != payload.end()) {
        result.k = static_cast<std::size_t>(as_unsigned(*k, max_k, "invalid_k", "k must be between 1 and 100"));
    }
    if (const auto plan = payload.find("plan"); plan != payload.end()) {
        const std::array choices{Plan::exact_filtered, Plan::exact_post, Plan::graph_post,
                                 Plan::expand, Plan::static_threshold, Plan::adaptive};
        const auto choice = std::ranges::find_if(choices, [&](Plan candidate) { return *plan == name(candidate); });
        if (choice == choices.end()) throw Failure("invalid_plan", "Unknown search plan");
        result.plan = *choice;
    }
    result.limit = is_policy(result.plan) ? 4 * result.k : std::max(result.k, result.limit);
    if (const auto limit = payload.find("limit"); limit != payload.end()) {
        result.limit = static_cast<std::size_t>(
            as_unsigned(*limit, max_limit, "invalid_limit", "limit must be between k and 65536"));
    }
    result.ef_search = std::min(max_limit, 2 * result.limit);
    if (const auto breadth = payload.find("ef_search"); breadth != payload.end()) {
        result.ef_search = static_cast<std::size_t>(
            as_unsigned(*breadth, max_limit, "invalid_ef_search", "ef_search must be between limit and 65536"));
    }
    if (const auto config = payload.find("planner"); config != payload.end()) {
        if (!config->is_object()) throw Failure("invalid_planner", "planner must be an object");
        for (const auto& [key, value] : config->items()) {
            const auto count = static_cast<std::size_t>(
                as_unsigned(value, std::numeric_limits<Slot>::max(), "invalid_planner", "Expected a planner integer"));
            if (key == "threshold") result.planner.threshold = count;
            else if (key == "max_limit") result.planner.max_limit = count;
            else if (key == "max_attempts") result.planner.max_attempts = count;
            else throw Failure("invalid_planner", "Unknown planner setting " + key);
        }
    }
    return result;
}

Record parse_record(const Json& payload) {
    Record row{parse_id(required_field(payload, "id")), parse_vector(required_field(payload, "vector")), {}};
    if (const auto tags = payload.find("tags"); tags != payload.end()) {
        if (!tags->is_array()) {
            throw Failure("invalid_tag", "tags must be an array of strings");
        }
        for (const auto& tag : *tags) {
            row.tags.push_back(as_string(tag, "tags"));
        }
    }
    return row;
}

Json query_json(const Query& query) {
    Json encoded{{"vector", query.vector}, {"k", query.k}, {"plan", name(query.plan)}};
    if (query.tag) {
        encoded["tag"] = *query.tag;
    }
    if (query.plan != Plan::exact_filtered) {
        encoded["limit"] = query.limit;
    }
    if (query.plan == Plan::graph_post) {
        encoded["ef_search"] = query.ef_search;
    }
    if (is_policy(query.plan)) {
        encoded["planner"] = Json{{"threshold", query.planner.threshold}, {"max_limit", query.planner.max_limit},
                                  {"max_attempts", query.planner.max_attempts}};
    }
    return encoded;
}

Json hits_json(std::span<const Hit> hits) {
    auto encoded = Json::array();
    for (const auto& hit : hits) {
        encoded.push_back(Json{{"id", hit.id}, {"distance", hit.distance}});
    }
    return encoded;
}

Json result_json(const Collection& collection, const Query& query, const SearchResult& result) {
    const auto counters_json = [](const Counters& work, std::size_t attempts) {
        return Json{
            {"distance_evaluations", work.distance_evaluations}, {"distinct_scored_slots", work.distinct_scored_slots},
            {"filter_checks", work.filter_checks}, {"attempts", attempts},
            {"expanded_nodes", work.expanded_nodes ? Json(*work.expanded_nodes) : Json(nullptr)},
            {"edges_examined", work.edges_examined ? Json(*work.edges_examined) : Json(nullptr)},
        };
    };
    const bool post = result.plan_used == Plan::exact_post || result.plan_used == Plan::graph_post;
    const auto counters = counters_json(result.counters, result.attempts);
    auto attempts = Json::array();
    for (const auto& attempt : result.attempt_work) {
        attempts.push_back(Json{
            {"plan", name(attempt.plan)}, {"counters", counters_json(attempt.counters, 1)},
            {"stop_reason", attempt.stop_reason}, {"returned", attempt.returned},
            {"limit", attempt.limit ? Json(attempt.limit) : Json(nullptr)},
            {"ef_search", attempt.ef_search ? Json(attempt.ef_search) : Json(nullptr)},
            {"shortlist_size", attempt.limit ? Json(attempt.shortlist_size) : Json(nullptr)},
            {"eligible_in_shortlist", attempt.limit ? Json(attempt.eligible_in_shortlist) : Json(nullptr)},
            {"dead_dropped", attempt.dead_dropped ? Json(*attempt.dead_dropped) : Json(nullptr)},
        });
    }
    if (result.attempts && result.attempt_work.empty()) {
        attempts.push_back(Json{
            {"plan", name(result.plan_used)}, {"counters", counters}, {"stop_reason", result.stop_reason},
            {"limit", post ? Json(query.limit) : Json(nullptr)},
            {"ef_search", query.plan == Plan::graph_post ? Json(query.ef_search) : Json(nullptr)},
            {"returned", result.hits.size()}, {"shortlist_size", post ? Json(result.shortlist_size) : Json(nullptr)},
            {"eligible_in_shortlist", post ? Json(result.eligible_in_shortlist) : Json(nullptr)},
            {"dead_dropped", result.dead_dropped ? Json(*result.dead_dropped) : Json(nullptr)},
        });
    }
    return Json{
        {"version", 1}, {"mode", "memory"}, {"generation", 0}, {"sequence", collection.sequence()},
        {"plan_requested", name(query.plan)}, {"plan_used", name(result.plan_used)}, {"reason", result.reason},
        {"eligible_count", result.eligible_count}, {"k", query.k}, {"returned", result.hits.size()},
        {"hits", hits_json(result.hits)}, {"counters", counters}, {"stop_reason", result.stop_reason},
        {"shortlist_size", post ? Json(result.shortlist_size) : Json(nullptr)},
        {"eligible_in_shortlist", post ? Json(result.eligible_in_shortlist) : Json(nullptr)},
        {"attempts", attempts},
        {"dead_dropped", result.dead_dropped ? Json(*result.dead_dropped) : Json(nullptr)},
    };
}

Json explain_result(const Collection& collection, const Query& query, const SearchResult& answer) {
    auto ground_query = query;
    ground_query.plan = Plan::exact_filtered;
    const auto truth = unwrap(collection.search(ground_query));
    const auto global = unwrap(collection.global_rank(query));
    auto global_ids = Json::array();
    auto eligible_ids = Json::array();
    auto targets = Json::array();
    std::size_t recovered = 0;
    for (std::size_t i = 0; i < global.size(); ++i) {
        const auto& hit = global[i];
        global_ids.push_back(hit.id);
        if (query.tag && !collection.has_tag(hit.slot, *query.tag)) {
            continue;
        }
        eligible_ids.push_back(hit.id);
        if (targets.size() < truth.hits.size()) {
            const bool emitted = std::ranges::any_of(answer.hits, [&](const Hit& observed) {
                return observed.id == hit.id;
            });
            recovered += static_cast<std::size_t>(emitted);
            targets.push_back(Json{
                {"id", hit.id}, {"distance", hit.distance}, {"global_rank", i + 1},
                {"filtered_rank", eligible_ids.size()}, {"returned", emitted},
            });
        }
    }
    std::ostringstream summary;
    summary << answer.eligible_count << " of " << collection.size() << " eligible. "
            << answer.hits.size() << " of " << truth.hits.size() << " requested eligible neighbors returned.";
    if ((answer.plan_used == Plan::exact_post || answer.plan_used == Plan::graph_post) && !targets.empty()) {
        const auto limit = answer.attempt_work.empty() ? query.limit : answer.attempt_work.back().limit;
        summary << " Exact global cutoff " << limit << ". First eligible ID "
                << targets.front().at("id") << " is at rank " << targets.front().at("global_rank")
                << ". Full result needs cutoff " << targets.back().at("global_rank") << '.';
    }
    const auto denominator = static_cast<double>(truth.hits.size());
    const auto work = collection.posting_work();
    return Json{
        {"v", 1}, {"metric", name(collection.settings().metric)}, {"query", query_json(query)},
        {"live_count", collection.size()}, {"global_order", global_ids}, {"eligible_ids", eligible_ids},
        {"targets", targets}, {"exact_depth", targets.empty() ? Json(nullptr) : targets.back().at("global_rank")},
        {"graph_shortlist", answer.plan_used == Plan::graph_post ? hits_json(answer.graph_shortlist) : Json(nullptr)},
        {"observed", result_json(collection, query, answer)}, {"filtered", result_json(collection, ground_query, truth)},
        {"recall", targets.empty() ? Json(nullptr) : Json(static_cast<double>(recovered) / denominator)},
        {"fill", targets.empty() ? Json(nullptr) : Json(static_cast<double>(answer.hits.size()) / denominator)},
        {"posting_work", {{"updates", work.updates}, {"shifted_slots", work.shifted_slots}}},
        {"summary", summary.str()},
    };
}

void load_rows(Collection& collection, const std::string& path) {
    Lines lines(path);
    std::size_t applied = 0;
    try {
        while (const auto payload = lines.next()) {
            if (required_field(*payload, "op") != "upsert") {
                throw Failure("invalid_op", "Row input must contain only upsert operations");
            }
            (void)unwrap(collection.upsert(parse_record(*payload)));
            ++applied;
        }
    } catch (Failure& failure) {
        failure.line = lines.line();
        failure.committed_prefix = applied;
        throw;
    }
}

} // namespace rank241::cli
