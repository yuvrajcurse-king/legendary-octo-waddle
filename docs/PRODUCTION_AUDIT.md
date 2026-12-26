# Production audit (26 Dec 2026) - NOT release ready

## Verified here (Linux host)
- MinGW x64 cross-build of the Windows app succeeds; unit tests pass with CTest.
- Not verified: MSVC build, running on Windows, MSIX pack/install/upgrade/uninstall, installer, memory checks.

## Fixed
- Manifest had hardcoded Identity/Publisher: now placeholders.
- Run-key autostart does not work under MSIX: added startupTask; packaged app opens Startup settings.
- No firewall rule for Phone Remote in the package: added (private networks only).
- powrprof.dll now loaded from System32 only.

## Open, by priority
1. High: Phone Remote is plain HTTP, so PIN and session can be read by others on the Wi-Fi. Add TLS or keep view-only.
2. High: test the packaged app on Windows 10/11, including optimizer, rollback and remote.
3. Medium: with MSIX autostart the window opens normally (no --tray); the in-app startup switch cannot read its state.
4. Medium: confirm paid unlock complies with current Store payment policy before submitting.
5. ARM64: not built or tested.

## Ads
Native app: optional WebView2 banner (build option QUADREST_ADS), not compiled or tested yet. The WPF prototype integrates AdsJumbo 1.5.0: always on, all pages, after a one-time consent prompt; not built or tested. AdsJumbo's NuGet packages date from 2020 and its native one targets UWP, not this Win32 app. Other providers were not researched.

## Partner Center (manual)
Copy Identity Name, Publisher and Publisher display name exactly; host a privacy policy URL; add screenshots, description, age rating; justify runFullTrust.
