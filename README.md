# QUADREST - v0.8.0 (always-on protection + problem alerts)

Made by Yuvraj and Mrityunjay.

## New in 0.8.0
* **Phone Remote port picker**: if 8765 is already busy, use **Change port** on the Phone Remote page to type another port, or **Find free port** to pick one automatically. QUADREST restarts the listener, saves the port and shows the new phone address; pairing/PIN are unchanged.
* **Background Processes page** (sidebar): lists running apps with PID, CPU, RAM and whether they own a visible window. **Close** asks an app to close its window politely; **End task** force-closes it as a last resort. System, security and QUADREST's own processes are protected. The list auto-refreshes every 2 seconds and can be sorted/filtered.
* App and installer icon now come from `icon/pc.png` (converted to `icon/pc.ico`).
* Two installers: `dist/QUADREST-Setup-0.8.0.exe` (normal wizard) and `dist/QUADREST-Setup-0.8.0-Silent.exe` (accepts the license and installs with no dialogs; run it elevated so Windows UAC does not prompt).

## New in 0.7.1
* **Always on** (Settings > Appearance & Startup, and asked once on first start): starts with Windows hidden in the tray, keeps watching when you close the window, and warns you about problems. If QUADREST ever crashes or hangs, Windows restarts it automatically (`RegisterApplicationRestart`). The installer / uninstaller can still close it cleanly.
* **More problems it tells you about** (`engine/intelligence/alerts.h`, unit-tested): high CPU / memory / temperature / disk activity that STAYS high, a **nearly full drive** (<= 8 % or <= 5 GB free, checked live), a **low battery** (<= 15 % and unplugged), and a PC **not restarted for 14+ days**. Each alert comes with a plain advice line, has a cool-down so it never nags, and clicking the Windows notification opens the Performance page.
* The tray icon tooltip is a status light: hover to see state, CPU, RAM, health and the last alert.

# QUADREST - v0.7.0 (vivid look, Performance page, Health Score, alerts, tray)

## New in 0.7.0
* **Brighter, richer look**: gradient cards with soft highlights, glowing graph lines, tinted icon tiles, accent glows in the background, bolder text colours, crisper borders, **5 colour themes** (Ocean, Neon, Emerald, Sunset, Rose - Settings > Appearance).
* **Performance page** (under Dashboard): live per-core CPU bars, **Health Score** ring (CPU / Memory / Thermal / Storage sub-scores, unit-tested `engine/intelligence/health.h`), disk activity with R/W/latency graph, **network up/down** speed graph, **battery & power plan**, biggest memory users and drive usage.
* **Performance alerts** (`engine/intelligence/alerts.h`): a notification only when CPU / memory / temperature / disk STAY too high (not for spikes), with a cool-down. Alerts show in Windows notifications, on the Performance page and on the phone page.
* **System tray icon** (open / pause monitoring / exit), optional "close button hides to tray", **Start with Windows** (starts hidden), health badge in the header, Q icon in the title bar.
* Phone Remote page now also shows the Health Score and alerts.

## Plans & Free edition
* **Free (limited, always free)**: live monitoring, Dashboard, Performance, Background processes, safety/rollback, Restore Defaults, manual optimization, alerts, tray, startup, 2 themes.
