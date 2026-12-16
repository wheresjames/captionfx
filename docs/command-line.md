# Command line

## captionfx

```
captionfx [options]
```

| Option | Meaning |
|---|---|
| `--config PATH` | Use `PATH` instead of the default configuration file. Each configuration file has its own instance. |
| `--settings[=PAGE]` | Open the settings window, in the running instance if there is one. `PAGE`: `effect`, `displays`, `displays/titlebar`, `displays/widget`, `displays/tray`, `general`, `title`, `audio`, `windows`, `about`; `close` closes it. |
| `--edit-effect ID` | Open the effect editor on effect `ID`, or on a new effect with `new`. |
| `--status` | Print the running instance's state as JSON and exit. |
| `--quit` | Ask the running instance to quit (it saves pending settings) and wait for it. Needs no display. |
| `--headless` | Run without tray, settings or widget, configured by the file only. |
| `--version` | Print the version. |
| `--help` | Show the options. |

Starting `captionfx` while an instance for the same configuration is running asks that
instance to show its settings window and exits. `SIGTERM` and `SIGINT` make an instance
quit cleanly, saving pending settings.

`--status`, `--quit` and the second-instance handling use the Qt build; a headless
instance stops on `SIGTERM`.

### --status

A JSON object describing the running instance:

| Field | Contents |
|---|---|
| `version`, `pid`, `config` | Version, process id, configuration file |
| `enabled`, `visible` | The master switch; whether the title bar effect is showing |
| `focused_app` | Application id of the focused window, decorated or not |
| `target` | The decorated window: `id`, `app`, `title`, `strip` (device px), `scale`, `csd`, `recreated`, `title_area`, `corner_radius`, `holes`; `null` when none |
| `effect`, `fallback`, `effect_status` | The effect id (or `classic`); whether the built-in stand-in is drawn; the shader's state or compile error |
| `fps`, `render_ms` | Title bar frames in the last second, average render and present time |
| `text`, `text_is_song`, `now_playing` | Text drawn on the strip; whether it is the song; the current track and player |
| `audio`, `overlay` | Audio capture and overlay backend state |
| `displays` | One entry each for `titlebar`, `widget`, `tray`: `enabled`, `visible`, `rect`, `fps`, `render_ms`, `docked`, `reserved`, `positioned`, `text`, `reason` |
| `settings_window` | While it is open: `page`, `rect`, `fits`, `options_enabled`; else `null` |
| `analysis`, `mood` | Which mood analyses run; the current slow mood values, tempo, speech, sections and drops |

## captionfx-render

Renders effects offline into a PNG contact sheet: one row per point in time, from a WAV
file or a built-in test signal. It needs no display or audio device (shaders need an EGL
device, or Mesa's software renderer).

```sh
captionfx-render --shader aurora sheet.png
captionfx-render --shader neon_sign --title "Artist – Song" --recreate sheet.png
captionfx-render --classic --colors favorite --fade updown --draw scope sheet.png
captionfx-render --signal rock --trace          # print the mood analysis over time
captionfx-render --list                          # effect and layer ids
```

| Option | Meaning |
|---|---|
| `--shader NAME`, `--param NAME=V` | A shader effect (id or `.glsl` path) and option values |
| `--colors ID --fade ID --draw ID` | Built-in layers |
| `--classic` | The Title Toy (2002) effects |
| `--wav FILE`, `--signal NAME` | Audio input (default: a built-in test signal); `--list-signals` lists the signals |
| `--write-wav FILE` | Write the input audio to a 16-bit WAV and stop |
| `--trace` | Print the audio analysis every `--every` seconds instead of rendering |
| `--size WxH` | Strip size (default 900x36) |
| `--frames N`, `--every S`, `--fps N` | Rows, seconds between rows, simulated frame rate |
| `--clock-start S` | Start the effect clock at S seconds |
| `--title TEXT`, `--title2 TEXT`, `--switch-at S`, `--transition T` | Title text, and an animated title change |
| `--recreate` | Render as a recreated title bar |
| `--background`, `--no-background` | Draw background on, off (default off) |
