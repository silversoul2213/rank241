#include "cases.hpp"

#include <algorithm>
#include <set>
#include <unordered_set>

namespace rank241::cli {
namespace {

std::optional<std::vector<Id>> external_ids(const Json& request, std::string_view field, std::size_t maximum) {
    const auto value = request.find(field);
    if (value == request.end()) return std::nullopt;
    if (!value->is_array() || value->size() > maximum) {
        throw Failure("invalid_ids", "Invalid or oversized " + std::string(field) + " array");
    }
    std::vector<Id> ids;
    ids.reserve(value->size());
    for (const auto& entry : *value) ids.push_back(parse_id(entry));
    return ids;
}

Json audit_row(Session& session, const Json& request, const std::optional<Json>& manifest,
               const std::string& fingerprint) {
    const auto query = parse_query(request);
    (void)unwrap(session.collection.validate_query(query));
    const auto id = as_string(required_field(request, "query_id"), "query_id");
    auto observed = external_ids(request, "returned_ids", max_k);
    auto candidates = external_ids(request, "candidate_ids", max_limit);
    const bool external = observed.has_value();
    if (!external && candidates) {
        throw Failure("missing_returned_ids", "External candidate history requires returned_ids");
    }
    Json row{{"query_id", id}, {"external", external}, {"verified", true}, {"actual_external_cause", nullptr}};
    if (external && (!manifest || !manifest->contains("dataset_fingerprint") ||
        manifest->at("dataset_fingerprint") != fingerprint ||
        !manifest->contains("metric") || manifest->at("metric") != name(session.collection.settings().metric) ||
        !manifest->contains("sequence") || manifest->at("sequence") != session.collection.sequence())) {
        row["verified"] = false;
        row["reason"] = manifest ? "snapshot_mismatch" : "manifest_required";
        row["observed_ids"] = *observed;
        row["recall"] = nullptr;
        row["fill"] = nullptr;
        row["exact_depth"] = nullptr;
        row["actual_external_cause"] = "unknown";
        return row;
    }

    auto exact_query = query;
    exact_query.plan = Plan::exact_filtered;
    const auto gold = unwrap(session.collection.search(exact_query));
    const auto truth = hit_ids(gold.hits);
    const auto global = hit_ids(unwrap(session.collection.global_rank(query)));
    std::optional<std::size_t> depth;
    if (!truth.empty()) {
        depth = static_cast<std::size_t>(std::ranges::find(global, truth.back()) - global.begin()) + 1;
    }
    if (!external) {
        const auto local = session.search(query);
        observed = hit_ids(local.hits);
        if (query.plan == Plan::graph_post) candidates = hit_ids(local.graph_shortlist);
    }
    std::unordered_set<Id> valid;
    std::vector<Id> invalid;
    for (const auto record : *observed) {
        const auto slot = session.collection.find(record);
        if (!slot || (query.tag && !session.collection.has_tag(*slot, *query.tag)) || !valid.insert(record).second) {
            invalid.push_back(record);
        }
    }
    const auto overlap = std::ranges::count_if(truth, [&](Id target) { return valid.contains(target); });
    const auto denominator = static_cast<double>(truth.size());
    row.update(Json{
        {"exact_ids", truth}, {"observed_ids", *observed}, {"invalid_ids", invalid},
        {"recall", truth.empty() ? Json(nullptr) : Json(static_cast<double>(overlap) / denominator)},
        {"fill", truth.empty() ? Json(nullptr) : Json(static_cast<double>(valid.size()) / denominator)},
        {"exact_depth", depth ? Json(*depth) : Json(nullptr)},
        {"reproduce_query", query_json(query)},
        {"replay_command", replay_command(session, query, true)},
    });
    if (external) row["actual_external_cause"] = "unknown";
    if (request.contains("limit") || query.plan != Plan::exact_filtered) {
        const auto prefix = std::span(global).first(std::min(query.limit, global.size()));
        const auto comparison = compare_lists(truth, prefix,
            candidates ? std::optional(std::span<const Id>(*candidates)) : std::nullopt, *observed);
        row["targets"] = Json::array();
        if (const auto* error = std::get_if<Status>(&comparison)) {
            row["history_consistency"] = error->code;
        } else {
            for (const auto& target : std::get<std::vector<TargetOutcome>>(comparison)) {
                row["targets"].push_back(Json{{"id", target.id},
                    {"in_exact_prefix", target.in_prefix}, {"returned", target.returned},
                    {"in_external_candidates", candidates ? Json(*target.in_shortlist) : Json(nullptr)},
                    {"exact_prefix_would_lose", !target.in_prefix},
                    {"observed_outcome", candidates ? Json(target.cause) : Json("outcome_only")}});
            }
        }
    }
    return row;
}

} // namespace

Json audit_command(Session& session, const Arguments& args) {
    const auto manifest_path = args.optional("manifest");
    const auto manifest = manifest_path ? std::optional(read_object(*manifest_path)) : std::nullopt;
    const auto fingerprint = session.collection.fingerprint();
    const std::filesystem::path directory(args.require("out"));
    std::filesystem::create_directories(directory);
    std::ofstream output(directory / "audit.jsonl");
    if (!output) throw Failure("write_output", "Cannot open audit output", 3);
    Lines requests(args.require("input"));
    std::set<std::string, std::less<>> ids;
    std::size_t accepted = 0;
    std::size_t verified = 0;
    std::size_t mismatches = 0;
    Json worst = nullptr;
    try {
        while (const auto request = requests.next()) {
            const auto id = as_string(required_field(*request, "query_id"), "query_id");
            if (id.empty() || id.size() > 128 || ids.size() == 100'000 || !ids.insert(id).second) {
                throw Failure("invalid_query_id", "Query IDs must be unique, nonempty and at most 128 bytes");
            }
            const auto row = audit_row(session, *request, manifest, fingerprint);
            ++accepted;
            verified += static_cast<std::size_t>(row.at("verified").get<bool>());
            mismatches += static_cast<std::size_t>(row.value("reason", "") == "snapshot_mismatch");
            if (!row.at("recall").is_null() && (worst.is_null() || row.at("recall") < worst.at("recall"))) {
                worst = row;
            }
            output << row.dump() << '\n';
            if (!output) throw Failure("write_output", "Cannot write audit row", 3);
        }
    } catch (Failure& failure) {
        failure.line = requests.line();
        failure.committed_prefix = accepted;
        throw;
    }
    output.close();
    if (!output) throw Failure("write_output", "Cannot flush audit output", 3);
    const Json summary{{"version", 1}, {"dataset_fingerprint", fingerprint},
        {"metric", name(session.collection.settings().metric)}, {"sequence", session.collection.sequence()},
        {"queries", accepted}, {"verified", verified}, {"unverified", accepted - verified},
        {"snapshot_mismatches", mismatches}, {"worst", worst}};
    write_text(directory / "summary.json", summary.dump(2) + '\n');
    return summary;
}

} // namespace rank241::cli
