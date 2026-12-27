## GetPixel reads the screen

GetPixel on the screen's DC (`GetDC(NULL)`) gave `CLR_INVALID`, because
that DC holds only a small scratch bitmap; BitBlt from it already copied
what the screen shows. Colour pickers, macro tools and games that check a
pixel on the screen read it with GetPixel, so they got white (all bits
set) wherever they looked. GetPixel on the screen's DC now reads the
screen as BitBlt does. `painttest` checks that both agree.
