# novaui.dll's build hooks (tools/build_userland.py calls them with itself
# as b).  The drawing is the kernel GDI's own, compiled here from the same
# files (kernel/gdi/raster.c and its font, font_inter.c), as long as the
# kernel draws window frames: docs/design/small-kernel.md.
import os, re

HERE = os.path.dirname(os.path.abspath(__file__))
KERNEL = os.path.join(os.path.dirname(os.path.dirname(HERE)), 'kernel')
SHARED = [os.path.join(KERNEL, f) for f in ('gdi/raster.c', 'gdi/font_inter.c', 'lib/inflate.c')]
HEADERS = [os.path.join(KERNEL, h) for h in ('wm/input.h', 'gdi/gdi.h', 'gdi/raster.h', 'gdi/font.h', 'include/types.h', 'mm/vmm.h',
                                             'lib/string.h', 'lib/inflate.h', 'ke/printf.h', 'hal/framebuffer.h')]


def objs(b, odir):
    return b.compile_many(SHARED, odir, 'novaui_', b.cflags(), HEADERS)


def exports(names):
    """what apps may call: the GDI's drawing and novaui.h's functions, not
    the memory and surface underneath"""
    return sorted(n for n in names if re.match(r'(Gdi|Icon|App|File|Theme|Wm|Ui|Input)[A-Z]', n))


def link(b, odir, objs, deps, base):
    b.link_dll(odir, 'novaui', objs, deps, base, extra=[f'/export:{n}' for n in exports(b.defined_names(objs))])
