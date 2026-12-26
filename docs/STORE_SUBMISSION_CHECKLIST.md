# Microsoft Store Submission Checklist — QUADREST

Store Product ID: `w9crhx0eukzw` (from repo)  
Package: `release/QUADREST-WPF_0.8.0.0_x64.msix`

## Must be done manually (external)

- [ ] Confirm Partner Center **Product identity** for app `w9crhx0eukzw` and use exact values:
  - [ ] Identity Name
  - [ ] Publisher (`CN=...`)
  - [ ] Publisher display name
- [ ] Rebuild/package MSIX with those exact identity values (`store/STORE_RELEASE.ps1` or `wpf-msix` workflow inputs/secrets).
- [ ] Bump Version (`x.x.x.0`) above last submitted version.
- [ ] Run `store/VERIFY_MSIX.ps1` on Windows.
- [ ] Run WACK on Windows and review report (no failed required tests).
- [ ] Install/launch smoke test on clean Windows 10/11 (see `docs/INSTALLATION_TEST_REPORT.md`).
- [ ] Confirm advertising is compatible with Store policy & AdsJumbo SDK terms, or disable ads before submission.
- [ ] Upload MSIX to Partner Center (Store signs the package).
- [ ] Complete Store listing: description, screenshots, icons, age rating, privacy policy URL, support/contact URL, advertising disclosure.
- [ ] Ensure privacy policy URL is public and matches actual app behavior (see `docs/PRIVACY_AND_ADVERTISING.md`).
- [ ] Do not claim certifications/reviews not earned.

## Technical prechecks (this repo)

- [x] Manifest has no placeholder identity? **NO — placeholder present; must be replaced before Store submission.**
- [x] Package structure contains manifest/blockmap/content types/assets/exe/dll.
- [x] Full-trust desktop entry point declared.
- [x] Unnecessary firewall rule removed from source manifest.
- [x] Build scripts do not hardcode certs/Partner Center secrets.
- [ ] WACK passed (not run here).
- [ ] Install/launch tested on Windows (not run here).
- [ ] AdsJumbo x64 compatibility confirmed (not confirmed).
