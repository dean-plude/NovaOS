## A GDI+ font is as tall as the GDI font made from it

A font's height in GDI+ (`GdipGetFontHeight`, which .NET's `Font.Height`
reads) was less than the cell of the GDI font made from the same font:
17.75 pixels against 19 for 11-point Microsoft Sans Serif, and 12.91
against 14 for 8-point Tahoma. On Windows the two agree, and Windows
Forms programs lay one line of GDI text out in a row as tall as
`Font.Height`, so a shorter row cut the line off. GDI+ now never gives
less than that cell. `drawtexttest` checks it, and where `DrawText`
centres and cuts a line in a short rectangle.

Subtitle Edit's button labels are still cut off at the baseline. Wine
Mono draws them in the button's client area less 4 pixels on each side
(15 rows there), which is less than Inter's cell at 11 points.
