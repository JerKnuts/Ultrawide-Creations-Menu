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
    $checksums = foreach ($mode in @('Standard', 'Ultrawide')) {
        $preset = "installer/$mode/$settingsPath"
        $settings = (Get-Content -LiteralPath $preset -Raw).Trim() -split '\r?\n'
        if ($settings.Count -ne 2 -or $settings[0] -cne '[Layout]' -or $settings[1] -cne "Mode=$mode") {
            throw "Invalid layout preset: $preset"
        }

        $modeRoot = Join-Path $stage.FullName $mode
        $plugins = New-Item -ItemType Directory -Path (Join-Path $modeRoot 'SFSE/Plugins')
        Copy-Item -LiteralPath $dll.FullName,$preset -Destination $plugins.FullName
        $archiveName = "Creation Menu Overhaul $mode-v$version.zip"
        $archive = Join-Path $stage.FullName $archiveName
        tar -a -cf $archive -C $modeRoot $pluginPath $settingsPath
        if ($LASTEXITCODE -ne 0) {
            throw "Packaging $mode failed with exit code $LASTEXITCODE."
        }
        $entries = @(tar -tf $archive)
        if ($LASTEXITCODE -ne 0 -or $entries.Count -ne 2 -or
            (Compare-Object @($pluginPath, $settingsPath) $entries -CaseSensitive)) {
            throw "Unexpected archive contents in $archive."
        }
        $hash = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
        "$hash  $archiveName"
    }
    $checksums | Set-Content -LiteralPath (Join-Path $stage.FullName 'SHA256SUMS.txt') -Encoding ASCII
    Get-ChildItem -LiteralPath $stage.FullName -File -Filter '*.zip' | Select-Object -ExpandProperty FullName
}
finally {
    $env:XMAKE_GLOBALDIR = $previousXmakeGlobalDir
    Pop-Location
}
