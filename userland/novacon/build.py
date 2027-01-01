# novacon.dll's build hooks (tools/build_userland.py calls them with itself
# as b): libvterm (third_party/libvterm, MIT) compiled in, the VT emulator
# that edits a screen buffer's cells
import glob
import os

VTERM = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'third_party', 'libvterm')
FLAGS = ['-I', os.path.join(VTERM, 'include'), '-DNOVACON_API=__declspec(dllexport)']


def cflags(b):
    return FLAGS


def objs(b, odir):
    return b.compile_many(sorted(glob.glob(os.path.join(VTERM, 'src', '*.c'))), odir, 'novacon_vterm_', b.cflags() + FLAGS,
                          glob.glob(os.path.join(VTERM, '*', '*.h')))
