<#
============================================================================
 tools/build.ps1  ·  AzurPromilia-VMD-Player 一键构建

 本仓库只有一个产物：apmmd.dll（载荷 DLL，不含任何注入器）。

 用法：
     powershell -ExecutionPolicy Bypass -File tools\build.ps1
     powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Config Release
     powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Config Release -Clean

 产物：build\<Config>\apmmd.dll，最后连同 assets\ 复制到 dist\
============================================================================
#>
param(
    [ValidateSet('Debug','Release')]
    [string]$Config = 'Release',

    [switch]$Clean
)

$ErrorActionPreference = 'Stop'

$root      = Split-Path -Parent $PSScriptRoot
$buildRoot = Join-Path $root 'build'
$dist      = Join-Path $root 'dist'

function Find-CMake {
    $c = Get-Command cmake.exe -ErrorAction SilentlyContinue
    if ($c) { return $c.Source }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vs) {
            $p = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
            if (Test-Path $p) { return $p }
        }
    }

    foreach ($p in @(
        'C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        'C:\Program Files\Microsoft Visual Studio\2022\Professional\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        'C:\Program Files\Microsoft Visual Studio\2022\Enterprise\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    )) { if (Test-Path $p) { return $p } }

    throw '找不到 cmake.exe（装 VS2022 的 C++ 工作负载，或把 cmake 加进 PATH）'
}

$cmake = Find-CMake
Write-Host "[*] cmake : $cmake"
Write-Host "[*] config: $Config"

if ($Clean -and (Test-Path $buildRoot)) {
    Write-Host "[*] clean $buildRoot"
    Remove-Item -Recurse -Force $buildRoot
}

& $cmake -S $root -B $buildRoot -G 'Visual Studio 17 2022' -A x64
if ($LASTEXITCODE -ne 0) { throw 'configure 失败' }

& $cmake --build $buildRoot --config $Config --parallel
if ($LASTEXITCODE -ne 0) { throw "build 失败: $Config" }

New-Item -ItemType Directory -Force -Path $dist | Out-Null

$dll = Join-Path $buildRoot "$Config\apmmd.dll"
if (-not (Test-Path $dll)) { throw "没找到产物: $dll" }
Copy-Item $dll (Join-Path $dist 'apmmd.dll') -Force
Write-Host "[+] dist\apmmd.dll"

$assetsSrc = Join-Path $root 'assets'
if (Test-Path $assetsSrc) {
    $assetsDst = Join-Path $dist 'assets'
    New-Item -ItemType Directory -Force -Path $assetsDst | Out-Null
    Copy-Item (Join-Path $assetsSrc '*') $assetsDst -Force
    Write-Host "[+] dist\assets  ($((Get-ChildItem $assetsDst -File).Count) files)"
}

Write-Host ''
Write-Host '=== dist ==='
Get-ChildItem $dist | Select-Object Length, Name | Format-Table -AutoSize
