#requires -Version 7.2
param([string]$Runtime="$PSScriptRoot/build/Windows-x64")
$ErrorActionPreference='Stop';$root=$PSScriptRoot
$audit="$root/build/test-results";[void][IO.Directory]::CreateDirectory($audit)
& "$Runtime/c5-recovery-test.exe"
if($LASTEXITCODE){throw 'C5 recovery policy/reset sequence test failed'}
foreach($test in @('country','accessory','native-accessory','physical-write')){
 & "$Runtime/GamePadBridge.exe" "--$test-self-test" "$Runtime/encoder.exe"
 if($LASTEXITCODE){throw "$test worker test failed"}
}
foreach($test in @('self-test','ui-test','gamepad-pair-ui-test','blue-menu-test','gamepad-ui-test')){
 $info=[Diagnostics.ProcessStartInfo]::new("$Runtime/Double Shot.exe")
 $info.UseShellExecute=$false;$info.CreateNoWindow=$true;$info.WindowStyle='Hidden';$info.WorkingDirectory=$Runtime
 $info.RedirectStandardOutput=$true;$info.RedirectStandardError=$true;$info.ArgumentList.Add("--$test")
 if($test -in @('gamepad-pair-ui-test','blue-menu-test')){$info.ArgumentList.Add("$audit/$test")}
 $p=[Diagnostics.Process]::Start($info);$stdout=$p.StandardOutput.ReadToEndAsync();$stderr=$p.StandardError.ReadToEndAsync()
 if(!$p.WaitForExit(55000)){$p.Kill();throw "$test timed out"}
 [IO.File]::WriteAllText("$audit/$test.txt",$stdout.Result+$stderr.Result)
 if($p.ExitCode){throw "$test failed: $($stderr.Result)"}
 Write-Output "PASS $test"
}
Write-Output 'Offline checks complete. No physical pairing or firmware operation was requested.'
