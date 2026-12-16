# CaptionFX's test music on Windows: a wjtest session hook ([prepare.windows] session_hooks,
# installed as C:\wjtest\session.d\captionfx-session.ps1 and run hidden at every login). Plays
# the test tracks, publishing each song to the System Media Transport Controls; the checks
# control it through 127.0.0.1:47811. (The test windows are the checks' own: wjtest's
# testwindows.)
#
#   captionfx-session.ps1          the player (it stays running)
#   captionfx-session.ps1 -Ensure  restart the session's hooks (wjtest-desktop.ps1 session)
#                                  unless the player answers: deploy, before the checks
param([switch]$Ensure, [int]$ControlPort = 47811)

if ($Ensure) {
  $c = New-Object Net.Sockets.TcpClient
  try { $c.Connect('127.0.0.1', $ControlPort); exit 0 } catch { } finally { $c.Close() }
  & powershell -NoProfile -ExecutionPolicy Bypass -File 'C:\wjtest\wjtest-desktop.ps1' session
  exit $LASTEXITCODE
}

$ErrorActionPreference = 'Stop'
$media = 'C:\wjtest\captionfx-session\media'
$log = "$env:LOCALAPPDATA\tb"
New-Item -ItemType Directory -Force $log | Out-Null

Start-Transcript -Path "$log\captionfx-session.log" | Out-Null
Start-Sleep 3   # let the desktop settle

# A restart (wjtest-desktop.ps1 session): the player before goes first.
Get-Process wmplayer -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue

# ---- music --------------------------------------------------------------------------------
$tracks = Get-ChildItem "$media\track*.wav" | Sort-Object Name
$dash = [char]0x2013
# Legacy Windows Media Player (the fallback) without its first-run wizard.
$wmp = 'HKCU:\Software\Microsoft\MediaPlayer\Preferences'
New-Item -Force $wmp | Out-Null
Set-ItemProperty $wmp AcceptedPrivacyStatement 1 -Type DWord
Set-ItemProperty $wmp FirstRun 0 -Type DWord
try {
  # WinRT's MediaPlayer integrates with the System Media Transport Controls on its own,
  # like the Media Player app (which LTSC does not have). One item at a time: Windows
  # PowerShell cannot add to a MediaPlaybackList (its Items vector is not projected).
  Add-Type -AssemblyName System.Runtime.WindowsRuntime
  $null = [Windows.Media.Playback.MediaPlayer, Windows.Media.Playback, ContentType = WindowsRuntime]
  $null = [Windows.Media.Playback.MediaPlaybackItem, Windows.Media.Playback, ContentType = WindowsRuntime]
  $null = [Windows.Media.Core.MediaSource, Windows.Media.Core, ContentType = WindowsRuntime]
  $null = [Windows.Media.MediaPlaybackType, Windows.Media, ContentType = WindowsRuntime]

  $items = @()
  $n = 0
  foreach ($t in $tracks) {
    $n++
    $item = [Windows.Media.Playback.MediaPlaybackItem]::new(
      [Windows.Media.Core.MediaSource]::CreateFromUri([Uri]$t.FullName))
    $props = $item.GetDisplayProperties()
    $props.Type = [Windows.Media.MediaPlaybackType]::Music
    $props.MusicProperties.Title = "wjtest $dash Track $n"
    $props.MusicProperties.Artist = 'CaptionFX wjtest'
    $props.MusicProperties.AlbumTitle = 'wjtest'
    $item.ApplyDisplayProperties($props)
    $items += $item
  }
  if (-not $items) { throw "no tracks in $media" }
  $player = [Windows.Media.Playback.MediaPlayer]::new()
  $player.Volume = 0.7
  $playing = [Windows.Media.Playback.MediaPlaybackState]::Playing
  $buffering = [Windows.Media.Playback.MediaPlaybackState]::Buffering
  $opening = [Windows.Media.Playback.MediaPlaybackState]::Opening

  # The checks drive the player like mpv's IPC socket on Linux: one command per connection
  # to 127.0.0.1:$ControlPort, one line back. pause, play, next, pos (0-based track), state.
  $listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, $ControlPort)
  $listener.Start()
  $script:index = 0
  $script:skip = $false
  $script:paused = $false
  function Serve-Control {
    while ($listener.Pending()) {
      $client = $listener.AcceptTcpClient()
      try {
        $client.ReceiveTimeout = 2000
        $stream = $client.GetStream()
        $reader = New-Object IO.StreamReader($stream)
        $writer = New-Object IO.StreamWriter($stream)
        $writer.AutoFlush = $true
        $reply = switch (($reader.ReadLine() + '').Trim()) {
          'pause' { $script:paused = $true; $player.Pause(); 'ok' }
          'play' { $script:paused = $false; $player.Play(); 'ok' }
          'next' { $script:skip = $true; 'ok' }
          'pos' { "$($script:index)" }
          'state' { "$($player.PlaybackSession.PlaybackState)" }
          default { 'error: unknown command' }
        }
        $writer.WriteLine($reply)
      } catch {
      } finally {
        $client.Close()
      }
    }
  }

  Write-Host "playing $n tracks through WinRT MediaPlayer (control: 127.0.0.1:$ControlPort)"
  for ($i = 0; ; $i = ($i + 1) % $items.Count) {
    $script:index = $i
    $script:skip = $false
    $player.Source = $items[$i]
    if (-not $script:paused) { $player.Play() }
    $session = $player.PlaybackSession
    $deadline = (Get-Date).AddSeconds(5)
    while (-not $script:paused -and $session.PlaybackState -ne $playing -and (Get-Date) -lt $deadline) {
      Serve-Control
      Start-Sleep -Milliseconds 50
    }
    if (-not $script:paused -and $session.PlaybackState -ne $playing) {
      throw "track $($i + 1) does not play (state $($session.PlaybackState))"
    }
    # Until the track ends (stopped at its end) or the checks skip it; a pause waits.
    while (-not $script:skip) {
      Serve-Control
      $state = $session.PlaybackState
      $ended = $state -ne $playing -and $state -ne $buffering -and $state -ne $opening -and
               $session.NaturalDuration.TotalSeconds -gt 0 -and
               $session.Position -ge $session.NaturalDuration - [TimeSpan]::FromMilliseconds(500)
      if ($ended) { break }
      Start-Sleep -Milliseconds 100
    }
  }
} catch {
  Write-Warning "WinRT MediaPlayer: $_; falling back to Windows Media Player (no song titles)"
  $playlist = "$log\tracks.m3u"
  # A long playlist stands in for repeat.
  Set-Content $playlist ((1..100 | ForEach-Object { $tracks.FullName }) -join "`r`n")
  Start-Process "$env:ProgramFiles\Windows Media Player\wmplayer.exe" -ArgumentList '/Play', "`"$playlist`""
}
