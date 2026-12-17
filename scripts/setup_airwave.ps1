# Build dependency only. Run from PowerShell before qmake CONFIG+=airwave.
$ErrorActionPreference = 'Stop'
$version = '1.0.4402.50'
$hash = 'CE932A5FC2E49A050839434EEC3D31F8FF0B7CB8E2FFCC79CB541B256F4B1F2B'
$dist = Join-Path (Split-Path -Parent $PSScriptRoot) 'dist'
$null = New-Item -ItemType Directory -Path $dist -Force
$target = Join-Path $dist "webview2-$version"
$package = Join-Path $dist "microsoft.web.webview2.$version.nupkg"
if (!(Test-Path -LiteralPath $package)) {
    Invoke-WebRequest "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$version/microsoft.web.webview2.$version.nupkg" -OutFile $package
}
if ((Get-FileHash -LiteralPath $package -Algorithm SHA256).Hash -ne $hash) {
    throw 'WebView2 SDK checksum mismatch.'
}
if (!(Test-Path -LiteralPath $target)) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($package, $target)
}
foreach ($item in 'build/native/include/WebView2.h','build/native/x64/WebView2LoaderStatic.lib','LICENSE.txt','NOTICE.txt') {
    if (!(Test-Path -LiteralPath (Join-Path $target $item))) { throw "Missing WebView2 SDK file $item" }
}
Write-Output "Ready for qmake CONFIG+=airwave using WebView2 SDK $version."
