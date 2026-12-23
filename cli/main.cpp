#include "cases.hpp"

#include <iostream>

#include "rank241/version.hpp"

namespace rank241::cli {
namespace {

constexpr auto help = R"(Rank 241
Usage: rank241 [--help | --version]
       rank241 batch --dim D [--metric l2sq|cosine] --input JSONL
       rank241 query --dim D [--metric l2sq|cosine] --input ROWS --request JSON
       rank241 explain --dim D [--metric l2sq|cosine] --input ROWS --request JSON [--out DIR]
       rank241 explain --fixture grid --request JSON --out DIR
       rank241 check --case DIR [--fixture grid|tiny|smoke | --dim D --rows ROWS]
       rank241 audit --input QUERIES --out DIR [--manifest SNAPSHOT] [--fixture grid | --dim D --rows ROWS]
       rank241 grid-pilot --input ROWS --out CSV
       rank241 graph-smoke --dim D --input ROWS --queries JSONL --out DIR

These commands use an in-memory collection. Batch accepts - for standard input.
)";

void emit(const Json& value) {
    std::cout << value.dump() << '\n';
    if (!std::cout) {
        throw Failure("write_output", "Could not write standard output", 3);
    }
}

Json execute(Session& session, const Json& payload) {
    auto& collection = session.collection;
    const auto op = as_string(required_field(payload, "op"), "op");
    if (op == "query") {
        const auto query = parse_query(payload);
        return result_json(collection, query, session.search(query));
    }
    if (op == "upsert") {
        const auto result = session.upsert(parse_record(payload));
        return Json{{"op", op}, {"changed", result.changed}, {"sequence", result.sequence}};
    }
    if (op == "erase") {
        const auto result = unwrap(collection.erase(parse_id(required_field(payload, "id"))));
        return Json{{"op", op}, {"changed", result.changed}, {"sequence", result.sequence}};
    }
    if (op == "get") {
        const auto id = parse_id(required_field(payload, "id"));
        const auto slot = collection.find(id);
        Json response{{"op", op}, {"id", id}, {"found", slot.has_value()}, {"sequence", collection.sequence()}};
        if (slot) {
            const auto vector = collection.vector(*slot);
            response["vector"] = std::vector<float>(vector.begin(), vector.end());
            response["tags"] = collection.row(*slot).tags;
        }
        return response;
    }
    throw Failure("invalid_op", "Expected upsert, get, erase or query");
}

void batch(Session& session, const std::string& path) {
    Lines lines(path);
    std::size_t accepted = 0;
    try {
        while (const auto payload = lines.next()) {
            auto response = execute(session, *payload);
            ++accepted;
            emit(response);
        }
    } catch (Failure& failure) {
        failure.line = lines.line();
        failure.committed_prefix = accepted;
        throw;
    }
}

int run(int argc, char** argv) {
    const std::string_view command = argc < 2 ? "--help" : argv[1];
    if (command == "--help" && argc <= 2) {
        std::cout << help;
        return 0;
    }
    if (command == "--version" && argc == 2) {
        std::cout << "rank241 " << version() << '\n';
        return 0;
    }
    const Arguments arguments(argc, argv);
    if (command == "batch") {
        arguments.allow({"dim", "metric", "input", "fixture", "m", "ef-construction", "seed", "variant"});
        auto session = open_memory(arguments, "", false);
        batch(session, arguments.require("input"));
        return 0;
    }
    if (command == "query" || command == "explain") {
        if (command == "query") {
            arguments.allow({"dim", "metric", "input", "request", "fixture", "m", "ef-construction", "seed", "variant"});
        } else {
            arguments.allow({"dim", "metric", "input", "request", "out", "fixture", "m", "ef-construction",
                             "seed", "variant", "trace-events", "assert", "min-recall", "min-fill"});
        }
        const auto query = parse_query(read_object(arguments.require("request")));
        auto session = open_memory(arguments, "input", true);
        if (command == "query") {
            emit(result_json(session.collection, query, session.search(query)));
        } else {
            emit(explain_command(session, query, arguments));
        }
        return 0;
    }
    if (command == "check") {
        arguments.allow({"dim", "metric", "rows", "case", "fixture", "m", "ef-construction", "seed", "variant"});
        auto session = open_memory(arguments, "rows", true);
        emit(check_command(session, arguments.require("case")));
        return 0;
    }
    if (command == "audit") {
        arguments.allow({"dim", "metric", "rows", "input", "manifest", "out", "fixture", "m",
                         "ef-construction", "seed", "variant"});
        auto session = open_memory(arguments, "rows", true);
        emit(audit_command(session, arguments));
        return 0;
    }
    if (command == "grid-pilot") {
        arguments.allow({"input", "out"});
        Collection collection({2, Metric::l2sq});
        load_rows(collection, arguments.require("input"));
        grid_pilot(collection, arguments.require("out"));
        return 0;
    }
    if (command == "graph-smoke") {
        arguments.allow({"dim", "metric", "input", "queries", "out", "variant"});
        graph_smoke(arguments);
        return 0;
    }
    throw Failure("unknown_command", "Run rank241 --help");
}

} // namespace
} // namespace rank241::cli

int main(int argc, char** argv) {
    using namespace rank241::cli;
    try {
        return run(argc, argv);
    } catch (const Failure& failure) {
        Json error{{"code", failure.code}, {"message", failure.what()}};
        if (failure.line) {
            error["line"] = *failure.line;
        }
        if (failure.committed_prefix) {
            error["committed_prefix"] = *failure.committed_prefix;
        }
        std::cerr << error.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
        return failure.exit;
    } catch (const std::exception& error) {
        std::cerr << Json{{"code", "execution_error"}, {"message", error.what()}}
                         .dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
        return 3;
    }
}
