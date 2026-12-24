#include "cases.hpp"

#include <algorithm>
#include <sstream>

#include "rank241/fingerprint.hpp"
#include "schema.hpp"

namespace rank241::cli {
namespace {

constexpr std::size_t event_cap = 50'000;
constexpr std::size_t event_bytes = 5 * 1024 * 1024;
constexpr std::size_t manifest_bytes = 12 * 1024 * 1024;

std::string digest_text(std::string_view text) {
    Fingerprint digest;
    digest.text(text);
    return "fnv1a64:" + digest.hex();
}

std::string manifest_digest(Json manifest) {
    manifest.erase("digest");
    manifest.erase("case_id");
    return digest_text(manifest.dump());
}

std::string_view event_name(GraphEvent event) {
    switch (event) {
    case GraphEvent::start: return "start";
    case GraphEvent::descend: return "descend";
    case GraphEvent::expand: return "expand";
    case GraphEvent::score: return "score";
    case GraphEvent::admit: return "admit";
    case GraphEvent::reject: return "reject";
    case GraphEvent::evict: return "evict";
    case GraphEvent::shortlist: return "shortlist";
    case GraphEvent::filter: return "filter";
    case GraphEvent::emit: return "emit";
    case GraphEvent::switch_plan: return "switch";
    case GraphEvent::stop: return "stop";
    }
    throw std::logic_error("Unknown trace event");
}

struct TargetTrace {
    bool upper = false;
    bool scored = false;
    bool admitted = false;
    bool evicted = false;
};

struct TraceLog {
    const Collection& collection;
    const std::optional<std::string>& tag;
    std::size_t cap;
    std::string lines;
    Json events = Json::array();
    std::map<std::pair<std::size_t, Slot>, TargetTrace> histories;
    bool truncated = false;

    void observe(const GraphStep& step) {
        if (truncated || events.size() == cap) {
            truncated = true;
            return;
        }
        Json encoded{{"v", 1}, {"attempt", step.attempt}, {"seq", events.size() + 1},
                     {"event", event_name(step.kind)}, {"layer", step.layer}};
        const auto slot = step.hit ? std::optional(step.hit->slot)
                                   : step.kind == GraphEvent::start ? step.parent : std::nullopt;
        if (slot) {
            const auto& row = collection.row(*slot);
            encoded["slot"] = *slot;
            encoded["id"] = row.id;
            encoded["live"] = row.live;
            encoded["eligible"] = row.live && (!tag || collection.has_tag(*slot, *tag));
        }
        if (step.hit) encoded["distance"] = step.hit->distance;
        if (step.parent && step.kind != GraphEvent::start) {
            encoded["parent_slot"] = *step.parent;
            encoded["parent_id"] = collection.row(*step.parent).id;
        }
        if (!step.reason.empty()) encoded["reason"] = step.reason;
        const auto line = encoded.dump();
        if (line.size() + 1 > event_bytes - lines.size()) {
            truncated = true;
            return;
        }
        if (slot) {
            auto& target = histories[{step.attempt, *slot}];
            if (step.kind == GraphEvent::score) {
                if (step.layer == 0) target.scored = true;
                else target.upper = true;
            }
            target.admitted |= step.layer == 0 && step.kind == GraphEvent::admit;
            target.evicted |= step.layer == 0 && step.kind == GraphEvent::evict;
        }
        lines.append(line);
        lines.push_back('\n');
        events.push_back(std::move(encoded));
    }

