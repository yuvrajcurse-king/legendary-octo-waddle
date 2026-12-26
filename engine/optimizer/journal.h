#pragma once
// QUADREST Phase 4 - undo journal text format + a file-backed store (atomic replace).
//   line 1: "QUADREST-UNDO 1"
//   then one record per line, tab separated: pid created kind original applied t exe
#include "optimizer/backend.h"
#include "safety/action.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace quadrest::opt {

inline std::string sanitizeName(std::string s) {
    for (auto& c : s) if (c == '\t' || c == '\n' || c == '\r' || (unsigned char)c < 0x20) c = '_';
    if (s.size() > 80) s.resize(80);
    return s;
}

inline std::string serializeJournal(const std::vector<UndoRecord>& v) {
    if (v.empty()) return {};
    std::string s = "QUADREST-UNDO 1\n";
    char b[160];
    for (auto& r : v) {
        snprintf(b, sizeof b, "%u\t%llu\t%d\t%llu\t%llu\t%.1f\t", r.pid, (unsigned long long)r.created, (int)r.kind, (unsigned long long)r.original, (unsigned long long)r.applied, r.t);
        s += b + sanitizeName(r.exe) + "\n";
    }
    return s;
}

struct ParsedJournal { std::vector<UndoRecord> records; unsigned malformed = 0; bool headerOk = false; };

inline ParsedJournal parseJournal(const std::string& text) {
    ParsedJournal out;
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line.rfind("QUADREST-UNDO 1", 0) != 0) { if (!text.empty()) out.malformed = 1; return out; }
    out.headerOk = true;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        std::vector<std::string> f;
        size_t pos = 0;
        for (int i = 0; i < 6; ++i) {
            size_t t = line.find('\t', pos);
            if (t == std::string::npos) break;
            f.push_back(line.substr(pos, t - pos));
            pos = t + 1;
        }
        if (f.size() != 6) { ++out.malformed; continue; }
        char* e = nullptr;
        UndoRecord r;
        r.pid = (uint32_t)std::strtoul(f[0].c_str(), &e, 10); if (*e) { ++out.malformed; continue; }
        r.created = std::strtoull(f[1].c_str(), &e, 10); if (*e) { ++out.malformed; continue; }
        long k = std::strtol(f[2].c_str(), &e, 10); if (*e || k < 0 || k > 2) { ++out.malformed; continue; }
        r.kind = (ActionKind)k;
        r.original = std::strtoull(f[3].c_str(), &e, 10); if (*e) { ++out.malformed; continue; }
        r.applied = std::strtoull(f[4].c_str(), &e, 10); if (*e) { ++out.malformed; continue; }
        r.t = std::strtod(f[5].c_str(), nullptr);
        r.exe = line.substr(pos);
        if (r.pid <= 4) { ++out.malformed; continue; }
        out.records.push_back(std::move(r));
    }
    return out;
}

class MemoryJournalStore : public IJournalStore {
public:
    bool load(std::string& out) override { if (!has_) return false; out = data_; return true; }
    bool save(const std::string& d) override { data_ = d; has_ = true; ++saves; return !failSave; }
    bool clear() override { has_ = false; data_.clear(); return true; }
    std::string data_; bool has_ = false, failSave = false; int saves = 0;
};

class FileJournalStore : public IJournalStore {
public:
    explicit FileJournalStore(std::filesystem::path p) : path_(std::move(p)) {}
    bool load(std::string& out) override {
        std::ifstream f(path_, std::ios::binary);
        if (!f) return false;
        std::ostringstream ss; ss << f.rdbuf();
        out = ss.str();
        return !out.empty();
    }
    bool save(const std::string& d) override {
        if (d.empty()) return clear();
        std::filesystem::path tmp = path_; tmp += ".tmp";
        { std::ofstream f(tmp, std::ios::binary | std::ios::trunc); if (!f) return false; f << d; f.flush(); if (!f) return false; }
        std::error_code ec;
        std::filesystem::rename(tmp, path_, ec);                 // replaces the destination atomically on Windows (MoveFileEx semantics) and POSIX
        if (ec) { std::filesystem::remove(path_, ec); ec.clear(); std::filesystem::rename(tmp, path_, ec); }
        return !ec;
    }
    bool clear() override { std::error_code ec; std::filesystem::remove(path_, ec); return !ec; }
private:
    std::filesystem::path path_;
};

} // namespace quadrest::opt
