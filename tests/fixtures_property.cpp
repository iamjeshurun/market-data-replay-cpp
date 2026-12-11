// M4 property check on every fixture file: both book structures produce identical checksums,
// statuses and states at every message. Usage: fixtures_property <file.jsonl>...
#include <fstream>
#include <iostream>
#include <string>

#include "book.hpp"

int main(int argc, char** argv) {
    long long checked = 0;
    for (int f = 1; f < argc; ++f) {
        std::ifstream in(argv[f]);
        replay::Book m;
        replay::ArrayBook a;
        std::string line;
        long long n = 0;
        while (std::getline(in, line)) {
            auto msg = replay::parse_line(line, n);
            auto sm = m.apply(msg), sa = a.apply(msg);
            if (sm != sa || m.state() != a.state() || m.checksum() != a.checksum()) {
                std::cerr << argv[f] << ": books diverge at message " << n << "\n";
                return 1;
            }
            ++n;
        }
        checked += n;
        std::cout << argv[f] << ": " << n << " messages identical\n";
    }
    std::cout << "total " << checked << "\n";
    return 0;
}
