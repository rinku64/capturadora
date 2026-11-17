# Capturadora

🇪🇸 [Leer en español](README.es.md)

A desktop app to watch the **Elgato HD60 S** capture card on
[Omarchy](https://omarchy.org/), with picture and sound, as close to real time
as possible. You open it and you see and hear your console. It has no settings.

*"Capturadora" means "capture card" in Spanish.*

![Playing, with the info panel open (key I)](screenshots/playing.jpg)

When the console is off or the cable is unplugged, it tells you so and comes
back on its own when the picture returns:

![No signal screen](screenshots/no-signal.png)

## Why I made it

I play my consoles on my laptop through the capture card. Before this app I
used `mpv` for the picture, `pw-loopback` for the sound and an extra script to
close them. It worked, but it had more delay and the picture froze when I came
back from another workspace. I wanted one simple app that feels like part of
Omarchy.

## Shortcuts

| Key | What it does |
|---|---|
| `Super + Shift + C` | Open it, or go to it if it's already open (you add this shortcut, see below) |
| `Super + F` | Full screen on/off (the normal Omarchy shortcut) |
| `Super + W` or `Q` | Close |
| `↑` `↓` | Volume, with Omarchy's own volume pop-up (remembered for next time) |
| `M` | Mute |
| `I` | Show frames per second and delay |
| `?` | Show the shortcuts |

Keys without `Super` only work while the window is active, so they don't clash
with any Omarchy shortcut.

## How it keeps the delay so low

- **Picture:** it reads the capture card directly, without mpv or ffmpeg. If
  several frames are waiting, it only shows the newest one and drops the rest,
  so the delay never builds up.
- **No copies:** the graphics card reads each frame from the same memory where
  the capture card leaves it (DMABUF) and converts the colour itself. If that
  ever fails, the app uploads the frame and converts it with its own colour
  shader (key `I` tells you which one it's using).
- **Screen:** it doesn't wait for Hyprland's permission to draw each frame, so
  it gains up to one screen refresh. That's also why it doesn't freeze when you
  come back from another workspace.
- **Sound:** it uses the same PipeWire bridge as `pw-loopback`, but inside the
  app and in steps of about 5 ms instead of 15. If you unplug the capture card
  it goes silent: it never connects another input (like the microphone) to the
  speakers.
- **Resolution changes:** if the console changes resolution, the app adapts on
  its own.

**Measured** on my laptop with a Nintendo Switch at 1080p60 and the window open:
60 frames per second, about 1–2 ms from the moment the capture card delivers a
frame until the app sends it to the screen, about 12 % of one CPU core (mpv
used about 16 %) and 165 MB of memory. Compared pixel by pixel with ffmpeg, the
colour is the same (average difference 0.24 out of 255). Press `I` in the app to
see it yourself.

## Requirements

- Omarchy (Arch Linux + Hyprland).
- An **Elgato HD60 S** and its Linux driver, which is not included in Linux or
  Arch: [dougg3/hd60s-linux-driver](https://github.com/dougg3/hd60s-linux-driver)
  by Doug Brown. Install it by following its README.

## Install

```sh
git clone https://github.com/rinku64/capturadora.git
cd capturadora
bin/install
```

`bin/install` builds the app and installs it as an Arch package, so it shows up
in the app launcher. To uninstall: `sudo pacman -R capturadora`.

Optional shortcut: add this line at the end of `~/.config/hypr/bindings.lua`:

```lua
o.bind("SUPER + SHIFT + C", "Capturadora", "omarchy-launch-or-focus capturadora")
```

Plug in the capture card and open the app. If it says "Capture card not
connected", check the driver with `v4l2-ctl --list-devices`.

The app follows the language picked in Omarchy (English or Spanish).

## Build and test

```sh
bin/build      # builds build/capturadora
bin/test       # automatic tests
bin/install    # installs the package
```

Built with C++ and Qt 6 (Qt Quick), V4L2 for the picture, OpenGL ES for drawing
and PipeWire for the sound.

## Folders

| | |
|---|---|
| `src/capture.*`, `src/frame.h` | Picture: reads the capture card and hands over the newest frame |
| `src/captureview.*` | Drawing: the graphics card reads the frame directly and draws it |
| `src/audio.*` | Sound: PipeWire bridge, volume and mute |
| `src/Main.qml` | The window: picture, messages, volume and shortcuts |
| `src/theme.*`, `src/translator.*` | Omarchy theme colours and language (from Omarchy's official app template) |
| `src/i18n/es.json` | Spanish texts |
| `tests/` | Automatic tests (`bin/test`) |
| `pkgbuild/` | The package, the icon and the launcher entry |

## Security

- **No special permissions.** It reads the capture card like any video program
  run by your user, and it doesn't open other cameras (it finds the capture
  card by its name in the system, without opening anything else).
- **No network, no outside commands.** The only program it starts is
  `omarchy-osd` (Omarchy's volume pop-up), with fixed arguments.
- **The sound never connects to another input:** if the capture card
  disappears, the app stays silent instead of sending the microphone to the
  speakers.
- **It only saves the volume and mute**, in `~/.config/omarchy/capturadora.conf`.

To report a vulnerability, see [SECURITY.md](SECURITY.md).

## Credits

- The theme and language classes and the project layout follow Omarchy's
  official apps (Omacut, Monologue; MIT, David Heinemeier Hansson).
- The capture card driver is Doug Brown's
  [hd60s-linux-driver](https://github.com/dougg3/hd60s-linux-driver) (GPL-2.0).
  It is not part of this repository.

Not affiliated with Elgato or Corsair.

## License

[MIT](LICENSE)
