#pragma once
// QUADREST Phase 3 - classification of running programs (by executable name only).
// Safety rule: anything System / Security / AntiCheat is `isProtected` and is NEVER named in a "close this" suggestion.
// Unknown programs are never suggested for closing either - they can only be mentioned as "using X% CPU, check if needed".
#include "intelligence/types.h"
#include <algorithm>
#include <cctype>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace quadrest::intel {

struct UserLists {
    std::set<std::string> extra[kModeCount];   // user-added executables that are evidence for a mode (index = TaskMode)
    std::set<std::string> excluded;            // never analysed, never mentioned
};

inline std::string lowerAscii(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
// "a.exe; B.exe ,c.exe" -> {"a.exe","b.exe","c.exe"}
inline std::set<std::string> parseExeList(const std::string& text) {
    std::set<std::string> out;
    std::string cur;
    auto flush = [&] {
        size_t a = cur.find_first_not_of(" \t\r\n"), b = cur.find_last_not_of(" \t\r\n");
        if (a != std::string::npos) out.insert(lowerAscii(cur.substr(a, b - a + 1)));
        cur.clear();
    };
    for (char c : text) { if (c == ';' || c == ',') flush(); else cur += c; }
    flush();
    return out;
}

inline TaskMode categoryMode(AppCategory c) {
    switch (c) {
        case AppCategory::Game: return TaskMode::Gaming;
        case AppCategory::Ide: case AppCategory::BuildTool: case AppCategory::DevRuntime: case AppCategory::Emulator: return TaskMode::Coding;
        case AppCategory::VideoEditor: return TaskMode::VideoEditing;
        case AppCategory::Encoder: case AppCategory::Compute: return TaskMode::HeavyTask;
        default: return TaskMode::Balanced;
    }
}

inline const char* categoryName(AppCategory c) {
    switch (c) {
        case AppCategory::System: return "system component";
        case AppCategory::Security: return "security software";
        case AppCategory::AntiCheat: return "anti-cheat";
        case AppCategory::Browser: return "browser";
        case AppCategory::Communication: return "chat/communication app";
        case AppCategory::Game: return "game";
        case AppCategory::Launcher: return "game launcher";
        case AppCategory::Ide: return "code editor / IDE";
        case AppCategory::BuildTool: return "build tool / compiler";
        case AppCategory::DevRuntime: return "developer runtime";
        case AppCategory::Emulator: return "emulator";
        case AppCategory::VideoEditor: return "video/3D editor";
        case AppCategory::Encoder: return "encoder / converter";
        case AppCategory::Compute: return "compute / benchmark app";
        case AppCategory::Office: return "office app";
        case AppCategory::Media: return "media player";
        case AppCategory::Utility: return "utility";
        default: return "program";
    }
}

inline const std::unordered_map<std::string, AppCategory>& catalog() {
    static const std::unordered_map<std::string, AppCategory> m = [] {
        std::unordered_map<std::string, AppCategory> t;
        auto add = [&](AppCategory c, std::initializer_list<const char*> names) { for (auto n : names) t[n] = c; };
        add(AppCategory::System, {"system", "system idle process", "registry", "memory compression", "smss.exe", "csrss.exe", "wininit.exe", "winlogon.exe",
            "services.exe", "lsass.exe", "lsm.exe", "svchost.exe", "dwm.exe", "explorer.exe", "fontdrvhost.exe", "sihost.exe", "taskhostw.exe", "ctfmon.exe",
            "audiodg.exe", "runtimebroker.exe", "wmiprvse.exe", "spoolsv.exe", "conhost.exe", "dllhost.exe", "startmenuexperiencehost.exe",
            "shellexperiencehost.exe", "textinputhost.exe", "searchhost.exe", "searchindexer.exe", "applicationframehost.exe", "taskmgr.exe",
            "securityhealthservice.exe", "securityhealthsystray.exe", "wudfhost.exe", "dashost.exe", "lockapp.exe", "unsecapp.exe", "quadrest.exe"});
        add(AppCategory::Security, {"msmpeng.exe", "nissrv.exe", "mpdefendercoreservice.exe", "mbamservice.exe", "mbam.exe", "avp.exe", "avgsvc.exe",
            "avastsvc.exe", "bdagent.exe", "sentinelagent.exe", "csfalconservice.exe", "ekrn.exe", "mcshield.exe", "nortonsecurity.exe"});
        add(AppCategory::AntiCheat, {"easyanticheat.exe", "easyanticheat_eos.exe", "beservice.exe", "beservice_x64.exe", "battleye.exe", "vgc.exe", "vgtray.exe",
            "faceitclient.exe", "faceit.exe", "gameguard.des", "xigncode.exe", "equ8.exe"});
        add(AppCategory::Browser, {"chrome.exe", "msedge.exe", "firefox.exe", "brave.exe", "opera.exe", "vivaldi.exe", "arc.exe"});
        add(AppCategory::Communication, {"discord.exe", "teams.exe", "ms-teams.exe", "slack.exe", "zoom.exe", "skype.exe", "telegram.exe", "whatsapp.exe", "signal.exe"});
        add(AppCategory::Launcher, {"steam.exe", "steamwebhelper.exe", "epicgameslauncher.exe", "galaxyclient.exe", "battle.net.exe", "origin.exe", "eadesktop.exe",
            "upc.exe", "ubisoftconnect.exe", "riotclientservices.exe", "riotclientux.exe", "xboxpcapp.exe", "gamingservices.exe"});
        add(AppCategory::Game, {"valorant-win64-shipping.exe", "cs2.exe", "csgo.exe", "dota2.exe", "league of legends.exe", "gta5.exe", "rdr2.exe", "eldenring.exe",
            "overwatch.exe", "r5apex.exe", "tslgame.exe", "cyberpunk2077.exe", "witcher3.exe", "rocketleague.exe", "fortniteclient-win64-shipping.exe",
            "minecraft.exe", "hogwartslegacy.exe", "bg3.exe", "bg3_dx11.exe", "starfield.exe", "helldivers2.exe", "palworld-win64-shipping.exe"});
        add(AppCategory::Ide, {"studio64.exe", "idea64.exe", "pycharm64.exe", "webstorm64.exe", "clion64.exe", "rider64.exe", "goland64.exe", "phpstorm64.exe",
            "devenv.exe", "code.exe", "eclipse.exe", "sublime_text.exe", "notepad++.exe", "cursor.exe", "androidstudio.exe"});
        add(AppCategory::BuildTool, {"msbuild.exe", "cl.exe", "link.exe", "clang.exe", "clang++.exe", "clang-cl.exe", "gcc.exe", "g++.exe", "cc1plus.exe", "cc1.exe",
            "ld.exe", "ninja.exe", "cmake.exe", "make.exe", "mingw32-make.exe", "rustc.exe", "cargo.exe", "dotnet.exe", "aapt2.exe", "d8.exe", "kotlinc.exe",
            "gradle.exe", "mvn.exe", "javac.exe", "vbcscompiler.exe", "tsc.exe"});
        add(AppCategory::DevRuntime, {"java.exe", "javaw.exe", "node.exe", "python.exe", "pythonw.exe", "adb.exe", "docker.exe", "dockerd.exe", "com.docker.backend.exe"});
        add(AppCategory::Emulator, {"qemu-system-x86_64.exe", "qemu-system-aarch64.exe", "emulator.exe", "hd-player.exe", "bluestacks.exe", "ldplayer.exe", "dnplayer.exe"});
        add(AppCategory::VideoEditor, {"adobe premiere pro.exe", "premiere pro.exe", "resolve.exe", "afterfx.exe", "blender.exe", "capcut.exe", "vegas220.exe", "vegas210.exe",
            "kdenlive.exe", "obs64.exe", "photoshop.exe", "lightroom.exe"});
        add(AppCategory::Encoder, {"ffmpeg.exe", "handbrake.exe", "handbrakecli.exe", "x264.exe", "x265.exe", "mediaencoder.exe", "adobe media encoder.exe"});
        add(AppCategory::Compute, {"matlab.exe", "rsession.exe", "cinebench.exe", "prime95.exe", "7z.exe", "7zg.exe", "winrar.exe", "blender-launcher.exe", "octave-gui.exe"});
        add(AppCategory::Office, {"winword.exe", "excel.exe", "powerpnt.exe", "onenote.exe", "outlook.exe", "acrord32.exe", "soffice.bin", "soffice.exe", "obsidian.exe", "notion.exe"});
        add(AppCategory::Media, {"spotify.exe", "vlc.exe", "wmplayer.exe", "itunes.exe", "musicbee.exe", "foobar2000.exe"});
        add(AppCategory::Utility, {"onedrive.exe", "dropbox.exe", "googledrivefs.exe", "megasync.exe", "everything.exe", "teamviewer.exe", "anydesk.exe", "nvidia app.exe", "nvcontainer.exe"});
        return t;
    }();
    return m;
}

inline AppInfo classifyProcess(const std::string& lowerExe, const UserLists& lists) {
    AppInfo i;
    if (lists.excluded.count(lowerExe)) { i.excluded = true; return i; }
    auto it = catalog().find(lowerExe);
    if (it != catalog().end()) i.category = it->second;
    else if (lowerExe.size() > 13 && lowerExe.compare(lowerExe.size() - 13, 13, "-shipping.exe") == 0) i.category = AppCategory::Game;       // Unreal Engine shipping builds
    i.modeHint = categoryMode(i.category);
    i.weak = i.category == AppCategory::DevRuntime;
    i.isProtected = i.category == AppCategory::System || i.category == AppCategory::Security || i.category == AppCategory::AntiCheat;
    i.mayHaveUnsavedWork = i.category == AppCategory::Browser || i.category == AppCategory::Office || i.category == AppCategory::Ide ||
                           i.category == AppCategory::VideoEditor || i.category == AppCategory::Communication;
    for (int m = 1; m < kModeCount; ++m)
        if (lists.extra[m].count(lowerExe)) { i.modeHint = (TaskMode)m; i.userDefined = true; i.weak = false; i.mayHaveUnsavedWork = true; break; }
    return i;
}

// Sum processes that share an executable name and classify each group. Excluded programs are dropped here, once.
inline std::vector<AppGroup> groupProcesses(const std::vector<ProcessInfo>& procs, const UserLists& lists) {
    std::unordered_map<std::string, size_t> idx;
    std::vector<AppGroup> out;
    for (const auto& p : procs) {
        auto it = idx.find(p.name);
        if (it == idx.end()) {
            AppGroup g;
            g.name = p.name;
            g.info = classifyProcess(p.name, lists);
            if (g.info.excluded) { idx[p.name] = (size_t)-1; continue; }
            idx[p.name] = out.size();
            out.push_back(std::move(g));
            it = idx.find(p.name);
        }
        if (it->second == (size_t)-1) continue;
        AppGroup& g = out[it->second];
        ++g.count;
        g.cpuPct += p.cpuPct;
        g.workingSet += p.workingSet;
        g.ioBps += p.ioBps;
        if (p.gpuOk) { g.gpuOk = true; g.gpuPct += p.gpuPct; }
        if (p.foreground) g.foreground = true;
    }
    return out;
}

} // namespace quadrest::intel
