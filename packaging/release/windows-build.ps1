# CaptionFX's tests or its setup program on a Windows machine with Visual Studio 2022 (a
# GitHub Actions runner, or any other): sets up the compiler's environment, Qt for MSVC and
# vcpkg where they aren't there yet, then builds.
#
#   powershell -ExecutionPolicy Bypass -File packaging\release\windows-build.ps1 tests
#   powershell -ExecutionPolicy Bypass -File packaging\release\windows-build.ps1 installer [-Out dist]
#
#   tests      a Release build with the unit tests (warnings as errors), then ctest
#   installer  the setup program and its .sha256 in -Out (packaging\windows\build-installer.ps1)
#
# Uses, when set: Qt6_DIR (else Qt $QtVersion is installed into -Tools with aqtinstall),
# VCPKG_ROOT (else vcpkg is cloned there and checked out at vcpkg.json's builtin-baseline),
# VCPKG_DEFAULT_BINARY_CACHE (vcpkg's built packages, ANGLE among them: keep it between runs). NSIS is installed with Chocolatey or winget for the setup program when
# makensis isn't there.
param(
  [Parameter(Mandatory = $true)][ValidateSet('tests', 'installer')][string]$Action,
  [string]$Out = 'dist',
  [string]$Tools = $(if ($env:RUNNER_TEMP) { $env:RUNNER_TEMP } else { "$env:USERPROFILE\.cache\captionfx-tools" }),
  [string]$QtVersion = '6.8.3'
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$source = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
function Step($m) { Write-Host "`n==> $m" }
function Run {
  # An array even for a single argument: splatting a lone string passes its characters.
  $exe = $args[0]
  $rest = @($args | Select-Object -Skip 1)
  & $exe @rest
  if ($LASTEXITCODE) { throw "$exe failed (exit code $LASTEXITCODE)" }
}
New-Item -ItemType Directory -Force $Tools | Out-Null

Step 'The compiler (Visual Studio 2022, x64)'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -version '[17.0,18.0)' -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'no Visual Studio 2022 with the C++ tools' }
Import-Module (Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
# The developer shell names Visual Studio's own vcpkg, which has no history to resolve
# vcpkg.json's builtin-baseline in: the one set before it, or a clone below.
$vcpkgBefore = $env:VCPKG_ROOT
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
$env:VCPKG_ROOT = $vcpkgBefore
Write-Host "$vs; $((Get-Command cl).Source)"

if (-not $env:Qt6_DIR) {
  $qt = Join-Path $Tools "Qt\$QtVersion\msvc2022_64"
  if (-not (Test-Path "$qt\lib\cmake\Qt6")) {
    Step "Qt $QtVersion for MSVC 2022 (aqtinstall)"
    Run python -m pip install --quiet --disable-pip-version-check 'aqtinstall==3.3.0'
    Run python -m aqt install-qt windows desktop $QtVersion win64_msvc2022_64 --outputdir (Join-Path $Tools 'Qt')
  }
  $env:Qt6_DIR = "$qt\lib\cmake\Qt6"
}
Write-Host "Qt6_DIR $env:Qt6_DIR"

if (-not $env:VCPKG_ROOT -or -not (Test-Path "$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake")) {
  $env:VCPKG_ROOT = Join-Path $Tools 'vcpkg'
  if (-not (Test-Path "$env:VCPKG_ROOT\.git")) {
    Step 'vcpkg'
    Run git clone --quiet https://github.com/microsoft/vcpkg $env:VCPKG_ROOT
  }
  # At vcpkg.json's builtin-baseline: the same vcpkg (its tool and scripts) as the ports it pins,
  # so the packages it builds keep their ABI hashes from run to run and its binary cache serves them.
  $baseline = (Get-Content (Join-Path $source 'vcpkg.json') -Raw | ConvertFrom-Json).'builtin-baseline'
  if ((git -C $env:VCPKG_ROOT rev-parse HEAD) -ne $baseline) {
    git -C $env:VCPKG_ROOT cat-file -e "$baseline^{commit}" 2>$null
    if ($LASTEXITCODE) { Run git -C $env:VCPKG_ROOT fetch --quiet origin }
    Run git -C $env:VCPKG_ROOT checkout --quiet --detach $baseline
    Remove-Item -Force -ErrorAction SilentlyContinue "$env:VCPKG_ROOT\vcpkg.exe"
  }
  if (-not (Test-Path "$env:VCPKG_ROOT\vcpkg.exe")) { Run "$env:VCPKG_ROOT\bootstrap-vcpkg.bat" -disableMetrics }
}
if ($env:VCPKG_DEFAULT_BINARY_CACHE) { New-Item -ItemType Directory -Force $env:VCPKG_DEFAULT_BINARY_CACHE | Out-Null }
Write-Host "VCPKG_ROOT $env:VCPKG_ROOT"

switch ($Action) {
  'tests' {
    $build = Join-Path $source 'build-tests'
    $qtPrefix = Split-Path (Split-Path (Split-Path $env:Qt6_DIR))
    Step 'Configuring (vcpkg builds GoogleTest and ANGLE the first time)'
    Run cmake -S $source -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release `
      "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows `
      "-DCMAKE_PREFIX_PATH=$qtPrefix" -DCAPTIONFX_BUILD_TESTING=ON -DCAPTIONFX_WARNINGS_AS_ERRORS=ON
    Step 'Building'
    Run cmake --build $build
    Step 'Testing'
    # Qt's DLLs for the test programs (the installed CaptionFX has them beside it).
    $env:PATH = "$qtPrefix\bin;$env:PATH"
    Run ctest --test-dir $build --output-on-failure
  }
  'installer' {
    if (-not (Get-Command makensis -ErrorAction SilentlyContinue) -and
        -not (Test-Path "${env:ProgramFiles(x86)}\NSIS\makensis.exe") -and -not (Test-Path "$env:ProgramFiles\NSIS\makensis.exe")) {
      if (Get-Command choco -ErrorAction SilentlyContinue) {
        Step 'NSIS (Chocolatey)'
        Run choco install nsis --yes --no-progress
      } elseif (Get-Command winget -ErrorAction SilentlyContinue) {
        Step 'NSIS (winget)'
        Run winget install --id NSIS.NSIS --exact --silent --accept-package-agreements --accept-source-agreements
      } else {
        throw 'NSIS is needed for the setup program, and there is no Chocolatey or winget to install it with'
      }
    }
    & (Join-Path $source 'packaging\windows\build-installer.ps1') -Out $Out -BuildDir (Join-Path $source 'build-installer')
    if ($LASTEXITCODE) { throw "build-installer.ps1 failed (exit code $LASTEXITCODE)" }
  }
}
exit 0
