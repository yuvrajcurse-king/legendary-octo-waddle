# Installation / Runtime Test Report — QUADREST MSIX

**Package:** `release/QUADREST-WPF_0.8.0.0_x64.msix`  
**Date:** 2026-12-26

## Status: NOT EXECUTED (Linux environment)

This audit was performed on Linux (Kali). MSIX installation and runtime launch require Windows.

## Attempted/real checks

- Package extracted and structure validated on Linux: PASS.
- No Windows install/launch executed: NOT RUN.

## Required Windows smoke test (manual)

Run on Windows 10/11:

```powershell
# Verify package contents/signature status
powershell -ExecutionPolicy Bypass -File store\VERIFY_MSIX.ps1 -Msix release\QUADREST-WPF_0.8.0.0_x64.msix

# Install (unsigned package will require trusted test cert/signing for local sideload; Store build is Store-signed)
powershell -ExecutionPolicy Bypass -File store\TEST_INSTALLATION.ps1 -Msix release\QUADREST-WPF_0.8.0.0_x64.msix
```

Manual checklist:
- [ ] Installs without error.
- [ ] Launches from Start menu.
- [ ] Dashboard shows OS/CPU/RAM.
- [ ] All pages open: Search, Dashboard, Performance, Processes, Health, Optimizer, Storage, Network, Security, Software, Export, Settings.
- [ ] Settings > Privacy Policy opens.
- [ ] Ad consent prompt appears; accept/decline works; no crash.
- [ ] Ads: if enabled and online, confirm banner behavior; if DLL incompatible, confirm app remains functional (no crash).
- [ ] Optimizer: plan builds, apply requires confirmation, restore works.
- [ ] Startup behavior (if enabled) behaves as expected.
- [ ] Uninstall removes package: `Remove-AppxPackage -Package <PackageFullName>`.

## Result

No pass/fail can be claimed for installation/runtime on Windows because it was not executed.
