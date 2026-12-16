# Install CaptionFX on Windows for the current user: downloads the latest release's setup
# program, checks it against its published SHA-256, and runs it silently. Running it again
# upgrades. Nothing here needs an administrator.
#
#   irm https://raw.githubusercontent.com/wheresjames/captionfx/master/scripts/install.ps1 | iex
#
# `irm | iex` takes no arguments, so the options are environment variables, set first
# ($env:CAPTIONFX_VERSION = "3.0.0"):
#   CAPTIONFX_VERSION    a release's version instead of the latest
#   CAPTIONFX_SETUP      a setup program's path or URL instead of the release's (not checked
#                        against a hash)
#   CAPTIONFX_AUTOSTART  1 or 0: start CaptionFX at login. Default: as set before; on a first
#                        install, yes
#   CAPTIONFX_NO_START   1: don't start CaptionFX when done
#
# Uninstall: Settings > Apps > CaptionFX, or %LOCALAPPDATA%\Programs\CaptionFX\uninstall.exe.

& {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'     # Invoke-WebRequest's progress bar is slow
    $Repo = if ($env:CAPTIONFX_REPO) { $env:CAPTIONFX_REPO } else { 'wheresjames/captionfx' }

    function Step($m) { Write-Host "`n==> $m" -ForegroundColor White }
    function Say($m) { Write-Host $m }
    function Fail($m) { throw [System.InvalidOperationException]::new($m) }

    try {
        # ---- The system -----------------------------------------------------------------------
        Step 'Checking this computer'
        if ($PSVersionTable.PSEdition -eq 'Core' -and -not $IsWindows) {
            Fail 'this script is for Windows; on Linux and macOS use scripts/install.sh'
        }
        $build = [Environment]::OSVersion.Version.Build
        if ($build -lt 17763) { Fail "CaptionFX needs Windows 10 (1809) or newer; this is build $build" }
        $arch = if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE }
        if ($arch -notin 'AMD64', 'ARM64') { Fail "CaptionFX needs 64-bit Windows; this is $arch" }
        Say "$(if ($build -ge 22000) { 'Windows 11' } else { 'Windows 10' }) (build $build), $arch"
        if ($arch -eq 'ARM64') { Say 'Windows on ARM runs the x64 build through emulation' }
        # Windows PowerShell 5.1 may still default to TLS 1.0, which GitHub refuses.
        [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

        $dir = Join-Path $env:TEMP 'captionfx-install'
        New-Item -ItemType Directory -Force $dir | Out-Null

        # ---- The setup program ----------------------------------------------------------------
        if ($env:CAPTIONFX_SETUP) {
            $setup = $env:CAPTIONFX_SETUP
            if ($setup -match '^https?://') {
                Step "Downloading $setup"
                $file = Join-Path $dir ([IO.Path]::GetFileName(([Uri]$setup).AbsolutePath))
                Invoke-WebRequest -UseBasicParsing -Uri $setup -OutFile $file
                $setup = $file
            } elseif (-not (Test-Path $setup)) {
                Fail "CAPTIONFX_SETUP: no such file: $setup"
            }
            Say 'not checked against a published hash (CAPTIONFX_SETUP)'
        } else {
            Step 'Finding the release'
            $api = if ($env:CAPTIONFX_VERSION) {
                "https://api.github.com/repos/$Repo/releases/tags/v$($env:CAPTIONFX_VERSION.TrimStart('v'))"
            } else { "https://api.github.com/repos/$Repo/releases/latest" }
            try { $release = Invoke-RestMethod -UseBasicParsing -Uri $api -Headers @{ 'User-Agent' = 'captionfx-install' } }
            catch { Fail "no such release ($api): $($_.Exception.Message)" }
            $asset = $release.assets | Where-Object { $_.name -like '*-windows-x64-setup.exe' } | Select-Object -First 1
            $sum = $release.assets | Where-Object { $_.name -eq "$($asset.name).sha256" } | Select-Object -First 1
            if (-not $asset) { Fail "release $($release.tag_name) has no Windows setup program" }
            if (-not $sum) { Fail "release $($release.tag_name) has no $($asset.name).sha256 to check the download against" }
            Say "$($release.tag_name): $($asset.name)"

            Step 'Downloading'
            $setup = Join-Path $dir $asset.name
            Invoke-WebRequest -UseBasicParsing -Uri $asset.browser_download_url -OutFile $setup
            # "<hash>  <name>"; served as a download, so possibly as bytes.
            $text = (Invoke-WebRequest -UseBasicParsing -Uri $sum.browser_download_url).Content
            if ($text -is [byte[]]) { $text = [Text.Encoding]::ASCII.GetString($text) }
            $want = "$text".Trim().Split(' ')[0].ToLower()
            $got = (Get-FileHash -Algorithm SHA256 $setup).Hash.ToLower()
            if ($got -ne $want) {
                Remove-Item $setup -Force
                Fail "the download's SHA-256 ($got) is not the published one ($want): not installed"
            }
            Say "SHA-256 checked: $got"
        }

        # ---- Installing -----------------------------------------------------------------------
        Step 'Installing'
        $setupArgs = @('/S')
        if ($env:CAPTIONFX_AUTOSTART -in '0', '1') { $setupArgs += "/AUTOSTART=$($env:CAPTIONFX_AUTOSTART)" }
        $setupArgs += if ($env:CAPTIONFX_NO_START -eq '1') { '/START=0' } else { '/START=1' }
        # Not Start-Process -Wait: that also waits for what setup starts (CaptionFX itself).
        $p = Start-Process -FilePath $setup -ArgumentList $setupArgs -PassThru
        $null = $p.Handle     # read now, or ExitCode stays empty after the exit
        $p.WaitForExit()
        switch ($p.ExitCode) {
            0 { }
            3 { Fail 'CaptionFX is running in a way setup could not stop (another copy, or another user''s): quit it from its tray menu, then run this again' }
            default { Fail "setup failed (exit code $($p.ExitCode))" }
        }
        $location = (Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\CaptionFX' -ErrorAction SilentlyContinue).InstallLocation
        if (-not $location) { $location = Join-Path $env:LOCALAPPDATA 'Programs\CaptionFX' }
        $exe = Join-Path $location 'bin\captionfx.exe'
        $version = (& $exe --version 2>$null | Out-String).Trim()

        Write-Host ''
        Write-Host "$([char]0x2713) $(if ($version) { $version } else { 'CaptionFX' }) is installed" -ForegroundColor Green -NoNewline
        Write-Host " ($exe)"
        Write-Host "`nGood to know" -ForegroundColor White
        Say '- CaptionFX runs in the taskbar corner (^ shows the hidden icons); its menu switches effects'
        Say '  and opens the settings. The Start menu has it too.'
        Say '- Play some music to see it in the title bar of the active window.'
        Say '- Uninstall: Settings > Apps > CaptionFX.'
    } catch [System.InvalidOperationException] {
        Write-Host "error: $($_.Exception.Message)" -ForegroundColor Red
    }
}
