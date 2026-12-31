# Harp

The desktop for [ZenOS](https://github.com/Z-Proj/ZenOS). It's a small compositor and window server that draws straight to the framebuffer, with no X11 or Wayland underneath.

It started life inside the ZenOS tree and now lives here.

## What's in it

- Movable, resizable windows, a dock and an app menu
- Desktop icons, context menu, wallpapers, screenshots
- Login and lock screen
- Notifications and a system tray
- Type to search in the app menu, right-click for extra power or dock pinning
- Window snapping with magnetic edges
- Clipboard history, calendar, status icons

## Keys

| Key       | Action         |
|-----------|----------------|
| `Super`   | App menu       |
| `Super+L` | Lock           |
| `Alt+Tab` | Switch windows |
| `Super+Arrows` | Snap |
| `Super+V` | Clipboard history |
| `Super+D` | Show desktop |
| `Super+1..4` | Switch workspace |
| `Super+Shift+1..4` | Move window |
| `Super+T` | Keep on top |
| `Super+F` | Fullscreen |
| `PrintScreen` | Screenshot |
| `Super+/` | Shortcut sheet |
| `Super+Q` | Close |
| `Super+Enter` | Terminal |
| `Esc`     | Close the menu |

## Building

Harp builds as part of ZenOS, which fetches this repo into `userland/temp/harp`:

    make -C userland/files/harp install

It expects the ZenOS tree around it (`userlib.h`, the sysroot, `vhd_man`), so a standalone clone won't build that way.

## Linux (X11)

Needs the dev packages for X11, Xi, Xcomposite, Xdamage, Xfixes, Xext, FreeType, D-Bus and PAM.

    make -f linux.mk
    sudo make -f linux.mk install

Then log out and pick **Harp** in your login manager. From a bare TTY, `startx /usr/local/bin/harp-session` works too.

`make -f linux.mk run` opens it in a Xephyr window (install once first, for the assets).

Extra keys on Linux: Volume keys and the slider use `wpctl`. Put startup programs in `~/.config/harp/autostart`.

## Writing apps

Clients talk to Harp through [`harp_api.h`](https://github.com/Z-Proj/ZenOS/blob/main/userland/include/harp_api.h).

## Status

Work in progress, so expect rough edges. Bug reports and patches welcome.

## License

MIT. The bundled `stb` headers carry their own license.
