#pragma once
// QUADREST - pure (no Windows API) helpers used to tie the SAME physical GPU together across different telemetry
// sources (DXGI, PDH counters, NVML, ADL, LibreHardwareMonitor). Kept separate so it can be unit-tested anywhere.
#include <cctype>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>

namespace quadrest {

// "luid_0x%08x_0x%08x" (lower-case) - the key Windows uses in PDH "GPU Engine" / "GPU Adapter Memory" instance names.
inline std::wstring luidKey(int32_t high, uint32_t low) {
    wchar_t b[64];
    swprintf(b, 64, L"luid_0x%08x_0x%08x", (unsigned)high, (unsigned)low);
    return b;
}

// Extracts the luid key from a PDH instance name, e.g.
//   "pid_4120_luid_0x00000000_0x0000D3B5_phys_0_eng_0_engtype_3D"  ->  "luid_0x00000000_0x0000d3b5"
// Returns an empty string when the instance has no luid part.
inline std::wstring luidKeyFromInstance(const std::wstring& inst) {
    size_t p = inst.find(L"luid_0x");
    if (p == std::wstring::npos) return L"";
    size_t a = p + 7;                       // after "luid_0x"
    size_t us = inst.find(L'_', a);
    if (us == std::wstring::npos || us - a != 8) return L"";
    if (inst.compare(us + 1, 2, L"0x") != 0) return L"";
    size_t b = us + 3;
    if (b + 8 > inst.size()) return L"";
    std::wstring k = inst.substr(p, b + 8 - p);
    for (auto& c : k) c = (wchar_t)std::towlower(c);
    for (size_t i = 7; i < k.size(); ++i) {   // validate: only hex digits / the single separator after the 7-char prefix
        wchar_t c = k[i];
        if (c == L'_' && i == 15) continue;
        if (c == L'x' && i == 17) continue;
        if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'))) return L"";
    }
    return k;
}

// "engtype_3D" -> "3D"  (empty if not present)
inline std::wstring engineType(const std::wstring& inst) {
    size_t p = inst.find(L"engtype_");
    return p == std::wstring::npos ? L"" : inst.substr(p + 8);
}

// Lower-case, drop (R)/(TM)/(C), drop extra spaces - so "Intel(R) UHD Graphics 770" == "intel uhd graphics 770".
inline std::wstring normGpuName(const std::wstring& n) {
    std::wstring s;
    for (wchar_t c : n) s += (wchar_t)std::towlower(c);
    for (const wchar_t* t : {L"(r)", L"(tm)", L"(c)"}) {
        size_t p;
        while ((p = s.find(t)) != std::wstring::npos) s.erase(p, wcslen(t));
    }
    std::wstring o;
    bool sp = true;
    for (wchar_t c : s) {
        if (std::iswspace(c)) { if (!sp) o += L' '; sp = true; }
        else { o += c; sp = false; }
    }
    while (!o.empty() && o.back() == L' ') o.pop_back();
    return o;
}

// Assign each "wanted" device (a DXGI adapter) to at most one "candidate" device (an NVML/ADL/LHM entry).
// Pass 1: identical normalised names.  Pass 2: one name contains the other.
// Pass 3: pair the leftovers by order ONLY when exactly as many are left on each side (otherwise the pairing would
// be a guess, so they stay unmatched = shown as N/A rather than attributed to the wrong GPU).
// Result[i] = candidate index for wanted[i], or -1.
inline std::vector<int> matchGpus(const std::vector<std::wstring>& wanted, const std::vector<std::wstring>& candidates) {
    std::vector<int> res(wanted.size(), -1);
    std::vector<bool> used(candidates.size(), false);
    std::vector<std::wstring> w, c;
    for (auto& x : wanted) w.push_back(normGpuName(x));
    for (auto& x : candidates) c.push_back(normGpuName(x));
    for (int pass = 0; pass < 2; ++pass)
        for (size_t i = 0; i < w.size(); ++i) {
            if (res[i] != -1) continue;
            for (size_t j = 0; j < c.size(); ++j) {
                if (used[j]) continue;
                bool hit = pass == 0 ? (w[i] == c[j])
                                     : (!w[i].empty() && !c[j].empty() &&
                                        (w[i].find(c[j]) != std::wstring::npos || c[j].find(w[i]) != std::wstring::npos));
                if (hit) { res[i] = (int)j; used[j] = true; break; }
            }
        }
    std::vector<size_t> lw, lc;
    for (size_t i = 0; i < res.size(); ++i) if (res[i] == -1) lw.push_back(i);
    for (size_t j = 0; j < used.size(); ++j) if (!used[j]) lc.push_back(j);
    if (!lw.empty() && lw.size() == lc.size())
        for (size_t k = 0; k < lw.size(); ++k) res[lw[k]] = (int)lc[k];
    return res;
}

// Heuristic only (labelled "likely" in the UI): a GPU with <= 512 MB dedicated memory is almost always an iGPU that
// uses shared system RAM. Real UMA detection needs a D3D12 device, which QUADREST deliberately does not create.
inline bool likelyIntegrated(uint64_t dedicatedVramBytes) { return dedicatedVramBytes <= (512ull << 20); }

} // namespace quadrest
