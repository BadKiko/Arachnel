# Isolated configuration tests. The stub target intentionally fails before packaging or launch.
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$kit = $env:CMAKE_PREFIX_PATH
if (-not $kit) { throw 'Set CMAKE_PREFIX_PATH to an existing Qt MinGW kit.' }
$root = Join-Path ([IO.Path]::GetTempPath()) ('arachnel-remux-args-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $root, (Join-Path $root 'cmake') | Out-Null
Copy-Item -LiteralPath (Join-Path $repo 'run.ps1') -Destination (Join-Path $root 'run.ps1')
@'
cmake_minimum_required(VERSION 3.20)
project(remux_option_test LANGUAGES NONE)
option(ARACHNEL_ENABLE_TRAILER_REMUX "" OFF)
if(DEFINED ENV{TEST_FORCE_OFF} AND "$ENV{TEST_FORCE_OFF}" STREQUAL "1")
  set(ARACHNEL_ENABLE_TRAILER_REMUX OFF CACHE BOOL "" FORCE)
endif()
add_custom_target(arachnel_app COMMAND "${CMAKE_COMMAND}" -E false)
'@ | Set-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Encoding UTF8
$sdk = Join-Path $root 'ffmpeg sdk'
$include = Join-Path $sdk 'include'
$config = Join-Path $sdk 'config'
foreach ($dir in @('libavformat', 'libavcodec', 'libavutil')) {
    New-Item -ItemType Directory -Force (Join-Path $include $dir) | Out-Null
}
New-Item -ItemType Directory -Force (Join-Path $config 'libavutil'), (Join-Path $sdk 'lib') | Out-Null
foreach ($f in @('libavformat/avformat.h', 'libavcodec/avcodec.h', 'libavutil/avutil.h')) {
    Set-Content -LiteralPath (Join-Path $include $f) -Value 'test' -Encoding ASCII
}
Set-Content -LiteralPath (Join-Path $config 'libavutil/avconfig.h') -Value 'test' -Encoding ASCII
foreach ($f in @('format.a', 'codec.a', 'util.a', 'format2.a')) {
    Set-Content -LiteralPath (Join-Path $sdk "lib/$f") -Value 'test' -Encoding ASCII
}
$names = @('ARACHNEL_FFMPEG_INCLUDE_DIR', 'ARACHNEL_FFMPEG_CONFIG_INCLUDE_DIR',
           'ARACHNEL_AVFORMAT_LIBRARY', 'ARACHNEL_AVCODEC_LIBRARY', 'ARACHNEL_AVUTIL_LIBRARY')
function Set-TestSdk {
    $env:ARACHNEL_FFMPEG_INCLUDE_DIR = $include
    $env:ARACHNEL_FFMPEG_CONFIG_INCLUDE_DIR = $config
    $env:ARACHNEL_AVFORMAT_LIBRARY = Join-Path $sdk 'lib/format.a'
    $env:ARACHNEL_AVCODEC_LIBRARY = Join-Path $sdk 'lib/codec.a'
    $env:ARACHNEL_AVUTIL_LIBRARY = Join-Path $sdk 'lib/util.a'
}
function Run-Case([string]$Name, [string[]]$Arguments = @()) {
    $log = Join-Path $root "$Name.log"
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'run.ps1') @Arguments *> $log
    $code = $LASTEXITCODE
    $ErrorActionPreference = $previous
    if ($code -eq 0) { throw "$Name unexpectedly succeeded; see $log" }
    return (Get-Content -LiteralPath $log -Raw)
}
function Require([bool]$Condition, [string]$Message) { if (-not $Condition) { throw $Message } }
function Cache-Text { Get-Content -LiteralPath (Join-Path $root 'build-win/CMakeCache.txt') -Raw }

