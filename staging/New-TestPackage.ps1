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
    $root = New-Item -ItemType Directory -Path (Join-Path $stage.FullName 'package')
    New-Item -ItemType Directory -Path "$root/fomod","$root/SFSE/Plugins" | Out-Null
    Copy-Item -LiteralPath $dll.FullName -Destination "$root/$pluginPath"
    $entries = @('fomod/info.xml', 'fomod/ModuleConfig.xml', $pluginPath)
    foreach ($mode in @('Standard', 'Ultrawide')) {
        $preset = "installer/$mode/$settingsPath"
        $settings = (Get-Content -LiteralPath $preset -Raw).Trim() -split '\r?\n'
        if ($settings.Count -ne 2 -or $settings[0] -cne '[Layout]' -or $settings[1] -cne "Mode=$mode") {
            throw "Invalid layout preset: $preset"
        }
        New-Item -ItemType Directory -Path "$root/$mode/SFSE/Plugins" | Out-Null
        Copy-Item -LiteralPath $preset -Destination "$root/$mode/$settingsPath"
        $entries += "$mode/$settingsPath"
    }

    Copy-Item -LiteralPath 'installer/fomod/ModuleConfig.xml' -Destination "$root/fomod"
    @"
<?xml version="1.0" encoding="UTF-8"?>
<fomod>
  <Name>Creation Menu Overhaul</Name>
  <Author>JerKnuts</Author>
  <Version>$version</Version>
</fomod>
"@ | Set-Content -LiteralPath "$root/fomod/info.xml" -Encoding UTF8

    # Every file the installer names must be in the package.
    [xml]$config = Get-Content -LiteralPath "$root/fomod/ModuleConfig.xml" -Raw
    foreach ($file in $config.SelectNodes('//file')) {
        if ($entries -cnotcontains $file.source.Replace('\', '/')) {
            throw "ModuleConfig.xml names a missing file: $($file.source)"
        }
    }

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
