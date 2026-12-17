[CmdletBinding()]
param(
    [ValidateSet('review', 'standard', 'suite')]
    [string[]]$Profile = @('review', 'standard', 'suite'),
    [switch]$Browser,
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$qtBin = Split-Path -Parent (Get-Command qmake.exe -CommandType Application).Source
$qtPlugins = (& "$qtBin\qmake.exe" -query QT_INSTALL_PLUGINS).Trim()
$settings = @{
    review = @('CONFIG+=stable_release', 'CONFIG+=release_checks')
    standard = @('CONFIG+=airwave', 'CONFIG+=release_checks')
    suite = @('CONFIG+=stable_release', 'CONFIG+=release_checks', 'CONFIG+=room_checks')
}

function Invoke-OfflineCheck {
    param([string]$Executable, [string[]]$Options)
    Push-Location -LiteralPath (Split-Path -Parent $Executable)
    try {
        & $Executable @Options
        if ($LASTEXITCODE -ne 0) {
            throw "$Executable failed with exit code $LASTEXITCODE"
        }
    } finally {
        Pop-Location
    }
}

$originalPath = $env:PATH
$originalPlatform = $env:QT_QPA_PLATFORM
$originalPlugins = $env:QT_PLUGIN_PATH
$originalFonts = $env:QT_QPA_FONTDIR
try {
    $env:PATH = "$qtBin;$root\third_party\libssh\bin;$originalPath"
    $pluginPaths = @($qtPlugins) + @($originalPlugins -split ';' | Where-Object { $_ })
    $env:QT_PLUGIN_PATH = $pluginPaths -join ';'
    if (!($pluginPaths | Where-Object { Test-Path -LiteralPath "$_\iconengines\qsvgicon.dll" })) {
        throw 'Install the Qt SVG plugin for the active Qt kit before running UI checks.'
    }
    if (!$originalFonts) { $env:QT_QPA_FONTDIR = "$root\resources\fonts\Montserrat" }
    foreach ($name in $Profile) {
        $build = Join-Path $root "dist\checks\$name"
        if (!$SkipBuild) {
            $null = New-Item -ItemType Directory -Path $build -Force
            Push-Location -LiteralPath $build
            try {
                $flags = $settings[$name]
                & "$qtBin\qmake.exe" "$root\ACS_Wynn_Builder.pro" @flags
                if ($LASTEXITCODE -ne 0) { throw "qmake failed for $name" }
                & nmake.exe /NOLOGO
                if ($LASTEXITCODE -ne 0) { throw "nmake failed for $name" }
            } finally {
                Pop-Location
            }
        }
        $binary = if ($name -eq 'suite') { 'SuiteChecks.exe' } else { 'TowersChecks.exe' }
        $exe = Join-Path $build "release\$binary"
        if (!(Test-Path -LiteralPath $exe)) { throw "Missing $exe" }
        Copy-Item -LiteralPath "$root\resources\ap_groups.json" -Destination "$build\release\ap_groups.json"
        $env:QT_QPA_PLATFORM = 'offscreen'
        Invoke-OfflineCheck -Executable $exe
        if ($Browser -and $name -eq 'review') {
            $env:QT_QPA_PLATFORM = 'windows'
            $options = @('--airwave-smoke', '--paged-report', '--single-report')
            Invoke-OfflineCheck -Executable $exe -Options ($options + '--catalog-report')
            Invoke-OfflineCheck -Executable $exe -Options ($options + '--delete-reports')
            Invoke-OfflineCheck -Executable $exe -Options ($options + '--delete-reports' + '--wrong-review')
        }
    }
} finally {
    $env:PATH = $originalPath
    $env:QT_QPA_PLATFORM = $originalPlatform
    $env:QT_PLUGIN_PATH = $originalPlugins
    $env:QT_QPA_FONTDIR = $originalFonts
}
