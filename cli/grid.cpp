#include "protocol.hpp"

#include <algorithm>
#include <array>
#include <sstream>

namespace rank241::cli {

void grid_pilot(const Collection& collection, const std::filesystem::path& out) {
    if (collection.size() != 10'000 || collection.settings().dimensions != 2 ||
        collection.settings().metric != Metric::l2sq || collection.posting("B").size() != 100 ||
        collection.posting("S").size() != 100) {
        throw Failure("not_grid", "The pilot requires the 100 by 100 grid and its B/S tags");
    }
    static constexpr std::array<std::size_t, 3> limits{40, 1000, 2000};
    struct Totals {
        std::size_t empty = 0;
        std::size_t full = 0;
        std::size_t hits = 0;
    };
    struct Mask {
        std::string_view tag;
        std::vector<std::size_t> depths;
        std::array<Totals, limits.size()> totals{};
    };
    std::array masks{Mask{"B", {}}, Mask{"S", {}}};
    for (auto& mask : masks) {
        mask.depths.reserve(10'000);
    }
    Query query;
    query.vector = {0, 0};
    for (unsigned y = 0; y < 100; ++y) {
        for (unsigned x = 0; x < 100; ++x) {
            query.vector[0] = static_cast<float>(x) + .25F;
            query.vector[1] = static_cast<float>(y) + .375F;
            const auto global = unwrap(collection.global_rank(query));
            for (auto& mask : masks) {
                std::array<std::size_t, 10> ranks{};
                std::size_t count = 0;
                for (std::size_t r = 0; r < global.size() && count < ranks.size(); ++r) {
                    if (collection.has_tag(global[r].slot, mask.tag)) {
                        ranks[count++] = r + 1;
                    }
                }
                mask.depths.push_back(ranks.back());
                for (std::size_t i = 0; i < limits.size(); ++i) {
                    const auto hits = static_cast<std::size_t>(
                        std::ranges::upper_bound(ranks, limits[i]) - ranks.begin());
                    auto& totals = mask.totals[i];
                    totals.hits += hits;
                    totals.empty += static_cast<std::size_t>(hits == 0);
                    totals.full += static_cast<std::size_t>(hits == ranks.size());
                }
            }
        }
    }
    std::ostringstream csv;
    csv << "tag,limit,queries,empty,full,hits,denominator,median_depth\n";
    for (auto& mask : masks) {
        std::ranges::sort(mask.depths);
        for (std::size_t i = 0; i < limits.size(); ++i) {
            const auto& totals = mask.totals[i];
            csv << mask.tag << ',' << limits[i] << ',' << mask.depths.size() << ','
                << totals.empty << ',' << totals.full << ',' << totals.hits << ','
                << 10 * mask.depths.size() << ',' << mask.depths[(mask.depths.size() - 1) / 2] << '\n';
        }
    }
    write_text(out, csv.str());
}

} // namespace rank241::cli
