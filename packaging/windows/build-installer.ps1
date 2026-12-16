# Builds CaptionFX's Windows setup program: dist\captionfx-<version>-windows-x64-setup.exe and
# its .sha256.
#
#   powershell -ExecutionPolicy Bypass -File packaging\windows\build-installer.ps1 [-Out dist] [-BuildDir build-installer]
#
# Needs, as for any Windows build (docs/building.md):
#   - a Visual Studio 2022 (Build Tools) developer prompt: cl on PATH;
#   - Qt 6 for MSVC 2022 64-bit: Qt6_DIR (<qt>\lib\cmake\Qt6) or CMAKE_PREFIX_PATH;
#   - vcpkg: VCPKG_ROOT (ANGLE, for the shader effects);
#   - NSIS 3: makensis on PATH, or NSIS installed in its default folder.
#
# Steps: a Release build, installed into a staging folder (the programs, Qt's and ANGLE's DLLs,
# Qt's plugins, the MSVC runtime, the effects), a check that the staged program starts, then
# makensis on captionfx.nsi.
param(
  [string]$Out = 'dist',
  [string]$BuildDir = 'build-installer'
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$here = Split-Path -Parent $PSCommandPath
$source = (Resolve-Path (Join-Path $here '..\..')).Path
function Step($m) { Write-Host "`n==> $m" }
function Fail($m) { Write-Host "error: $m" -ForegroundColor Red; exit 1 }
function Run {
  # An array even for a single argument: splatting a lone string passes its characters.
  $exe = $args[0]
  $rest = @($args | Select-Object -Skip 1)
  & $exe @rest
  if ($LASTEXITCODE) { Fail "$exe failed (exit code $LASTEXITCODE)" }
}

# ---- What it needs ------------------------------------------------------------------------------
$version = (Select-String -Path (Join-Path $source 'PROJECT.txt') -Pattern '^version\s+(\S+)').Matches[0].Groups[1].Value
if (-not $version) { Fail 'no version in PROJECT.txt' }
if (-not (Get-Command cl -ErrorAction SilentlyContinue)) {
  Fail 'cl is not on PATH: run this from an "x64 Native Tools Command Prompt for VS 2022"'
}
if (-not $env:VCPKG_ROOT -or -not (Test-Path "$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake")) {
  Fail 'VCPKG_ROOT does not name a vcpkg checkout: the setup program needs ANGLE for the shader effects'
}
$makensis = (Get-Command makensis -ErrorAction SilentlyContinue).Source
if (-not $makensis) {
  $makensis = @("${env:ProgramFiles(x86)}\NSIS\makensis.exe", "$env:ProgramFiles\NSIS\makensis.exe") |
    Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $makensis) { Fail 'makensis is not on PATH and NSIS is not in its default folder (https://nsis.sourceforge.io)' }

$build = if ([IO.Path]::IsPathRooted($BuildDir)) { $BuildDir } else { Join-Path $source $BuildDir }
$outDir = if ([IO.Path]::IsPathRooted($Out)) { $Out } else { Join-Path $source $Out }
$stage = Join-Path $build 'stage'
$name = "captionfx-$version-windows-x64-setup.exe"
Write-Host "CaptionFX $version -> $outDir\$name"

# ---- Build and stage ----------------------------------------------------------------------------
Step 'Configuring'
$cfg = @('-S', $source, '-B', $build, '-DCMAKE_BUILD_TYPE=Release', '-DCAPTIONFX_BUILD_TESTING=OFF',
         "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake", '-DVCPKG_TARGET_TRIPLET=x64-windows')
if (Get-Command ninja -ErrorAction SilentlyContinue) { $cfg += @('-G', 'Ninja') }
if ($env:Qt6_DIR) { $cfg += "-DQt6_DIR=$($env:Qt6_DIR -replace '\\', '/')" }
Run cmake @cfg

Step 'Building'
Run cmake --build $build --config Release

Step 'Staging'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
Run cmake --install $build --config Release --prefix $stage
Copy-Item (Join-Path $source 'LICENSE') (Join-Path $stage 'LICENSE.txt')
Copy-Item (Join-Path $source 'resources\windows\captionfx.ico') $stage
$exe = Join-Path $stage 'bin\captionfx.exe'
foreach ($f in 'bin\captionfx.exe', 'bin\Qt6Core.dll', 'bin\Qt6Widgets.dll', 'bin\libEGL.dll', 'bin\libGLESv2.dll',
               'plugins\platforms\qwindows.dll', 'share\captionfx\effects') {
  if (-not (Test-Path (Join-Path $stage $f))) { Fail "the staged install has no $f" }
}
# captionfx.nsi removes exactly these on an upgrade and an uninstall.
$expected = 'bin', 'plugins', 'share', 'LICENSE.txt', 'captionfx.ico'
$extra = Get-ChildItem $stage | Where-Object { $_.Name -notin $expected } | ForEach-Object Name
if ($extra) { Fail "the staged install has $($extra -join ', ') at its top, which captionfx.nsi doesn't remove: add it there and here" }
# The staged program loads every DLL it links against.
$v = & $exe --version 2>&1 | Out-String
if ($LASTEXITCODE -or $v -notmatch [regex]::Escape($version)) { Fail "the staged captionfx.exe did not start: $v" }
Write-Host $v.Trim()

# ---- The setup program --------------------------------------------------------------------------
Step 'Building the setup program'
New-Item -ItemType Directory -Force $outDir | Out-Null
$setup = Join-Path $outDir $name
Run $makensis /V2 "/DVERSION=$version" "/DSTAGE=$stage" "/DOUT=$setup" (Join-Path $here 'captionfx.nsi')
$hash = (Get-FileHash -Algorithm SHA256 $setup).Hash.ToLower()
Set-Content -NoNewline -Encoding ascii -Path "$setup.sha256" -Value "$hash  $name`n"
Write-Host "`n$setup"
Write-Host "sha256 $hash"
exit 0
