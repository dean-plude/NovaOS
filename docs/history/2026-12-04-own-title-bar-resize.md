## Windows that draw their own title bar are drawn at their new size

A fix to [own title bars](2026-12-03-own-title-bars.md): when the desktop
resized or maximized a window that draws its own title bar, the program
learnt the window's new size but its bitmap kept the old one, so
everything it drew past the old size was lost.  The nightly app corpus
caught it in Firefox: maximized, it laid out its tabs and toolbar for the
whole screen, but only the part that fitted its first, smaller window
showed, and the rest was grey.

- **The bitmap follows the window** (`kernel/um/um_gui.c`'s `gui_tick`):
  the desktop tells the program of a new client size for every window it
  may resize, which now includes one made resizable after it was shown,
  such as a window that draws its own title bar (`CTL_SET_FRAME`'s
  resizable bit), not only those created resizable.

`frametest` now checks that the program's drawing reaches its client
area's far corner after its own border resizes the window and after a
double click maximizes it.
