#pragma once
// QUADREST Phase 4 - tiny, dependency-free helpers for signed tokens: base64url and a flat-JSON reader.
// The JSON reader is NOT a general parser: it reads top-level "key": value pairs (string / number / bool / array of strings /
// array of numbers) from a document that has already passed signature verification.
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace quadrest::saas {

inline std::string b64urlEncode(const std::string& in) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string o;
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        uint32_t v = ((uint8_t)in[i] << 16) | ((uint8_t)in[i + 1] << 8) | (uint8_t)in[i + 2];
        o += T[v >> 18]; o += T[(v >> 12) & 63]; o += T[(v >> 6) & 63]; o += T[v & 63];
    }
    if (i + 1 == in.size()) { uint32_t v = (uint8_t)in[i] << 16; o += T[v >> 18]; o += T[(v >> 12) & 63]; }
    else if (i + 2 == in.size()) { uint32_t v = ((uint8_t)in[i] << 16) | ((uint8_t)in[i + 1] << 8); o += T[v >> 18]; o += T[(v >> 12) & 63]; o += T[(v >> 6) & 63]; }
    return o;
}

inline bool b64urlDecode(const std::string& in, std::string& out) {
    out.clear();
    uint32_t acc = 0; int bits = 0;
    for (char c : in) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '-') v = 62;
        else if (c == '_') v = 63;
        else return false;                       // no padding, no whitespace, no standard-base64 alphabet: strict on purpose
        acc = (acc << 6) | (uint32_t)v; bits += 6;
        if (bits >= 8) { bits -= 8; out += (char)((acc >> bits) & 0xFF); }
    }
    return (in.size() % 4) != 1;
}

struct FlatJson {
    explicit FlatJson(std::string s) : t(std::move(s)) {}
    std::optional<std::string> str(const std::string& key) const {
        size_t p = find(key); if (p == npos || p >= t.size() || t[p] != '"') return std::nullopt;
        std::string o; ++p;
        while (p < t.size() && t[p] != '"') { if (t[p] == '\\' && p + 1 < t.size()) ++p; o += t[p++]; }
        if (p >= t.size()) return std::nullopt;
        return o;
    }
    std::optional<double> num(const std::string& key) const {
        size_t p = find(key); if (p == npos) return std::nullopt;
        char* e = nullptr; double v = std::strtod(t.c_str() + p, &e);
        if (e == t.c_str() + p) return std::nullopt;
        return v;
    }
    std::optional<bool> boolean(const std::string& key) const {
        size_t p = find(key); if (p == npos) return std::nullopt;
        if (t.compare(p, 4, "true") == 0) return true;
        if (t.compare(p, 5, "false") == 0) return false;
        return std::nullopt;
    }
    std::vector<std::string> strArray(const std::string& key) const {
        std::vector<std::string> out;
        size_t p = find(key); if (p == npos || p >= t.size() || t[p] != '[') return out;
        ++p;
        while (p < t.size() && t[p] != ']') {
            if (t[p] == '"') { std::string o; ++p; while (p < t.size() && t[p] != '"') { if (t[p] == '\\' && p + 1 < t.size()) ++p; o += t[p++]; } out.push_back(o); }
            ++p;
        }
        return out;
    }
private:
    static constexpr size_t npos = std::string::npos;
    size_t find(const std::string& key) const {
        const std::string pat = "\"" + key + "\"";
        size_t p = 0;
        while ((p = t.find(pat, p)) != npos) {
            size_t q = p + pat.size();
            while (q < t.size() && (t[q] == ' ' || t[q] == '\t' || t[q] == '\n' || t[q] == '\r')) ++q;
            if (q < t.size() && t[q] == ':') {
                ++q;
                while (q < t.size() && (t[q] == ' ' || t[q] == '\t' || t[q] == '\n' || t[q] == '\r')) ++q;
                return q;
            }
            p += pat.size();
        }
        return npos;
    }
    std::string t;
};

} // namespace quadrest::saas
