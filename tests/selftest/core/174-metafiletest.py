# Metafiles (gdi32's metafile.c, userland/programs/metafiletest.c): an
# enhanced metafile recorded from GDI drawing, its bytes, header, file and
# copy, played back scaled with what was not drawn on left transparent; a
# hand-written EMF of vector records; a Windows metafile recorded with a
# map mode and window extent and played through the target's viewport
# extent, and a hand-written one; and the conversions between the two.
DOC = ('`metafiletest` (metafiles: enhanced and Windows metafiles recorded from GDI drawing and played back scaled, '
       'undrawn parts transparent; their bytes, header, file and copy; hand-written vector records; the conversions '
       'between the two kinds; 64- and 32-bit)')
TESTS = [
    Test('metafiles x64', 'metafiletest', [r'metafiletest: \d+ passed, 0 failed']),
    Test('metafiles x86', r'C:\Programs\x86\metafiletest.exe', [r'metafiletest: \d+ passed, 0 failed']),
]
