# The Windows setup program on a fresh Windows machine (a GitHub Actions runner, or a VM): its
# .sha256, a silent install, the installed program, a silent uninstall, then install.ps1 with
# this setup program, and uninstalling again.
#
#   powershell -ExecutionPolicy Bypass -File packaging\release\check-windows.ps1 [-Dist dist]
param([string]$Dist = 'dist')
$ErrorActionPreference = 'Stop'
$source = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if (-not [IO.Path]::IsPathRooted($Dist)) { $Dist = Join-Path $source $Dist }
function Ok($m) { Write-Host "  + $m" }
function Step($m) { Write-Host "`n== $m" }
function Fail($m) { Write-Host "check-windows: $m" -ForegroundColor Red; exit 1 }
# Runs a program and waits for it alone: Start-Process -Wait would also wait for what it
# starts (setup starts CaptionFX).
function RunWait($exe, $arguments, $minutes) {
  $p = [Diagnostics.Process]::Start($exe, $arguments)
  if (-not $p.WaitForExit($minutes * 60000)) { Fail "$exe $arguments didn't finish in $minutes minutes" }
  return $p.ExitCode
}

$version = (Select-String -Path (Join-Path $source 'PROJECT.txt') -Pattern '^version\s+(\S+)').Matches[0].Groups[1].Value
$setup = Get-ChildItem $Dist -Filter "captionfx-$version-windows-x64-setup.exe" | Select-Object -First 1
if (-not $setup) { Fail "no captionfx-$version-windows-x64-setup.exe in $Dist" }
$dir = Join-Path $env:LOCALAPPDATA 'Programs\CaptionFX'
$exe = Join-Path $dir 'bin\captionfx.exe'
$uninstKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\CaptionFX'

Step "its SHA-256 ($($setup.Name).sha256)"
$want = ((Get-Content "$($setup.FullName).sha256" -Raw).Trim() -split '\s+')[0].ToLower()
$got = (Get-FileHash $setup.FullName -Algorithm SHA256).Hash.ToLower()
if ($got -ne $want) { Fail "the setup program's SHA-256 is $got, its .sha256 says $want" }
Ok $got

Step "setup, silently ($($setup.Name) /S /START=0 /AUTOSTART=1)"
$rc = RunWait $setup.FullName '/S /START=0 /AUTOSTART=1' 10
if ($rc -ne 0) { Fail "setup exited $rc" }
if (-not (Test-Path $exe)) { Fail "no $exe after setup" }
$v = (& $exe --version | Out-String).Trim()
if ($v -ne "captionfx $version") { Fail "the installed captionfx says '$v', not 'captionfx $version'" }
Ok $v
if ((& $exe --help | Out-String) -notmatch '--status') { Fail 'captionfx --help lists no --status' }
Ok 'captionfx --help'
foreach ($f in 'bin\libEGL.dll', 'bin\libGLESv2.dll', 'plugins\platforms\qwindows.dll', 'share\captionfx\effects', 'uninstall.exe') {
  if (-not (Test-Path (Join-Path $dir $f))) { Fail "no $f in $dir" }
}
Ok 'ANGLE, the Qt plugins, the effects and the uninstaller are there'
$entry = Get-ItemProperty $uninstKey -ErrorAction SilentlyContinue
if (-not $entry -or $entry.DisplayVersion -ne $version) { Fail "Settings > Apps has no CaptionFX $version" }
Ok "Settings > Apps: $($entry.DisplayName) $($entry.DisplayVersion)"
$run = (Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -ErrorAction SilentlyContinue).CaptionFX
if ($run -ne "`"$exe`"") { Fail "the login entry is '$run', not `"$exe`"" }
Ok 'started at login (/AUTOSTART=1)'
if (-not (Test-Path (Join-Path ([Environment]::GetFolderPath('Programs')) 'CaptionFX.lnk'))) { Fail 'no Start menu entry' }
Ok 'the Start menu entry'

Step 'uninstalling, silently (uninstall.exe /S)'
$rc = RunWait (Join-Path $dir 'uninstall.exe') '/S' 10
if ($rc -ne 0) { Fail "uninstall exited $rc" }
# The uninstaller copies itself to %TEMP% and runs from there: wait for the files to go.
for ($i = 0; $i -lt 60 -and (Test-Path $exe); $i++) { Start-Sleep -Milliseconds 500 }
if (Test-Path $exe) { Fail "$exe is still there" }
if (Get-ItemProperty $uninstKey -ErrorAction SilentlyContinue) { Fail 'Settings > Apps still lists CaptionFX' }
if ((Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -ErrorAction SilentlyContinue).CaptionFX) {
  Fail 'the login entry is still there'
}
Ok 'the program, its Settings > Apps entry and its login entry are gone'

Step 'install.ps1 with this setup program (CAPTIONFX_SETUP)'
$env:CAPTIONFX_SETUP = $setup.FullName
$env:CAPTIONFX_NO_START = '1'
$env:CAPTIONFX_AUTOSTART = '0'
$out = & powershell -NoProfile -ExecutionPolicy Bypass -Command "Get-Content -Raw '$source\scripts\install.ps1' | Invoke-Expression" 2>&1 | Out-String
Write-Host $out
if ($out -match 'error:') { Fail 'install.ps1 reported an error' }
$v = (& $exe --version | Out-String).Trim()
if ($v -ne "captionfx $version") { Fail "after install.ps1 captionfx says '$v'" }
Ok "$v (install.ps1)"
$uninstall = (Get-ItemProperty $uninstKey).QuietUninstallString
$rc = RunWait (Join-Path $dir 'uninstall.exe') '/S' 10
if ($rc -ne 0) { Fail "uninstall ($uninstall) exited $rc" }
for ($i = 0; $i -lt 60 -and (Test-Path $exe); $i++) { Start-Sleep -Milliseconds 500 }
if (Test-Path $exe) { Fail "$exe is still there after uninstalling" }
Ok 'uninstalled again'
Write-Host "`ncheck-windows: the setup program installs, runs and uninstalls"
exit 0
