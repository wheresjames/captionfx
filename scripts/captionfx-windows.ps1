# Windows part of scripts/captionfx.cmake install: Windows locks a running .exe, so the
# CaptionFX copies running from the prefix are asked to quit before the install replaces
# them, and are started again afterwards with the same options, each in the desktop
# session it ran in. (On Linux the script does this itself, after installing.)
#
#   captionfx-windows.ps1 stop  <prefix> <state.json>   quit the running copies, remember them
#   captionfx-windows.ps1 start <state.json>            start them again
#
# A copy in another session than this script's (the script runs over SSH, the copy on the
# desktop) is started through a one-off scheduled task that runs in the user's interactive
# session.
param(
  [Parameter(Mandatory = $true)][ValidateSet('stop', 'start')][string]$Action,
  [Parameter(Mandatory = $true)][string]$First,
  [string]$Second
)
$ErrorActionPreference = 'Stop'

# The arguments after the program in a command line ("C:\x\captionfx.exe" --config "a b").
function Get-Arguments([string]$commandLine) {
  $c = $commandLine.TrimStart()
  if ($c.StartsWith('"')) { $end = $c.IndexOf('"', 1); if ($end -lt 0) { return '' }; return $c.Substring($end + 1).Trim() }
  $space = $c.IndexOf(' ')
  if ($space -lt 0) { return '' }
  return $c.Substring($space + 1).Trim()
}

# Options that only make sense once: the settings window or the editor opened at start.
function Get-RestartArguments([string]$arguments) {
  $a = $arguments -replace '(^|\s)--settings(?=\s|$)', ' '
  $a = $a -replace '(^|\s)--edit-effect\s+("[^"]*"|\S+)', ' '
  return ($a -replace '\s+', ' ').Trim()
}

function Get-ConfigArgument([string]$arguments) {
  if ($arguments -match '(^|\s)--config\s+("([^"]*)"|(\S+))') {
    $path = if ($Matches[3]) { $Matches[3] } else { $Matches[4] }
    return @('--config', $path)
  }
  return @()
}

if ($Action -eq 'stop') {
  $prefix = [IO.Path]::GetFullPath($First)
  $exe = [IO.Path]::GetFullPath((Join-Path $prefix 'bin\captionfx.exe'))
  $stopped = @()
  $running = @(Get-CimInstance Win32_Process -Filter "Name = 'captionfx.exe'" |
    Where-Object { $_.ExecutablePath -and ([IO.Path]::GetFullPath($_.ExecutablePath) -ieq $exe) })
  foreach ($p in $running) {
    $arguments = Get-Arguments $p.CommandLine
    Write-Host "-- CaptionFX: stopping the running copy (pid $($p.ProcessId)) for the install"
    # Politely first (it saves its settings), then by force.
    $config = Get-ConfigArgument $arguments
    try { & $exe @config --quit 2>&1 | Out-Null } catch { }
    $proc = Get-Process -Id $p.ProcessId -ErrorAction SilentlyContinue
    if ($proc -and -not $proc.WaitForExit(3000)) {
      Stop-Process -Id $p.ProcessId -Force -ErrorAction SilentlyContinue
      Start-Sleep -Milliseconds 500
    }
    $stopped += [pscustomobject]@{ Exe = $exe; Arguments = (Get-RestartArguments $arguments); SessionId = $p.SessionId }
  }
  ConvertTo-Json -InputObject @($stopped) | Set-Content -Encoding UTF8 $Second
  exit 0
}

# start
if (-not (Test-Path $First)) { exit 0 }
$copies = @(Get-Content -Raw $First | ConvertFrom-Json)
Remove-Item $First -Force
$session = (Get-Process -Id $PID).SessionId
foreach ($c in $copies) {
  if (-not $c -or -not $c.Exe) { continue }
  $shown = if ($c.Arguments) { "$($c.Exe) $($c.Arguments)" } else { $c.Exe }
  if ($c.SessionId -eq $session) {
    if ($c.Arguments) { Start-Process -FilePath $c.Exe -ArgumentList $c.Arguments } else { Start-Process -FilePath $c.Exe }
    Write-Host "-- CaptionFX: started $shown"
    continue
  }
  # Another session (this script runs over SSH, say): the user's interactive one.
  $name = "CaptionFX restart $([guid]::NewGuid())"
  try {
    $taskAction = if ($c.Arguments) { New-ScheduledTaskAction -Execute $c.Exe -Argument $c.Arguments } else { New-ScheduledTaskAction -Execute $c.Exe }
    $principal = New-ScheduledTaskPrincipal -UserId ([Security.Principal.WindowsIdentity]::GetCurrent().Name) -LogonType Interactive
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit ([TimeSpan]::Zero)
    Register-ScheduledTask -TaskName $name -Action $taskAction -Principal $principal -Settings $settings | Out-Null
    Start-ScheduledTask -TaskName $name
    Start-Sleep -Seconds 2
    Write-Host "-- CaptionFX: started $shown in the desktop session"
  } catch {
    Write-Host "-- CaptionFX: could not start $shown in the desktop session ($_); start it yourself."
  } finally {
    Unregister-ScheduledTask -TaskName $name -Confirm:$false -ErrorAction SilentlyContinue
  }
}
