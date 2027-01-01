# novaui.dll's build hooks (tools/build_userland.py calls them with itself
# as b).  Unpacking is the kernel's own, compiled here from the same file.
import os, re

HERE = os.path.dirname(os.path.abspath(__file__))
KERNEL = os.path.join(os.path.dirname(os.path.dirname(HERE)), 'kernel')
SHARED = [os.path.join(KERNEL, f) for f in ('lib/inflate.c',)]
HEADERS = [os.path.join(KERNEL, h) for h in ('wm/input.h', 'gdi/gdi.h', 'include/types.h', 'mm/vmm.h',
                                             'lib/string.h', 'lib/inflate.h', 'ke/printf.h', 'hal/framebuffer.h')]


def objs(b, odir):
    return b.compile_many(SHARED, odir, 'novaui_', b.cflags(), HEADERS)


def exports(names):
    """what apps may call: the drawing and novaui.h's functions, not
    the memory and surface underneath"""
    return sorted(n for n in names if re.match(r'(Gdi|Icon|App|File|Theme|Wm|Ui|Input)[A-Z]', n))


def link(b, odir, objs, deps, base):
    b.link_dll(odir, 'novaui', objs, deps, base, extra=[f'/export:{n}' for n in exports(b.defined_names(objs))])
