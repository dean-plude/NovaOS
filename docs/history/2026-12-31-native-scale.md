## NovaOS's own apps are sharp on a high-resolution screen

- `novaui.dll`'s windows were drawn at 96 DPI and enlarged by the desktop,
  unless the display was set to show programs 192 DPI. They are always
  drawn at the scale the desktop has now (user32's `NovaNativeScale`), as
  the built-in apps were inside the kernel.
- A program's window may have 3840 x 2400 pixels (2560 x 1600 before), so
  one that covers a 4K screen at scale 2 is drawn whole.
