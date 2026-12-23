#include <csignal>
#include <iostream>
#include <sstream>

#include "rank241/storage.hpp"

int main(int argc, char** argv) {
    using namespace rank241;
    if (argc != 5) return 2;
    const std::string_view boundary(argv[2]);
    const auto target = std::stoul(argv[3]);
    const bool disk_full = std::string_view(argv[4]) == "disk_full";
    std::size_t operation = 0;
    const auto stop = [&](std::string_view stage, std::uint64_t sequence) {
        if (boundary != stage || operation != target) return;
        std::cout << "STOP " << stage << ' ' << sequence << std::endl;
        if (disk_full) throw StorageError("disk_full", "Injected ENOSPC during a partial append");
        std::raise(SIGSTOP);
    };
    try {
        auto journal = Journal::open(argv[1], [&](StoragePoint point, std::uint64_t sequence) {
            stop(name(point), sequence);
        });
        auto rows = journal.recover();
        stop("opened", rows.sequence());
        try {
            for (std::string line; std::getline(std::cin, line);) {
                ++operation;
                std::istringstream request(line);
                char op = 0;
                request >> op;
                if (op == 'u') {
                    Id id = 0;
                    float x = 0;
                    float y = 0;
                    std::string tag;
                    if (!(request >> id >> x >> y >> tag)) return 2;
                    const auto tags = tag == "-" ? std::vector<std::string>{} : std::vector<std::string>{tag};
                    (void)std::get<Mutation>(journal.upsert(rows, {id, {x, y}, tags}));
                } else if (op == 'e') {
                    Id id = 0;
                    if (!(request >> id)) return 2;
                    (void)std::get<Mutation>(journal.erase(rows, id));
                } else if (op == 'c') {
                    journal.checkpoint(rows);
                } else {
                    return 2;
                }
                stop("before_ack", rows.sequence());
                std::cout << "ACK " << operation << ' ' << rows.sequence() << std::endl;
                stop("after_ack", rows.sequence());
            }
        } catch (const StorageError& error) {
            if (error.code != "disk_full") throw;
            try {
                (void)journal.upsert(rows, {0, {0, 0}, {}});
                return 5;
            } catch (const StorageError& retry) {
                if (retry.code != "reopen_required") throw;
                std::cout << "POISONED " << rows.sequence() << std::endl;
            }
            throw;
        }
    } catch (const StorageError& error) {
        std::cerr << error.code << ' ' << error.what() << '\n';
        return 3;
    }
    return 0;
}
