# Privacy & Advertising — QUADREST (WPF / MSIX)

## Actual app behavior (based on source inspection)

- **Local data:** monitoring data, settings, logs, reports, optimizer undo journal stored locally (AppData/QUADREST). Settings includes “Open data folder”.
- **Phone Remote:** present as concept in Win32 app; WPF app has no remote server/listener code. Manifest firewall rule was removed. Do not claim remote sharing in WPF unless feature is added.
- **Optimizer:** plans/actions shown before apply; apply/restore goes through engine controller; reversible actions supported. No personal-file deletion feature.
- **Advertising (WPF):** uses `AdsJumboWinForm.dll` (AdsJumbo.WinForm.WPF 1.5.0 NuGet). Ads requested only after user consent (`AskAdConsent` / “Ad choices”); when offline or no consent, no ad request. Ad loads `AdsJumboWinForm.BannerAds` via WindowsFormsHost and calls `ShowAd(728, 90, id)` using `adsid.txt` next to EXE. AdsJumbo may receive IP/device info when ad loads.
- **Network:** ad requests (AdsJumbo) when consented and online; no other outbound telemetry found in WPF code.

## Risks / required confirmation

- **AdsJumbo DLL architecture:** packaged DLL is x86; WPF package/app is x64 — may fail to load (BadImageFormatException). Must be tested on Windows. If incompatible, disable ad loading gracefully (already guarded) and do not claim ads work.
- **AdsJumbo + Microsoft Store / MSIX:** confirm with AdsJumbo official documentation and Microsoft Store policies that this SDK is permitted for Store-distributed MSIX desktop apps and meets age rating / ads disclosure requirements. Do not assume.
- **Privacy policy publication:** before Store submission publish a real privacy policy URL matching this behavior. Do not invent company details or certifications.
- **Advertising disclosure:** disclose banner ads and AdsJumbo data handling in Store listing and privacy policy.

## Draft policy (source of truth in app)

In-app policy text is in `desktop_wpf/PrivacyPolicyWindow.xaml.cs` (`PrivacyPolicyWindow.Policy`). Keep Store listing/privacy URL consistent with it.
