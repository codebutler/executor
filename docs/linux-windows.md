# Windows of a program on a Wayland desktop

The front end `wayland-windows` shows each window of a program as a window of a
Wayland compositor, and the menu bar as one more; menus are popups. Nothing of
the Mac's desktop is drawn. `--one-window` shows the whole screen in one window
instead, and `--size` says how large it is.

## Building

```bash
git submodule update --init --recursive
scripts/apply-native-patches.sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DFRONT_ENDS=wayland-windows
ninja -C build
```

It needs `wayland-client`, `wayland-scanner`, `wayland-protocols` and Boost; the
patches are for addresses of 64 bits.

## Options

| Option | What it does |
|---|---|
| `--name` | the title of windows that have none |
| `--app-id` | the application id, by which a desktop finds the icon |
| `--one-window` | the Mac's screen in one window |
| `--sound-output <file>` | writes what is played to a file or pipe |
| `--keep-list <file>` | keeps what programs delete or write over, and adds to this file what it put where (`src/file/localvolume/kept.h`) |
| `--keep-prefix <text>` | how the names of the folders begin that it is kept in; needs `--keep-list` |

`LocalVolume=<folder>` in the environment makes one folder the only disk;
nothing outside it can be reached. `SystemFolder` and the other places are read
from the environment as before.

## Where windows are

A Mac program places its windows itself. On a compositor with the experimental
`xx-zones-v1` they are where the program put them; on any other the compositor
places them, and a drag of the title bar is the compositor's own.

## Input

Alt and the logo key are Command, the right Alt is Option. Keys go by their
position, as those of a Mac's keyboard did: the layout is the one in the System
file. Text on the clipboard is shared both ways; a copy a program makes only as
it is left is on the clipboard when it is used again. A window closed from the
taskbar is sent Command-W, the menu bar Command-Q.

## Network

MacTCP is answered by the system's own sockets, as is its name resolver.

## Not there yet

Pictures on the clipboard, input methods, and drags to and from the desktop.
