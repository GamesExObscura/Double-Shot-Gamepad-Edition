#requires -Version 7.2
$ErrorActionPreference='Stop';$root=$PSScriptRoot
[Diagnostics.Process]::GetCurrentProcess().PriorityClass='Idle'
if(!(Get-Command cl.exe -ErrorAction SilentlyContinue)){
 $vswhere="${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
 $vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
 $vars=& $env:ComSpec /d /s /c "`"$vs/VC/Auxiliary/Build/vcvars64.bat`" >nul && set"
 foreach($line in $vars){if($line -match '^([^=]+)=(.*)$'){[Environment]::SetEnvironmentVariable($Matches[1],$Matches[2])}}
}
$out="$root/build/accessory-tests";[void][IO.Directory]::CreateDirectory($out);Push-Location $out
try{
 foreach($test in @('raw-nfc-test','extended-firmware-test','accessory-parser-test','nfc-write-test','nfc-write-firmware-test','fit-meter-bridge-test')){
  & cl.exe /nologo /std:c++20 /EHsc /O2 /MT /W4 "/I$root/shared" "/I$root/app" "/I$root/firmware/src" "/I$root/protocol" "/I$root/tests/firmware-stubs" "$root/tests/$test.cpp" "/Fe:$test.exe" *> "$test-build.log"
  if($LASTEXITCODE){Get-Content "$test-build.log" -Tail 10;throw "$test compilation failed"}
  if($test -eq 'fit-meter-bridge-test'){& "./$test.exe" "$root/tests/FitMeter-wire-vectors.json" *> "$test.log"}else{& "./$test.exe" *> "$test.log"}
  if($LASTEXITCODE){Get-Content "$test.log" -Tail 8;throw "$test failed"}
  Get-Content "$test.log" -Tail 1
 }
}finally{Pop-Location}
Write-Output 'Protocol checks used simulated SDK/RF boundaries. No physical USB or tag was accessed.'
