# Harp

The desktop for [ZenOS](https://github.com/Z-Proj/ZenOS). It's a small compositor and window server that draws straight to the framebuffer, with no X11 or Wayland underneath.

It started life inside the ZenOS tree and now lives here.

## What's in it

- Movable, resizable windows, a dock and an app menu
- Desktop icons, context menu, wallpapers, screenshots
- Login and lock screen

## Keys

| Key       | Action         |
|-----------|----------------|
| `Super`   | App menu       |
| `Super+L` | Lock           |
| `Alt+Tab` | Switch windows |
| `Esc`     | Close the menu |

## Building

Harp builds as part of ZenOS, which fetches this repo into `userland/temp/harp`:

    make -C userland/files/harp install

It expects the ZenOS tree around it (`userlib.h`, the sysroot, `vhd_man`), so a standalone clone won't build that way.

For hacking without booting the OS, there's a Linux build:

    make -f linux.mk

## Writing apps

Clients talk to Harp through [`harp_api.h`](https://github.com/Z-Proj/ZenOS/blob/main/userland/include/harp_api.h).

## Status

Work in progress, so expect rough edges. Bug reports and patches welcome.

## License

MIT. The bundled `stb` headers carry their own license.
