# Creation Menu Overhaul test packages

Run from the project root in PowerShell.

```powershell
.\staging\New-TestPackage.ps1 -Label local
```

The script builds the current source, checks the DLL's embedded version,
and creates separate MO2-ready Standard and Ultrawide ZIPs with SHA-256
checksums under `build/staging/`.
Formal releases include a source snapshot and checksums under
`releases/<version>/`. Stage the finished release in the Ultrawide Creations
Menu folder under Starfield Modding.

Test Standard with Native Ultrawide Menus disabled and Ultrawide with it
enabled. Disable previous test builds and other Creations layout patches.