Write-Host "scratch=$root"
$env:CMAKE_PREFIX_PATH = $kit
$env:FETCHCONTENT_BASE_DIR = Join-Path $root 'fetch'
$env:ARACHNEL_VERSION = '0.2.1-test'
[Environment]::SetEnvironmentVariable('TEST_FORCE_OFF', $null, 'Process')
$env:ARACHNEL_ENABLE_TRAILER_REMUX = 'invalid'
$log = Run-Case 'invalid'
Require ($log -match 'must be ON or OFF') 'invalid mode was not rejected'
$env:ARACHNEL_ENABLE_TRAILER_REMUX = 'ON'
foreach ($name in $names) { [Environment]::SetEnvironmentVariable($name, $null, 'Process') }
$log = Run-Case 'missing-sdk'
Require ($log -match 'is required when remux is ON') 'missing SDK was not rejected'
Set-TestSdk
$env:ARACHNEL_AVFORMAT_LIBRARY = Join-Path $sdk 'lib/missing.a'
$log = Run-Case 'missing-library'
Require ($log -match 'ARACHNEL_AVFORMAT_LIBRARY does not exist') 'missing import library was not rejected'
Set-TestSdk
$log = Run-Case 'on'
Require ($log -match 'Build \.\.\.' -and (Cache-Text) -match '(?m)^ARACHNEL_ENABLE_TRAILER_REMUX:BOOL=ON\r?$') 'ON did not reach CMake'
Remove-Item -LiteralPath (Join-Path $include 'libavcodec/avcodec.h')
$log = Run-Case 'missing-public-header'
Require ($log -match 'FFmpeg public header is missing') 'missing public header was not rejected'
Set-Content -LiteralPath (Join-Path $include 'libavcodec/avcodec.h') -Value 'test' -Encoding ASCII
Remove-Item -LiteralPath (Join-Path $config 'libavutil/avconfig.h')
$log = Run-Case 'missing-header'
Require ($log -match 'generated header is missing') 'missing generated header was not rejected'
Set-Content -LiteralPath (Join-Path $config 'libavutil/avconfig.h') -Value 'test' -Encoding ASCII
$env:ARACHNEL_AVFORMAT_LIBRARY = Join-Path $sdk 'lib/format2.a'
$log = Run-Case 'changed-sdk'
Require ((Cache-Text) -match 'format2\.a') 'changed SDK was not reconfigured'
[Environment]::SetEnvironmentVariable('ARACHNEL_ENABLE_TRAILER_REMUX', $null, 'Process')
foreach ($name in $names) { [Environment]::SetEnvironmentVariable($name, $null, 'Process') }
$log = Run-Case 'off-after-on'
Require ($log -match 'Build \.\.\.' -and (Cache-Text) -match '(?m)^ARACHNEL_ENABLE_TRAILER_REMUX:BOOL=OFF\r?$') 'default OFF did not replace ON'
Require ((Cache-Text) -notmatch '(?m)^ARACHNEL_FFMPEG_INCLUDE_DIR:') 'stale SDK remained in cache'
Set-TestSdk
$env:ARACHNEL_ENABLE_TRAILER_REMUX = 'ON'
$env:TEST_FORCE_OFF = '1'
$log = Run-Case 'forced-off'
Require ($log -match 'CMake did not configure' -and $log -notmatch 'Build \.\.\.') 'wrong CMake result was not rejected'
[Environment]::SetEnvironmentVariable('TEST_FORCE_OFF', $null, 'Process')
New-Item -ItemType Directory -Force (Join-Path $root 'dist-win') | Out-Null
Set-Content -LiteralPath (Join-Path $root 'dist-win/arachnel_app.exe') -Value 'stale' -Encoding ASCII
$log = Run-Case 'installer-stale' @('--installer')
Require ($log -match 'Build \.\.\.' -and -not (Test-Path -LiteralPath (Join-Path $root 'Arachnel-Setup.exe'))) 'installer used stale staging'
Write-Host 'PASS: default OFF, ON, ON-to-OFF, SDK changes, missing input, cache guard and installer staging'
