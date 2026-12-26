#pragma once
// QUADREST - configuration stored as a plain INI file in %LOCALAPPDATA%\QUADREST\config.ini
#include <filesystem>
#include <string>

namespace quadrest {

struct Settings {
    int intervalMs = 1000;   // monitoring interval
    bool debugLog = false;   // verbose logging
    // ---- Phase 3 (all advisory; nothing here changes the system) ----
    int taskMode = 0;        // 0 Balanced, 1 Gaming, 2 Coding, 3 Video Editing, 4 Heavy Task (chosen by the user)
    bool autoDetect = false; // OPT-IN: look at running programs to suggest a task mode. Off by default.
    bool optIdle = true, optRam = true, optCache = false;   // what "Optimize Now" on the Optimizer page includes
    bool autoRelief = false; // OPT-IN: in Gaming / Coding / Video Editing / Heavy Task, free idle background RAM by itself when memory is short. Off by default.
    std::wstring listGaming, listCoding, listVideo, listHeavy;  // extra executables (name.exe;name2.exe) that count as evidence for a mode
    std::wstring listExcluded;                                   // executables QUADREST must ignore completely
    // ---- Phase 4 ----
    bool adaptiveInterval = true;   // let the hardware-adaptive policy choose the polling interval (the Interval button switches it off)
    int syncConsent = 0;            // 0 Off (default), 1 Diagnostics, 2 Analytics. No network code exists yet; this only gates the local outbox.
    std::wstring deviceId;          // random id, created only when sync consent is first granted
    // ---- 0.6.0 Phone Remote (off by default, LAN only) ----
    bool remoteEnabled = false;     // run the phone-remote server
    bool remoteControl = true;      // the phone may switch mode / pause monitoring / restore defaults (read-only when off)
    int remotePort = 8765;
    // ---- 0.7.0 look + background behaviour ----
    int theme = 0;                  // 0 Ocean, 1 Purple, 2 Emerald, 3 Sunset, 4 Rose
    bool alerts = true;             // tell me when CPU / memory / temperature / disk stay too high
    bool onboarded = false;         // the "keep QUADREST always on?" question has been asked once
    bool trayClose = false;         // the window's close button hides QUADREST in the notification area instead of exiting
    std::wstring remotePin;         // 6 digits, created on first use; "Regenerate PIN" unpairs every phone
};

class Config {
public:
    Settings s;
    bool load(const std::filesystem::path& file);
    bool save() const;
    static std::filesystem::path appDataDir(); // %LOCALAPPDATA%\QUADREST

private:
    std::filesystem::path file_;
};

} // namespace quadrest
