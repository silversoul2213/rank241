#include <iostream>
#include <string_view>

#include "rank241/version.hpp"

int main(int argc, char** argv) {
    if (argc == 1 || (argc == 2 && std::string_view(argv[1]) == "--help")) {
        std::cout << "Rank 241\nUsage: rank241 [--help | --version]\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--version") {
        std::cout << "rank241 " << rank241::version() << '\n';
        return 0;
    }
    std::cerr << R"({"code":"unknown_command","message":"Run rank241 --help"})" << '\n';
    return 2;
}
