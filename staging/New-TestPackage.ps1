[CmdletBinding()]
param(
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9-]{0,23}$')]
    [string]$Label = 'local'
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$previousXmakeGlobalDir = $env:XMAKE_GLOBALDIR

Push-Location -LiteralPath $projectRoot
try {
    $version = (Get-Content -LiteralPath VERSION -Raw).Trim()
    if ($version -notmatch '^\d+\.\d+\.\d+$') {
        throw "VERSION must contain an A.B.C release version."
    }
    if (Test-Path -LiteralPath 'build/xmake-local' -PathType Container) {
        $env:XMAKE_GLOBALDIR = (Resolve-Path -LiteralPath 'build/xmake-local').Path
    }

    xmake build CreationMenuOverhaul
    if ($LASTEXITCODE -ne 0) {
        throw "XMake failed with exit code $LASTEXITCODE."
    }
    $dll = Get-Item -LiteralPath 'build/windows/x64/release/CreationMenuOverhaul.dll'
    if ($dll.VersionInfo.ProductVersion -ne "$version.0") {
        throw "Built DLL reports version $($dll.VersionInfo.ProductVersion), expected $version.0."
    }

    $nonce = [guid]::NewGuid().ToString('N').Substring(0, 8)
    $candidateName = "Creation-Menu-Overhaul-v$version-$Label-$nonce"
    $stage = New-Item -ItemType Directory -Path "build/staging/$candidateName"
    $pluginPath = "SFSE/Plugins/$($dll.Name)"
    $settingsPath = 'SFSE/Plugins/CreationMenuOverhaul.ini'
    $docsPath = 'Docs/Creation Menu Overhaul'
    $root = New-Item -ItemType Directory -Path (Join-Path $stage.FullName 'package')
    New-Item -ItemType Directory -Path "$root/SFSE/Plugins","$root/$docsPath" | Out-Null

    if ((Get-Content -LiteralPath "installer/$settingsPath") -cnotcontains 'Mode=Auto') {
        throw 'The shipped settings file must select Mode=Auto.'
    }

    # Source file for each path in the package.
    $files = [ordered]@{
        $pluginPath = $dll.FullName
        $settingsPath = "installer/$settingsPath"
        "$docsPath/COPYING" = 'COPYING'
        "$docsPath/EXCEPTIONS" = 'EXCEPTIONS'
        "$docsPath/THIRD-PARTY-NOTICES.txt" = 'installer/licenses/THIRD-PARTY-NOTICES.txt'
    }
    foreach ($entry in $files.GetEnumerator()) {
        Copy-Item -LiteralPath $entry.Value -Destination "$root/$($entry.Key)"
    }
    @"
Creation Menu Overhaul $version
Copyright (C) 2026 JerKnuts
Licensed under GPL-3.0 with the Modding and Linking Exceptions.

Source code for this version:
https://github.com/JerKnuts/Ultrawide-Creations-Menu/tree/v$version
"@ | Set-Content -LiteralPath "$root/$docsPath/SOURCE.txt" -Encoding UTF8
    $entries = @($files.Keys) + "$docsPath/SOURCE.txt"

    $archiveName = "Creation Menu Overhaul-v$version.zip"
    $archive = Join-Path $stage.FullName $archiveName
    tar -a -cf $archive -C $root.FullName $entries
    if ($LASTEXITCODE -ne 0) {
        throw "Packaging failed with exit code $LASTEXITCODE."
    }
    $packed = @(tar -tf $archive)
    if ($LASTEXITCODE -ne 0 -or $packed.Count -ne $entries.Count -or
        (Compare-Object $entries $packed -CaseSensitive)) {
        throw "Unexpected archive contents in $archive."
    }
    $hash = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $archiveName" | Set-Content -LiteralPath (Join-Path $stage.FullName 'SHA256SUMS.txt') -Encoding ASCII
    $archive
}
finally {
    $env:XMAKE_GLOBALDIR = $previousXmakeGlobalDir
    Pop-Location
}
