# Ardour with a native Wayland backend (work in progress)

This is a fork of [Ardour](https://ardour.org/). It adds a Wayland backend to `ydk`, the GDK fork in `libs/tk/ydk`. With it, the Ardour GUI can run as a native Wayland client. X11 is still the default. This fork is not an upstream release. Upstream documentation: <https://ardour.org/development.html>.

Status on 2026-11-03: the backend runs the Ardour editor, mixer, dialogs, menus and plugin windows on one machine (sway 1.12, Dummy audio engine). It is not ready for daily use. See [Known problems](#known-problems).

## Run it

```
GDK_BACKEND=wayland ardour9
```

Without `GDK_BACKEND=wayland` the X11 backend is used, even inside a Wayland session. Both backends are built into one `libydk`.

## Build it

Linux only. Build as usual (`./waf configure && ./waf build`, see the upstream page above). New build dependencies: `wayland-client` and `wayland-cursor` 1.20 or newer, `xkbcommon` 0.7 or newer, `cairo` 1.14 or newer, `glib` 2.68 or newer. The generated protocol code is committed, so `wayland-scanner` is not needed. `waf` runs `git describe HEAD` to get the version, and this fork has no tags. Before the first build, run `git tag -a 9.99-wl -m wl`. Without an annotated tag, `waf configure` fails.

macOS and Windows are not tested. The generic code is guarded so that those backends should still compile, but nobody has built them.

## Use with Nix

The repository has a flake. It builds on the nixpkgs revision pinned in `flake.lock`.

```nix
# flake.nix of your system
inputs.ardour-wayland.url = "github:diegobarrosaraya/ardour";

# NixOS
environment.systemPackages = [ ardour-wayland.packages.${pkgs.system}.default ];

# or with the overlay, which adds pkgs.ardour-wayland
nixpkgs.overlays = [ ardour-wayland.overlays.default ];
```

- Run it without installing: `nix run github:diegobarrosaraya/ardour#wayland`. This sets `GDK_BACKEND=wayland`. `nix run github:diegobarrosaraya/ardour` starts the X11 backend.
- Build shell: `nix develop` gives the dependencies of the package plus wayland, gdb, weston, valgrind and Xvfb. Then run `./waf configure --cxx17 --optimize && ./waf build`.
- Caveats: only x86_64-linux was built and run. aarch64-linux is declared and untested. The package does not run `./waf test`. Plugin sandboxing is not covered, and no real plugin was run.

## What is in the tree

| Path | Content |
|---|---|
| `libs/tk/ydk/wayland/` | The Wayland backend: windows, input, popups, clipboard, drag and drop, cursors, shapes, fonts, scale. |
| `libs/tk/ydk/gdkbackend.c` | Picks X11 or Wayland at run time and forwards the public GDK calls. |
| `libs/tk/ytk/` and `gtk2_ardour/` | Guards: code that assumed an X11 display now checks `gdk_x11_display_is_x11()`. |
| `libs/tk/ytk/tests/wayland/` | The tests, see below. |

Design notes for the backend (milestones M1 to M10) are in `PLANNING.md` on the branch `ydk-wayland` of this repository. That branch is the standalone copy where the backend was first built and tested. This tree is the merged result.

## Tests

All tests run without a real desktop session.

| Script | What it runs |
|---|---|
| `libs/tk/ytk/tests/wayland/run-tests.sh` | Programs T0.1 to T0.17 on headless weston, under valgrind, and on Xvfb (X11). Needs `weston`, `Xvfb`, `valgrind`. |
| `libs/tk/ytk/tests/wayland/run-seat-tests.sh` | T0.10, T0.12, T0.15, T0.16 and T0.17 on a headless sway with a virtual pointer and keyboard. Several output layouts, one like a laptop panel at 1.5 next to an external screen at 1. Set `HARNESS_WLR_RENDERER=gles2` or `vulkan` to run that sway on the GPU. Needs `sway`, `grim`. |
| `libs/tk/ytk/tests/wayland/run-snapshot-demo.sh` | The demo of the standalone copy, run against this tree's `libydk`. One check is known to fail: M9 "audit a" asserts an old key serial rule that was changed on purpose. |

Headless weston has no seat, so pointer grabs, popups and menus are tested on the headless sway.

## Known problems

- **Menus close when focus moves.** Sway closes all popups of a window when keyboard focus moves to another window of the same program. With `focus_follows_mouse yes` this happens when the pointer reaches a detached mixer or plugin window. Sway behaviour, not fixable here.
- **Scale changes (mostly fixed, not fully confirmed).** A window used to start at the scale of the first output and switch after the compositor reported the real one, and a window that moved between outputs could stay partly blank until something redrew it. Windows and popups now start at a better scale, and a scale change repaints the whole window before it is committed. T0.16 and T0.17 test this on weston, Xvfb and the headless sway (scale 1, 1.25, 1.5, 2, two outputs). T0.17 also checks that every pixel that changes between two commits lies inside the damage that was sent. On the author's real sway session the blank widgets were seen before this fix, and once more after it, when the engine restart made sway move the Audio/MIDI Setup dialog to another output. Moving the dialog by hand afterwards showed no blank widgets. The case never appeared on the headless sway with the pixman, gles2 or vulkan renderers. Treat it as open until it stays away on a real session.
- **Ardour engine crash after a buffer size change (not Wayland).** With the Dummy engine, changing the buffer size while the engine runs can corrupt the heap and abort Ardour (`double free or corruption`). Cause: `DummyAudioBackend::set_buffer_size` writes the new size without a lock while the process thread still reads it. It reproduces without any GUI, and on X11. This tree does not fix it.
- **Two outputs.** Monitors are reported relative to the output of the window in use. Windows on the other output, and tooltips or plugin windows there, still see the wrong rectangle.
- **Greyed text is faint.** Ardour's theme sets insensitive text darker than the background. It is equally faint on X11.
- **A click that moves focus to another window also reaches that window.** X11 swallows it.
- **Not implemented:** absolute window positions (Wayland has none), subsurfaces (native child windows and drag icons are not drawn), INCR clipboard transfers, `xdg-activation`, `xdg-decoration`, text-input, idle-inhibit, touch, tablet, cursor animation, HiDPI sign-off, a build without Wayland (`--without-wayland`).
- **Plugin windows.** X11 plugin editors (LXVST, VST3 X11, LV2 X11UI) fall back to the generic plugin window. Not tested with real plugins.
- **Crash before a session exists (upstream, not Wayland).** Moving the mouse over the empty editor before a session is loaded divides by zero in `Temporal` (the superclock rate is still 0). It happens on X11 too. This tree does not contain a workaround.
- **Compositors.** Only sway 1.12 was used (headless, plus one real session). Mutter and KWin were not run.

## Credits and licence

Ardour is free software under the GPL v2 or later. The Wayland work in this fork is released under the same licence.
