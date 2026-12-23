#include "cases.hpp"

#include <chrono>
#include <iostream>

#include "rank241/version.hpp"

namespace rank241::cli {
namespace {

constexpr auto help = R"(Rank 241
Usage: rank241 [--help | --version]
       rank241 init --db DIR --dim D --metric l2sq|cosine [--seed N]
       rank241 load --db DIR --input ROWS
       rank241 get --db DIR --id ID
       rank241 query --db DIR --request JSON
       rank241 explain --db DIR --request JSON --out DIR
       rank241 check --db DIR --case DIR
       rank241 batch --db DIR --input JSONL
       rank241 audit --db DIR --input QUERIES --out DIR [--manifest SNAPSHOT]
       rank241 checkpoint|stats|rebuild --db DIR
       rank241 batch --dim D [--metric l2sq|cosine] --input JSONL
       rank241 query --dim D [--metric l2sq|cosine] --input ROWS --request JSON
       rank241 explain --dim D [--metric l2sq|cosine] --input ROWS --request JSON [--out DIR]
       rank241 explain --fixture grid --request JSON --out DIR
       rank241 check --case DIR [--fixture grid|tiny|smoke | --dim D --rows ROWS]
       rank241 audit --input QUERIES --out DIR [--manifest SNAPSHOT] [--fixture grid | --dim D --rows ROWS]
       rank241 grid-pilot --input ROWS --out CSV
       rank241 graph-smoke --dim D --input ROWS --queries JSONL --out DIR

Use --db for durable storage or --fixture/--dim for in-memory experiments.
Batch accepts - for standard input.
)";

void emit(const Json& value) {
    std::cout << value.dump() << '\n' << std::flush;
    if (!std::cout) {
        throw Failure("write_output", "Could not write standard output", 3);
    }
}

Json execute(Session& session, const Json& payload) {
    auto& collection = session.collection;
    const auto op = as_string(required_field(payload, "op"), "op");
    if (op == "query") {
        const auto query = parse_query(payload);
        auto result = result_json(collection, query, session.search(query));
        session.stamp(result);
        return result;
    }
    if (op == "upsert") {
        const auto result = session.upsert(parse_record(payload));
        return Json{{"op", op}, {"changed", result.changed}, {"sequence", result.sequence}};
    }
    if (op == "erase") {
        const auto result = session.erase(parse_id(required_field(payload, "id")));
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
    if (op == "stats") return session.stats();
    if (op == "rebuild") return session.rebuild();
    if (op == "checkpoint" && session.storage) {
        const auto start = std::chrono::steady_clock::now();
        session.storage->checkpoint(collection);
        const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
        auto result = session.stats();
        result["checkpoint_ms"] = elapsed.count();
        return result;
    }
    throw Failure("invalid_op", "Expected upsert, get, erase, query, stats, rebuild or durable checkpoint");
}

[[noreturn]] void storage_context(const StorageError& error, const Lines& lines, std::size_t prefix) {
    Failure context(error.code, error.what(), 3);
    context.offset = error.offset;
    context.line = lines.line();
    context.committed_prefix = prefix;
    throw context;
}

void batch(Session& session, const std::string& path) {
    Lines lines(path);
    std::size_t accepted = 0;
    try {
        while (const auto payload = lines.next()) {
            auto response = execute(session, *payload);
            ++accepted;
            if (session.storage) session.stamp(response);
            emit(response);
        }
    } catch (Failure& failure) {
        failure.line = lines.line();
        failure.committed_prefix = accepted;
        throw;
    } catch (const StorageError& error) {
        storage_context(error, lines, accepted);
    }
}

std::size_t load(Session& session, const std::string& path) {
    Lines lines(path);
    std::size_t loaded = 0;
    try {
        while (const auto payload = lines.next()) {
            if (required_field(*payload, "op") != "upsert") {
                throw Failure("invalid_op", "Row input must contain only upsert operations");
            }
            (void)session.upsert(parse_record(*payload));
            ++loaded;
        }
    } catch (Failure& failure) {
        failure.line = lines.line();
        failure.committed_prefix = loaded;
        throw;
    } catch (const StorageError& error) {
        storage_context(error, lines, loaded);
    }
    return loaded;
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
    if (command == "init") {
        arguments.allow({"db", "dim", "metric", "m", "ef-construction", "seed", "variant"});
        const auto settings = parse_settings(arguments);
        Journal::create(arguments.require("db"), {settings, parse_graph_config(arguments)});
        emit(Json{{"version", 1}, {"mode", "durable_sync_per_row"}, {"sequence", 0}, {"created", true}});
        return 0;
    }
    if (command == "load") {
        arguments.allow({"db", "input"});
        (void)arguments.require("db");
        auto session = open_session(arguments, "", true);
        const auto count = load(session, arguments.require("input"));
        emit(Json{{"version", 1}, {"mode", session.mode()}, {"sequence", session.collection.sequence()}, {"loaded", count}});
        return 0;
    }
    if (command == "get" || command == "stats" || command == "rebuild" || command == "checkpoint") {
        if (command == "get") arguments.allow({"db", "id"});
        else arguments.allow({"db"});
        (void)arguments.require("db");
        auto session = open_session(arguments, "", true);
        Json request{{"op", command}};
        if (command == "get") request["id"] = parse_unsigned(arguments.require("id"), max_id, "id");
        auto result = execute(session, request);
        session.stamp(result);
        emit(result);
        return 0;
    }
    if (command == "batch") {
        arguments.allow({"db", "dim", "metric", "input", "fixture", "m", "ef-construction", "seed", "variant"});
        auto session = open_session(arguments, "", false);
        batch(session, arguments.require("input"));
        return 0;
    }
    if (command == "query" || command == "explain") {
        if (command == "query") {
            arguments.allow({"db", "dim", "metric", "input", "request", "fixture", "m", "ef-construction", "seed", "variant"});
        } else {
            arguments.allow({"db", "dim", "metric", "input", "request", "out", "fixture", "m", "ef-construction",
                             "seed", "variant", "trace-events", "assert", "min-recall", "min-fill"});
        }
        const auto query = parse_query(read_object(arguments.require("request")));
        auto session = open_session(arguments, "input", true);
        if (command == "query") {
            auto result = result_json(session.collection, query, session.search(query));
            session.stamp(result);
            emit(result);
        } else {
            emit(explain_command(session, query, arguments));
        }
        return 0;
    }
    if (command == "check") {
        arguments.allow({"db", "dim", "metric", "rows", "case", "fixture", "m", "ef-construction", "seed", "variant"});
        auto session = open_session(arguments, "rows", true);
        emit(check_command(session, arguments.require("case")));
        return 0;
    }
    if (command == "audit") {
        arguments.allow({"db", "dim", "metric", "rows", "input", "manifest", "out", "fixture", "m",
                         "ef-construction", "seed", "variant"});
        auto session = open_session(arguments, "rows", true);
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
        if (failure.offset) error["offset"] = *failure.offset;
        std::cerr << error.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
        return failure.exit;
    } catch (const rank241::StorageError& error) {
        Json failure{{"code", error.code}, {"message", error.what()}};
        if (error.offset) failure["offset"] = *error.offset;
        std::cerr << failure.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
        return 3;
    } catch (const std::exception& error) {
        std::cerr << Json{{"code", "execution_error"}, {"message", error.what()}}
                         .dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
        return 3;
    }
}
