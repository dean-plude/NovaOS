## Windows that repaint themselves nonstop show their frames

ShareX's region capture window showed black instead of the screen it
froze. Its OnPaint ends by invalidating the window again, so the window
always waits to be painted once more, and the thread painting it never
goes idle. user32 showed a window's new pixels at EndPaint only when
nothing in it waited to be painted, or when its thread went idle, so a
window like this never reached the screen. EndPaint now also shows the
changes once they are 50 ms old, so animations and overlays that repaint
nonstop show their frames. `painttest` checks a window that invalidates
itself in every WM_PAINT and reads the screen under it.
