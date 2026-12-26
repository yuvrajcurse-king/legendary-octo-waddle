// Read-only storage analyzer: never deletes or changes anything, never follows links. Cross-platform.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace quadrest::storage {
namespace fs = std::filesystem;
struct Item { fs::path path; uint64_t size = 0; };
struct Result {
    uint64_t bytes = 0, files = 0, errors = 0, wasted = 0;
    std::vector<Item> folders, large;                 // top-level folders / largest files
    std::vector<std::vector<Item>> dups;              // byte-identical groups, most wasted space first
    std::vector<std::pair<std::string, uint64_t>> types;
    bool cancelled = false;
};

inline bool sameContent(const fs::path& a, const fs::path& b, const std::atomic<bool>& stop) {
    std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
    if (!x || !y) return false;
    std::vector<char> p(65536), q(65536);
    while (!stop) {
        x.read(p.data(), p.size()); y.read(q.data(), q.size());
        if (x.bad() || y.bad() || x.gcount() != y.gcount()) return false;
        if (std::memcmp(p.data(), q.data(), (size_t)x.gcount()) != 0) return false;
        if (!x) return true;
    }
    return false;
}

inline Result scan(const fs::path& root, const std::atomic<bool>& stop, std::atomic<uint64_t>& seen, uint64_t dupMin = 1 << 20) {
    Result r;
    std::map<fs::path, uint64_t> folders;
    std::map<std::string, uint64_t> types;
    std::map<uint64_t, std::vector<fs::path>> bySize;
    auto bigger = [](const Item& a, const Item& b) { return a.size > b.size; };
    std::vector<fs::path> todo{root};
    while (!todo.empty() && !stop) {
        const fs::path dir = todo.back(); todo.pop_back();
        std::error_code ec;
        fs::directory_iterator it(dir, ec), end;
        if (ec) { ++r.errors; continue; }
        for (; it != end && !stop; it.increment(ec)) {
            std::error_code e;
            const auto st = it->symlink_status(e);
            if (e) { ++r.errors; continue; }
            // Only real folders and files: links, junctions and special files are skipped.
            if (fs::is_directory(st)) { todo.push_back(it->path()); continue; }
            if (!fs::is_regular_file(st)) continue;
            const uint64_t n = it->file_size(e);
            if (e) { ++r.errors; continue; }
            r.bytes += n; ++r.files; ++seen;
            const auto rel = it->path().lexically_relative(root);
            if (std::distance(rel.begin(), rel.end()) > 1) folders[*rel.begin()] += n;
            auto u8 = it->path().extension().u8string();
            types[u8.empty() ? "(none)" : std::string(u8.begin(), u8.end())] += n;
            r.large.push_back({it->path(), n});
            std::push_heap(r.large.begin(), r.large.end(), bigger);
            if (r.large.size() > 50) { std::pop_heap(r.large.begin(), r.large.end(), bigger); r.large.pop_back(); }
            if (n >= dupMin) bySize[n].push_back(it->path());
        }
        if (ec) ++r.errors;
    }
    for (auto& [size, list] : bySize) {
        std::vector<std::vector<Item>> groups;
        if (list.size() < 2) continue;
        for (auto& p : list) {
            if (stop) break;
            auto g = std::find_if(groups.begin(), groups.end(), [&](auto& v) { return sameContent(v[0].path, p, stop); });
            if (g == groups.end()) groups.push_back({{p, size}}); else g->push_back({p, size});
        }
        for (auto& g : groups) if (g.size() > 1) { r.wasted += size * (g.size() - 1); r.dups.push_back(g); }
    }
    std::sort(r.dups.begin(), r.dups.end(), [](auto& a, auto& b) { return a[0].size * (a.size() - 1) > b[0].size * (b.size() - 1); });
    for (auto& [p, n] : folders) r.folders.push_back({p, n});
    std::sort(r.folders.begin(), r.folders.end(), bigger);
    std::sort(r.large.begin(), r.large.end(), bigger);
    r.types.assign(types.begin(), types.end());
    std::sort(r.types.begin(), r.types.end(), [](auto& a, auto& b) { return a.second > b.second; });
    r.cancelled = stop;
    return r;
}
}  // namespace quadrest::storage