    TargetTrace history(Slot slot, std::size_t attempt) const {
        const auto entry = histories.find({attempt, slot});
        return entry == histories.end() ? TargetTrace{} : entry->second;
    }
};

Json annotations(const Collection& collection, Json targets, const TraceLog& trace,
                 const std::vector<TargetOutcome>& outcomes, Plan plan, std::size_t attempt) {
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto& outcome = outcomes[i];
        auto& target = targets[i];
        target["in_prefix"] = plan != Plan::exact_filtered ? Json(outcome.in_prefix) : Json(nullptr);
        target["in_shortlist"] = outcome.in_shortlist ? Json(*outcome.in_shortlist) : Json(nullptr);
        target["returned"] = outcome.returned;
        target["cause"] = outcome.cause;
        target["trace_state"] = nullptr;
        target["scored_upper"] = nullptr;
        if (plan != Plan::graph_post) continue;
        if (trace.truncated) {
            target["trace_state"] = "unknown";
            continue;
        }
        const auto history = trace.history(collection.find(outcome.id).value(), attempt);
        target["scored_upper"] = history.upper;
        if (outcome.in_shortlist.value()) target["trace_state"] = "in_shortlist";
        else if (history.evicted) target["trace_state"] = "evicted";
        else if (history.admitted) target["trace_state"] = "outside_final_limit";
        else if (history.scored) target["trace_state"] = "scored_not_admitted";
        else target["trace_state"] = "never_scored";
    }
    return targets;
}

std::vector<Id> target_ids(const Json& hits) {
    std::vector<Id> ids;
    ids.reserve(hits.size());
    for (const auto& hit : hits) ids.push_back(hit.at("id").get<Id>());
    return ids;
}

std::string shell_argument(std::string_view value) {
    std::string encoded = "'";
    for (const char character : value) {
        if (character == '\'') encoded += "'\\''";
        else encoded += character;
    }
    return encoded + "'";
}

double threshold(const Arguments& args, std::string_view field) {
    const auto input = args.optional(field);
    if (!input) return 1.0;
    const auto parsed = parse_object("{\"value\":" + *input + "}");
    const auto& value = parsed.at("value");
    if (parsed.size() != 1 || !value.is_number() || value < 0 || value > 1) {
        throw Failure("invalid_threshold", "Quality thresholds must be between 0 and 1");
    }
    return value.get<double>();
}

Json make_manifest(Session& session, const Query& query, const SearchResult& answer,
                   const Json& explanation, const TraceLog& trace, const Arguments& args) {
    const auto truth = target_ids(explanation.at("targets"));
    const auto returned = hit_ids(answer.hits);
    const auto global = explanation.at("global_order").get<std::vector<Id>>();
    const bool graph = needs_graph(session.collection, query);
    const bool post = answer.plan_used == Plan::exact_post || answer.plan_used == Plan::graph_post;
    const auto limit = answer.attempt_work.empty() ? query.limit : answer.attempt_work.back().limit;
    const auto prefix = std::span(global).first(post ? std::min(global.size(), limit) : 0);
    const auto candidates = hit_ids(answer.graph_shortlist);
    const auto shortlist = answer.plan_used == Plan::graph_post ? std::optional(std::span<const Id>(candidates))
        : post ? std::optional(prefix) : std::nullopt;
    const auto outcomes = unwrap(compare_lists(truth, prefix, shortlist, returned));
    const auto mode = args.optional("assert").value_or("replay");
    if (mode != "quality" && mode != "replay") {
        throw Failure("invalid_assertion", "Choose replay or quality assertions");
    }
    Json attempt_evidence = Json::array();
    for (std::size_t i = 0; i < answer.attempt_work.size(); ++i) {
        const auto& attempt = answer.attempt_work[i];
        const auto a = hit_ids(attempt.shortlist);
        const auto r = hit_ids(attempt.hits);
        const auto p = std::span(global).first(std::min(global.size(), attempt.limit));
        const auto history = attempt.plan == Plan::graph_post ? std::optional(std::span<const Id>(a)) : std::nullopt;
        const auto compared = unwrap(compare_lists(truth, p, history, r));
        attempt_evidence.push_back(Json{{"attempt", i + 1}, {"plan", name(attempt.plan)},
            {"prefix_ids", history ? Json(std::vector<Id>(p.begin(), p.end())) : Json(nullptr)},
            {"shortlist_ids", history ? Json(a) : Json(nullptr)}, {"observed_ids", r},
            {"targets", annotations(session.collection, explanation.at("targets"), trace, compared, attempt.plan, i + 1)}});
    }
    const auto encoded_query = query_json(query);
    Json result{
        {"v", 1}, {"fixture", session.fixture}, {"source_revision", RANK241_REVISION},
        {"numeric_mode", "f32-input-f64-fixed-no-fma"},
        {"metric", name(session.collection.settings().metric)},
        {"dimensions", session.collection.settings().dimensions}, {"sequence", session.collection.sequence()},
        {"dataset_fingerprint", session.collection.fingerprint()},
        {"graph_fingerprint", graph ? Json(session.graph().fingerprint(session.collection)) : Json(nullptr)},
        {"graph_config", graph ? graph_config_json(session.config) : Json(nullptr)},
        {"query", encoded_query}, {"exact_ids", truth},
        {"prefix_ids", post ? Json(std::vector<Id>(prefix.begin(), prefix.end())) : Json(nullptr)},
        {"shortlist_ids", shortlist ? Json(std::vector<Id>(shortlist->begin(), shortlist->end())) : Json(nullptr)},
        {"observed_ids", returned},
        {"targets", annotations(session.collection, explanation.at("targets"), trace, outcomes, answer.plan_used,
                                std::max(std::size_t{1}, answer.attempts))},
        {"attempt_evidence", attempt_evidence},
        {"exact_depth", explanation.at("exact_depth")}, {"recall", explanation.at("recall")},
        {"fill", explanation.at("fill")}, {"result", explanation.at("observed")},
        {"trace", {{"events", trace.events.size()}, {"bytes", trace.lines.size()},
                   {"truncated", trace.truncated}, {"digest", digest_text(trace.lines)}}},
        {"assertions", {{"mode", mode}, {"minimum_recall", threshold(args, "min-recall")},
                        {"minimum_fill", threshold(args, "min-fill")}}},
        {"reproduce", replay_command(session, query)},
    };
    const auto digest = manifest_digest(result);
    result["digest"] = digest;
    result["case_id"] = digest.substr(8);
    validate_case(result);
    return result;
}

void check_trace(const Json& manifest, const std::filesystem::path& directory) {
    const auto content = read_text(directory / "events.jsonl", event_bytes);
    const auto& trace = manifest.at("trace");
    if (trace.at("bytes") != content.size() || trace.at("digest") != digest_text(content)) {
        throw Failure("trace_digest_mismatch", "Event bytes or digest changed", 4);
    }
    std::istringstream lines(content);
    std::size_t count = 0;
    for (std::string line; std::getline(lines, line);) {
        const auto event = parse_object(line);
        validate_event(event);
        if (event.at("seq") != ++count) {
            throw Failure("invalid_event_sequence", "Event sequence is not consecutive", 4);
        }
    }
    if (trace.at("events") != count) {
        throw Failure("trace_count_mismatch", "Event count changed", 4);
    }
}

} // namespace

