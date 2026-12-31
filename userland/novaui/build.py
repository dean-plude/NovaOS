# novaui.dll's build hooks (tools/build_userland.py calls them with itself
# as b).  The drawing is the kernel GDI's own, compiled here from the same
# files (kernel/gdi/raster.c and its font, font_inter.c), and so are
# pictures (icon.c, png.c), the buttons and scroll bars (kernel/apps/ui.c)
# and the glyphs and icons (glyphs.c, appinfo.c), until the desktop has
# left the kernel too: docs/design/small-kernel.md.
import os, re

HERE = os.path.dirname(os.path.abspath(__file__))
KERNEL = os.path.join(os.path.dirname(os.path.dirname(HERE)), 'kernel')
SHARED = [os.path.join(KERNEL, f) for f in ('gdi/raster.c', 'gdi/font_inter.c', 'gdi/icon.c',
                                             'gdi/png.c', 'apps/ui.c', 'apps/glyphs.c', 'apps/appinfo.c')]
HEADERS = [os.path.join(KERNEL, h) for h in ('apps/ui.h', 'apps/glyphs.h', 'apps/shapes.h', 'apps/appinfo.h', 'wm/input.h',
                                             'gdi/gdi.h', 'gdi/raster.h', 'gdi/font.h', 'gdi/icon.h', 'gdi/png.h',
                                             'include/types.h', 'mm/vmm.h', 'lib/string.h', 'ke/printf.h',
                                             'hal/framebuffer.h')]


def objs(b, odir):
    return b.compile_many(SHARED, odir, 'novaui_', b.cflags(), HEADERS)


def exports(names):
    """what apps may call: the GDI's drawing and novaui.h's functions, not
    the memory and surface underneath"""
    return sorted(n for n in names if re.match(r'(Gdi|Icon|App|File|Wm|Ui|Input)[A-Z]', n))


def link(b, odir, objs, deps, base):
    b.link_dll(odir, 'novaui', objs, deps, base, extra=[f'/export:{n}' for n in exports(b.defined_names(objs))])
