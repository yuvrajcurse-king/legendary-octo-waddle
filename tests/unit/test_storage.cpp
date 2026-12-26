#include <cstdio>
#include "storage/analyzer.h"
int main() {
    namespace fs = std::filesystem;
    const auto d = fs::temp_directory_path() / "quadrest_st_test";
    fs::remove_all(d); fs::create_directories(d / "sub");
    std::ofstream(d / "a.txt") << "same"; std::ofstream(d / "sub" / "b.txt") << "same"; std::ofstream(d / "c.bin") << "diff";
    std::atomic<bool> stop{false}; std::atomic<uint64_t> seen{0};
    auto r = quadrest::storage::scan(d, stop, seen, 1);
    const bool ok = r.files == 3 && r.bytes == 12 && r.dups.size() == 1 && r.wasted == 4 && r.folders.size() == 1;
    fs::remove_all(d);
    std::puts(ok ? "storage OK" : "storage FAILED");
    return ok ? 0 : 1;
}
