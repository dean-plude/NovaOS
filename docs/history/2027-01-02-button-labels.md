## Button labels in Wine Mono programs keep their bottoms

Subtitle Edit's buttons cut their labels off at the baseline: "Play" read
"Plav" and "Google it" read "Gooale". Wine Mono lays a button's text out
in a rectangle as tall as the font's height in GDI+ (`Font.Height`) and
draws it with GDI's `DrawText`, centred on one line. GDI+ gave a height
below the cell of the GDI font made from the same font (18 pixels against
19 for Wine Mono's 11-point Microsoft Sans Serif), so `DrawText` moved
the line up and cut off its last rows. A GDI+ font's height is now never
less than that cell, as on Windows, where the two agree.
`drawtexttest` checks it, with where `DrawText` centres and cuts a line.
