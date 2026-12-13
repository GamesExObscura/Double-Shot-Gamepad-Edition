#requires -Version 7.2
param([string]$IdfPath="$PSScriptRoot/third_party/esp-idf")
$ErrorActionPreference='Stop';$root=$PSScriptRoot
[Diagnostics.Process]::GetCurrentProcess().PriorityClass='Idle'
$env:IDF_PATH=[IO.Path]::GetFullPath($IdfPath)
if(!(Test-Path "$env:IDF_PATH/export.ps1")){throw 'See BUILD.md: install the pinned ESP-IDF in third_party/esp-idf first.'}
. "$env:IDF_PATH/export.ps1"
$env:IDF_TOOLCHAIN='clang'
& python "$env:IDF_PATH/tools/idf.py" -C "$root/firmware" -B "$root/build/firmware" -DIDF_TARGET=esp32c5 "-DDOUBLESHOT_IDF_PATH=$env:IDF_PATH" "-DSDKCONFIG_DEFAULTS=$root/firmware/sdkconfig.accepted" reconfigure
if($LASTEXITCODE){throw 'Firmware configuration failed'}
& cmake --build "$root/build/firmware" --parallel 1
if($LASTEXITCODE){throw 'Firmware build failed'}
Write-Output 'Firmware built; not flashed. Use the release firmware installer to upload it.'
