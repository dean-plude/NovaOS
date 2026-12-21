## Metafiles

Until now gdi32 recorded no metafiles. `CreateEnhMetaFile` and
`CreateMetaFile` gave a memory DC that could be drawn on, but closing it
gave nothing, and nothing could be read or played. That left out every
program that hands pictures around as metafiles: the clipboard's
`CF_ENHMETAFILE` and `CF_METAFILEPICT`, OLE's pictures of embedded
objects (oledlg's Display As Icon among them), print previews, and
documents with an EMF or WMF picture in them.

A metafile DC now draws on a picture the size of its frame, at the
reference device's resolution, whose pixels start as "nothing drawn".
Closing it keeps what was drawn on as a bitmap record: one
`EMR_STRETCHDIBITS`, or `EMR_ALPHABLEND` with the undrawn pixels
transparent, in an EMF, and in a WMF one `META_DIBSTRETCHBLT`, or a mask
and the picture blitted together, after the map mode, window origin and
window extent the program set. Recording what was drawn rather than the
calls that drew it keeps it simple and exact. Every GDI call that draws
on a memory DC draws on a metafile DC too, and the metafile looks the same
anywhere it is played. It scales as a bitmap does, which is a real
difference from Windows for line art or text that is blown up a lot.

Playing reads metafiles made anywhere. `PlayEnhMetaFile`,
`EnumEnhMetaFile` and `PlayEnhMetaFileRecord` handle EMF picture records
and the common drawing records: lines, rectangles, ellipses, polygons and
Bézier curves, pens, brushes, fonts and text, colours, saving and
restoring, and map modes. Each is mapped from the metafile's frame into
the rectangle given. `PlayMetaFile` does the same for WMF records. gdi32
still draws only in `MM_TEXT`, so it now keeps the map mode and viewport
extent a program sets on a DC, and scales a WMF's window by them, as
containers expect when they set up a picture's rectangle before playing
it. The byte, file and copy functions work, and so do the conversions
between the two kinds, `GetWinMetaFileBits` and `SetWinMetaFileBits`.
`StretchDIBits` now applies `SRCAND`, `SRCPAINT` and `SRCINVERT`; before,
it copied for every raster operation.

The `metafiletest` self-test records, plays, converts and reads back both
kinds, including metafiles written by hand from vector records.
