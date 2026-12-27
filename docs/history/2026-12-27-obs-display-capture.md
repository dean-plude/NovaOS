## Desktop Duplication: OBS Studio captures the screen

OBS Studio's Display Capture showed only black. OBS reads the screen
through DXGI Desktop Duplication (`IDXGIOutput1::DuplicateOutput`), since
Windows Graphics Capture isn't available, and DXVK's outputs refuse it
(`E_NOTIMPL`).

NovaOS's dxgi now wraps the outputs that its wrapped DXVK adapters hand
out. Every call goes on to DXVK's output except `DuplicateOutput` and
`DuplicateOutput1`. Those give a duplication of NovaOS's own: each frame
is read from the screen with BitBlt, as GDI capture programs read it, and
copied into a BGRA texture on the program's own Direct3D 11 device, about
30 times a second. Dirty and move rectangles, the pointer's shape and
`MapDesktopSurface` aren't given: the whole frame comes each time, and the
pointer is in the picture as BitBlt sees it.

OBS's test now adds a Display Capture source before it records. The
preview shows the desktop (OBS within it), the screenshot check covers
that, and the saved scene collection must hold the capture source. OBS
Studio is now rated Silver.