Json replay_command(const Session& session, const Query& query, bool private_path) {
    if (session.fixture == "private" && !(private_path && session.storage)) return nullptr;
    auto operation = query_json(query);
    operation["op"] = "query";
    if (session.storage) {
        return "printf '%s\\n' " + shell_argument(operation.dump()) +
               " | build/release/rank241 batch --db " + shell_argument(session.storage->path().string()) + " --input -";
    }
    const auto config = needs_graph(session.collection, query)
        ? " --m " + std::to_string(session.config.m) +
          " --ef-construction " + std::to_string(session.config.ef_construction) +
          " --seed " + std::to_string(session.config.seed) +
          " --variant " + (session.config.diversify ? "diverse" : "nearest")
        : "";
    return "printf '%s\\n' " + shell_argument(operation.dump()) +
           " | build/release/rank241 batch --fixture " + session.fixture + " --input -" + config;
}

std::vector<Id> hit_ids(std::span<const Hit> hits) {
    std::vector<Id> ids;
    ids.reserve(hits.size());
    for (const auto& hit : hits) ids.push_back(hit.id);
    return ids;
}

Json explain_command(Session& session, const Query& query, const Arguments& args) {
    const auto cap = args.optional("trace-events");
    TraceLog trace{
        session.collection, query.tag,
        cap ? static_cast<std::size_t>(parse_unsigned(*cap, event_cap, "trace-events")) : event_cap,
        {}, Json::array(), {}, false,
    };
    const GraphObserver observer = [&](const GraphStep& step) { trace.observe(step); };
    const auto answer = session.search(query, &observer);
    auto explanation = explain_result(session.collection, query, answer);
    session.stamp(explanation.at("observed"));
    session.stamp(explanation.at("filtered"));
    const auto manifest = make_manifest(session, query, answer, explanation, trace, args);
    explanation["case_id"] = manifest.at("case_id");
    explanation["targets"] = manifest.at("targets");
    explanation["trace"] = manifest.at("trace");
    if (const auto out = args.optional("out")) {
        const std::filesystem::path directory(*out);
        std::filesystem::create_directories(directory);
        write_text(directory / "explanation.json", explanation.dump() + '\n');
        write_text(directory / "explanation.txt", explanation.at("summary").get<std::string>() + '\n');
        write_text(directory / "case.json", manifest.dump(2) + '\n');
        write_text(directory / "events.jsonl", trace.lines);
        write_text(directory / "replay.json", Json{{"case", manifest}, {"events", trace.events}}.dump() + '\n');
    }
    return explanation;
}

