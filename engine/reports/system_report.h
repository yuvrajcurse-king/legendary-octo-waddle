// System report formatting (TXT / JSON / HTML / CSV). UTF-8 in and out, portable and unit-tested.
#pragma once
#include <cstdio>
#include <string>
#include <vector>

namespace quadrest::report {
struct Row { std::string section, name, value; };
enum class Format { Txt, Json, Html, Csv };

inline std::string json(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += (char)c;
    }
    return o + "\"";
}
inline std::string html(const std::string& s) {
    std::string o;
    for (char c : s) { if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else o += c; }
    return o;
}
inline std::string csv(std::string s) {
    if (!s.empty() && std::string("=+-@\t\r").find(s[0]) != std::string::npos) s.insert(0, "'");   // no spreadsheet formulas
    std::string o = "\"";
    for (char c : s) { if (c == '"') o += '"'; o += c; }
    return o + "\"";
}
inline std::string render(const std::vector<Row>& rows, Format f) {
    std::string o, last;
    if (f == Format::Json) {
        o = "[\n";
        for (size_t i = 0; i < rows.size(); ++i)
            o += "  {\"section\": " + json(rows[i].section) + ", \"name\": " + json(rows[i].name) + ", \"value\": " + json(rows[i].value) + (i + 1 < rows.size() ? "},\n" : "}\n");
        return o + "]\n";
    }
    if (f == Format::Csv) {
        o = "section,name,value\n";
        for (auto& r : rows) o += csv(r.section) + "," + csv(r.name) + "," + csv(r.value) + "\n";
        return o;
    }
    const bool h = f == Format::Html;
    o = h ? "<!doctype html><meta charset=\"utf-8\"><title>QUADREST report</title><body style=\"font-family:sans-serif\"><h1>QUADREST system report</h1>" : "QUADREST system report\n";
    for (auto& r : rows) {
        if (r.section != last) { last = r.section; o += h ? "<h2>" + html(last) + "</h2>" : "\n[" + last + "]\n"; }
        o += h ? "<div><b>" + html(r.name) + ":</b> " + html(r.value) + "</div>" : r.name + ": " + r.value + "\n";
    }
    return o;
}
}  // namespace quadrest::report
