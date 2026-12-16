# Builds and installs CaptionFX in the Windows guest (the checks' C8, and `wjtest task tests`):
# sets up the compiler with wjtest's vsdev, and runs the project's own install script on the
# source tree wjtest deploy copied over.
#
#   wjtest-build.ps1 [install|build|tests|installer] [source dir]
#
#   install    cmake -P scripts/captionfx.cmake install (restarts a running CaptionFX)
#   build      the same build without installing
#   tests      a separate test build: unit tests and the offline renderer, then ctest
#   installer  the setup program, in <source>\dist (packaging/windows/build-installer.ps1)
param([string]$Action = 'install', [string]$Source = "$env:USERPROFILE\captionfx-src")
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$cache = "$env:USERPROFILE\.cache\wjtest"

# The developer environment (cl, link, the Windows SDK, CC and CXX): wjtest's `vsdev` (the
# msvc2022 tool) sets it up; Qt6_DIR and VCPKG_ROOT come with the qt6 and vcpkg tools.
if (-not (Get-Command vsdev -ErrorAction SilentlyContinue)) {
  throw 'vsdev is not there: run on the cfx-windows environment (wjtest.toml)'
}
vsdev set | ForEach-Object {
  if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
}
if ($LASTEXITCODE) { throw 'setting up the compiler (vsdev) failed' }
# wjtest's, from the machine: not the Build Tools' own vcpkg, which the compiler's setup may name.
foreach ($v in 'VCPKG_ROOT', 'Qt6_DIR', 'VCPKG_DEFAULT_BINARY_CACHE') {
  $m = [Environment]::GetEnvironmentVariable($v, 'Machine')
  if ($m) { [Environment]::SetEnvironmentVariable($v, $m, 'Process') }
}

$Source = (Resolve-Path $Source).Path
switch ($Action) {
  'installer' {
    & "$Source\packaging\windows\build-installer.ps1" -Out "$Source\dist" -BuildDir "$cache\build-installer"
    exit $LASTEXITCODE
  }
  'tests' {
    $build = "$cache\build-tests"
    $qt = Split-Path (Split-Path (Split-Path $env:Qt6_DIR))
    cmake -S $Source -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release `
      "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows `
      "-DCMAKE_PREFIX_PATH=$qt" -DCAPTIONFX_BUILD_TESTING=ON -DCAPTIONFX_WARNINGS_AS_ERRORS=ON
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    cmake --build $build
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    ctest --test-dir $build --output-on-failure
    exit $LASTEXITCODE
  }
  default {
    cmake "-DBUILD_DIR=$cache\build" -P "$Source\scripts\captionfx.cmake" $Action
    exit $LASTEXITCODE
  }
}
