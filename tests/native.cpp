#include <cstdlib>
#include <iostream>
#include <limits>

#include "rank241/collection.hpp"
#include "rank241/version.hpp"

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void collection_test() {
    using namespace rank241;
    Collection rows({2, Metric::l2sq});
    require(std::holds_alternative<Mutation>(rows.upsert({9, {0, 1}, {"tie"}})), "insert ID 9");
    require(std::holds_alternative<Mutation>(rows.upsert({3, {1, 0}, {"tie", "tie", "rare"}})), "insert ID 3");
    require(rows.posting("tie").size() == 2, "posting does not duplicate tags");
    const auto old = rows.find(3).value();
    Query query;
    query.vector = {0, 0};
    query.tag = "tie";
    query.k = 1;
    auto result = std::get<SearchResult>(rows.search(query));
    require(result.hits.size() == 1 && result.hits.front().id == 3, "heap uses ascending ID tie rule");
    require(result.counters.distance_evaluations == 2, "posting scan accounts for both rows");
    const auto invalid = rows.upsert({3, {std::numeric_limits<float>::infinity(), 0}, {"tie"}});
    require(std::holds_alternative<Status>(invalid) && rows.find(3) == old && rows.sequence() == 2,
            "invalid replacement leaves the old row live");
    require(std::get<Mutation>(rows.upsert({3, {0, 0}, {}})).sequence == 3, "replace ID 3");
    require(!rows.row(old).live && rows.find(3) != old && rows.posting("rare").empty(),
            "replacement retires slot and old tags");
    require(std::get<Mutation>(rows.erase(9)).changed, "erase ID 9");
    require(!std::get<Mutation>(rows.erase(9)).changed && rows.sequence() == 4, "erase is idempotent");
    result = std::get<SearchResult>(rows.search(query));
    require(result.hits.empty() && result.eligible_count == 0 && result.reason == "no_eligible",
            "empty posting returns a successful empty search");
}

} // namespace

int main() {
    require(rank241::version() == "0.1.0", "Engine version disagrees with phase 0 contract");
    collection_test();
    return EXIT_SUCCESS;
}
