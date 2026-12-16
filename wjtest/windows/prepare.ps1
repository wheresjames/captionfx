# CaptionFX's layer on a Windows machine (wjtest.toml [prepare.windows]), on its cfx-windows
# environment (wjtest's MSVC, CMake, Ninja, Git, Python, Qt and vcpkg): the test music, which
# the session hook (session.ps1, installed by wjtest) plays at every login. Run elevated, once,
# in a copy of the files [prepare.windows] names.
$ErrorActionPreference = 'Stop'
$dir = 'C:\wjtest\captionfx-session'

# Python makes the music (no sox on Windows): the environment's.
$python = 'C:\tools\python\python.exe'
if (-not (Test-Path $python)) { throw "no Python at ${python}: the cfx-windows environment (wjtest.toml) has it" }

New-Item -ItemType Directory -Force "$dir\media" | Out-Null
Write-Host '==> the test music'
& $python 'wjtest\session\make_tracks.py' "$dir\media"
if ($LASTEXITCODE) { throw 'making the test music failed' }
Write-Host "==> CaptionFX's layer is ready"