Json check_command(Session& session, const std::filesystem::path& directory) {
    const auto manifest = read_object(directory / "case.json", manifest_bytes);
    validate_case(manifest);
    const auto digest = manifest_digest(manifest);
    if (manifest.at("digest") != digest || manifest.at("case_id") != digest.substr(8)) {
        throw Failure("case_digest_mismatch", "Case fields changed. Export a new reviewed case.", 4);
    }
    check_trace(manifest, directory);
    const auto dataset = session.collection.fingerprint();
    if (manifest.at("dataset_fingerprint") != dataset) {
        throw Failure("stale_dataset", "Expected " + manifest.at("dataset_fingerprint").get<std::string>() +
            ", reopened " + dataset, 4);
    }
    const auto query = parse_query(manifest.at("query"));
    const auto& assertions = manifest.at("assertions");
    const bool replay = assertions.at("mode") == "replay";
    const bool graph = needs_graph(session.collection, query);
    const auto fingerprint = graph ? Json(session.graph().fingerprint(session.collection)) : Json(nullptr);
    const bool graph_changed = fingerprint != manifest.at("graph_fingerprint");
    if ((graph && graph_config_json(session.config) != manifest.at("graph_config")) || (replay && graph_changed)) {
        throw Failure("stale_graph", "Graph configuration or replay fingerprint changed", 4);
    }
    const auto& saved_trace = manifest.at("trace");
    const bool truncated = saved_trace.at("truncated").get<bool>();
    TraceLog trace{session.collection, query.tag,
        truncated ? saved_trace.at("events").get<std::size_t>() : event_cap, {}, Json::array(), {}, false};
    const GraphObserver observer = [&](const GraphStep& step) { trace.observe(step); };
    const auto answer = session.search(query, replay && graph ? &observer : nullptr);
    if (replay && graph && (saved_trace.at("digest") != digest_text(trace.lines) || trace.truncated != truncated)) {
        throw Failure("trace_changed", "The recorded native event stream changed", 4);
    }
    const auto explanation = explain_result(session.collection, query, answer);
    const auto exact = target_ids(explanation.at("targets"));
    if (exact != manifest.at("exact_ids").get<std::vector<Id>>() ||
        explanation.at("exact_depth") != manifest.at("exact_depth")) {
        throw Failure("changed_truth", "Exact truth or depth disagrees with the saved case", 4);
    }
    for (std::size_t i = 0; i < exact.size(); ++i) {
        for (const std::string_view field : {"global_rank", "filtered_rank", "distance"}) {
            if (explanation.at("targets")[i].at(field) != manifest.at("targets")[i].at(field)) {
                throw Failure("changed_truth", "An exact target's rank or distance changed", 4);
            }
        }
    }
    const auto observed = hit_ids(answer.hits);
    if (replay && (observed != manifest.at("observed_ids").get<std::vector<Id>>() ||
        (graph && manifest.at("shortlist_ids").is_array() &&
         hit_ids(answer.graph_shortlist) != manifest.at("shortlist_ids").get<std::vector<Id>>()))) {
        throw Failure("replay_changed", "Observed IDs or graph shortlist changed", 4);
    }
    if (!replay && !exact.empty() && (explanation.at("recall") < assertions.at("minimum_recall") ||
        explanation.at("fill") < assertions.at("minimum_fill"))) {
        throw Failure("quality_shortfall", "Recall or fill fell below the saved quality threshold", 4);
    }
    return Json{{"ok", true}, {"case_id", manifest.at("case_id")}, {"mode", assertions.at("mode")},
                {"recall", explanation.at("recall")}, {"fill", explanation.at("fill")},
                {"graph_changed", graph_changed}, {"observed_ids", observed}};
}

} // namespace rank241::cli
