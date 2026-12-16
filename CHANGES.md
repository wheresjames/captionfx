# CHANGES

- `+` Added
- `-` Removed
- `!` Fixed
- `*` Changed

## 3.0.1

- `*` Draw background is off by default (`draw_background = false`); a saved
  `config.toml` keeps its own setting
- `+` `captionfx-render --background`: Draw background on (`--no-background` turns it off)
- `!` The install commands in the README and in `install.sh` and `install.ps1` download
  from `master`: the `main` they named doesn't exist (404). So does `install.sh` where there
  is no release
- `!` The Homebrew formula's `head` builds `master`

## 3.0.2

- `*` Release workflow: the macOS unit tests and installer checks are one job, run only
  when Run workflow's macOS box is ticked; a tag no longer waits for a macOS runner that
  may never come and fails the run when it doesn't
