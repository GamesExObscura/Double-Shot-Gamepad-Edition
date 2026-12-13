#requires -Version 7.2
param([string]$MinGWBin='', [string]$Nasm='', [switch]$SkipEncoder, [switch]$ReceiverOnly)
$ErrorActionPreference='Stop';$root=$PSScriptRoot
[Diagnostics.Process]::GetCurrentProcess().PriorityClass='Idle'
function Check([string]$message){if($LASTEXITCODE){throw $message}}
if(!(Get-Command cl.exe -ErrorAction SilentlyContinue)){
 $vswhere="${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
 if(!(Test-Path $vswhere)){throw 'Install Visual Studio 2022 C++ desktop build tools.'}
 $vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
 $vars=& $env:ComSpec /d /s /c "`"$vs/VC/Auxiliary/Build/vcvars64.bat`" >nul && set"
 foreach($line in $vars){if($line -match '^([^=]+)=(.*)$'){[Environment]::SetEnvironmentVariable($Matches[1],$Matches[2])}}
}
$out="$root/build/Windows-x64";[void][IO.Directory]::CreateDirectory($out)
Push-Location $out
try{
 if(!$ReceiverOnly){
  & cl.exe /nologo /std:c++20 /EHsc /O2 /MT /W4 "/I$root/shared" "$root/tests/c5-recovery-test.cpp" /Fe:c5-recovery-test.exe;Check 'C5 recovery test compilation failed'
  & ./c5-recovery-test.exe;Check 'C5 recovery test failed'
  & cl.exe /nologo /TC /std:c11 /O2 /MT "/I$root/protocol" /c "$root/tests/firmware-recovery-policy.c" /Fo:firmware-recovery-policy.obj;Check 'Firmware recovery policy compilation failed'
  & cl.exe /nologo /std:c++20 /EHsc /O2 /MT /W4 /DUNICODE /D_UNICODE "/I$root/shared" "/I$root/protocol" "/I$root/firmware/src/transport" "$root/backend/GamePadBridge.cpp" firmware-recovery-policy.obj /Fe:GamePadBridge.exe winmm.lib;Check 'GamePadBridge compilation failed'
 }
 $src="$root/app"
 & lib.exe /nologo "/def:$src/SDL2.def" /machine:x64 /out:SDL2.lib;Check 'SDL2 import library failed'
 Copy-Item -LiteralPath "$src/DoubleShot.ico" -Destination DoubleShot.ico -Force
 Copy-Item -LiteralPath "$src/DoubleShot.rc" -Destination DoubleShot.rc -Force
 & rc.exe /nologo /dDOUBLE_SHOT_GAMEPAD_C5 /foDoubleShot.res DoubleShot.rc;Check 'Resource compilation failed'
 $features=@('/DCEMUX_ALLY_CLEAN_MIC','/DCEMUX_ALLY_AMIIBO','/DCEMUX_ALLY_SDL2','/DCEMUX_ALLY_DS4','/DCEMUX_ALLY_HOST_PROFILE','/DCEMUX_ALLY_OVERLAY','/DCEMUX_ALLY_DOUBLE_SHOT','/DCEMUX_ALLY_DOUBLE_SHOT_TUNED','/DCEMUX_ALLY_CAMERA','/DDOUBLE_SHOT_AZAHAR','/DDOUBLE_SHOT_GAMEPAD_C5')
 & cl.exe /nologo /O2 /MT /EHsc /std:c++20 /W4 /DUNICODE /D_UNICODE "/I$src" "/I$root/shared" "/I$root/sdl2/include" @features "$src/AllyReceiver.cpp" "$src/AllyLan.cpp" DoubleShot.res '/Fe:Double Shot.exe' user32.lib gdi32.lib msimg32.lib comctl32.lib shell32.lib ole32.lib uuid.lib ws2_32.lib bcrypt.lib crypt32.lib winmm.lib xinput.lib mfplat.lib mf.lib mfuuid.lib wmcodecdspuuid.lib windowsapp.lib hid.lib setupapi.lib cabinet.lib SDL2.lib /link /SUBSYSTEM:WINDOWS /ENTRY:wmainCRTStartup;Check 'GamePad Edition app compilation failed'
 Copy-Item -LiteralPath "$root/sdl2/SDL2.dll" -Destination SDL2.dll -Force
}finally{Pop-Location}
if(!$SkipEncoder -and !$ReceiverOnly){
 if($MinGWBin){$env:PATH="$MinGWBin;$env:PATH"}
 if(!(Get-Command g++.exe -ErrorAction SilentlyContinue)){throw 'Install 64-bit MinGW GCC 13+ and pass -MinGWBin.'}
 if(!$Nasm){$Nasm=(Get-Command nasm.exe -ErrorAction Stop).Source}
 & cmake.exe -S "$root/encoder" -B "$root/build/encoder" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DTOFFEE_NASM=$Nasm" -DCMAKE_C_COMPILER=gcc.exe -DCMAKE_CXX_COMPILER=g++.exe;Check 'Encoder configuration failed'
 & cmake.exe --build "$root/build/encoder" --parallel 1;Check 'Encoder compilation failed'
 Copy-Item -LiteralPath "$root/build/encoder/encoder.exe" -Destination "$out/encoder.exe" -Force
}
Write-Output "Built GamePad Edition in $out. No firmware was flashed."
