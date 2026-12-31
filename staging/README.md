# Creation Menu Overhaul packaging

Run from the project root in PowerShell.

```powershell
.\staging\New-TestPackage.ps1 -Label local
```

The script builds the current source, checks the DLL's embedded version,
and creates one mod-manager ZIP, with the license files, and its SHA-256
checksum under `build/staging/`.
Formal releases also keep a source snapshot and checksums under
`releases/<version>/`.

With `Mode=Auto`, test a 16:9 display without Native Ultrawide Menus, a 21:9
display with it (Ultrawide), and a 21:9 display without it (Standard with side
bars). Disable previous test builds and other Creations layout patches.
