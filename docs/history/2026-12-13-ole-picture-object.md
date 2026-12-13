## OLE's picture object, and icon handles that fit in 32 bits

Git Extensions stopped on its first window with a bug report: its text
editor loads a cursor from a `.cur` resource, and .NET's WinForms builds
every `Cursor` read from a stream with OLE Automation's picture object,
which NovaOS did not have (`Unable to find an entry point named
'OleCreatePictureIndirect' in DLL 'OLEAUT32.dll'`).

- oleaut32 now has `OleCreatePictureIndirect`, `OleLoadPicture` and
  `OleLoadPictureEx`: an `IPicture` with `IPersistStream` that holds an
  icon (`.ico`), a cursor (`.cur`, with its hot spot) or a bitmap
  (`.bmp`), made from a handle or loaded from a stream.  It reports its
  size in HIMETRIC, draws itself (`Render`) and saves what it loaded.
  Other image formats are refused as not a picture.
- An `IPicture` hands its handle out as a 32-bit `OLE_HANDLE`, and
  WinForms widens it back to a pointer.  On Windows a USER handle always
  fits in 32 bits, but NovaOS's HICON is the icon's address, and with
  ASLR a 64-bit program's heap can be far above 4 GiB.  user32 now keeps
  icons and cursors in pages below 4 GiB in a 64-bit process.
- With the cursor loading, Git Extensions stopped at the next resource,
  an image .NET reads with `Bitmap(Stream)` that GDI+ did not know
  (`Image format is unknown`).  gdiplus now reads icons and cursors as
  bitmaps, as Windows' GDI+ does: the largest, deepest image of the
  file, a PNG or a bitmap with 1 to 32 bits a pixel and its mask.
- The kernel log now shows a long command line whole, in pieces of 512
  characters: a .NET program's error report is started with what went
  wrong on its command line, and a log line held only the first 1,000
  characters of it.
- Git Extensions now opens its language chooser and goes on to its
  next windows, but one of them stays open after the test's keys.  When
  a windowed program is still running after the test closes it, the app
  corpus now prints the screen before each key and at the end into the
  log, so the window that stayed shows there.

`comtest` (core self-tests, 64- and 32-bit) loads an icon, a cursor and a
bitmap through the picture object, widens the handle back from 32 bits
and checks the cursor's hot spot.  It also loads both into GDI+ and
checks their size, format and pixels, and a 4-bit icon's mask.
