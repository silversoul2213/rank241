#include "rank241/version.hpp"

#include <cstdlib>
#include <iostream>

int main() {
    if (rank241::version() != "0.1.0") {
        std::cerr << "Engine version disagrees with phase 0 contract\n";
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
