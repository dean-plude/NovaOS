#!/usr/bin/env python3
"""Build NovaOS's Windows userland and embed it into the kernel.

    tools/build_userland.py [--jobs N] [--wm-surfaces-only] [--program-only NAME] OUT_DIR GENERATED_C KERNEL_SYSCALL_H
    tools/build_userland.py --check      (load the DLL and program manifests only)

Independent DLLs, programs and objects build concurrently: at most N
compiler/linker processes run at once (--jobs N or -j N; default the CPU
count; --jobs 1 builds one step at a time).  A DLL links after the DLLs it
depends on, and the output files are the same whatever N is.  The 64-bit
pass, the 32-bit pass and NetSurf's objects share that budget and build side
by side (NetSurf links once the 64-bit import libraries it needs exist); a
failed command's output is printed in one piece, headed by its pass
([x64], [x86] or [netsurf]).

Compiles, with clang --target=x86_64-pc-windows-msvc and lld-link:
  ntdll.dll, kernel32.dll, msvcrt.dll, ...  -> C:\\Windows\\System32
  crt/crt0.c (static startup code) + programs/*.c -> C:\\Programs\\*.exe
    (with programs/NAME.rc compiled by llvm-rc: the program's icon)
  the NetSurf browser (tools/build_netsurf.py) -> C:\\Programs\\NetSurf
and writes GENERATED_C: every file pulled in with .incbin plus a table the
kernel uses to install them on drive C: at boot.  Set NOVA_NO_NETSURF=1 to
leave the browser out (it is most of the build time and image size).
With --program-only NAME, only the x64 program and its declared DLL/startup
dependencies are built; GENERATED_C is still required for CLI compatibility
but is not read or rewritten.
"""
import fcntl, functools, glob, hashlib, os, re, shutil, subprocess, sys, tempfile, threading, time, types

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_netsurf
import bundle_firefox
import bundle_mesa

HERE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'userland')
def parse_args(argv):
    """(positional arguments, --check, jobs, optional single program)"""
    pos, jobs, program_only, it = [], os.cpu_count() or 4, None, iter(argv)
    for a in it:
        if a in ('--jobs', '-j'):
            a = '--jobs=' + next(it, '')
        elif a.startswith('-j') and a[2:].isdigit():
            a = '--jobs=' + a[2:]
        if a.startswith('--jobs='):
            if not a[7:].isdigit() or int(a[7:]) < 1:
                raise SystemExit('--jobs takes a number of at least 1')
            jobs = int(a[7:])
        elif a == '--program-only':
            program_only = next(it, '')
            if not program_only:
                raise SystemExit('--program-only requires a program name')
        elif a not in ('--check', '--wm-surfaces-only'):
            pos.append(a)
    return pos, '--check' in argv, jobs, program_only

ARGS, CHECK, JOBS, PROGRAM_ONLY = parse_args(sys.argv[1:])
if CHECK:
    out = gen_c = syscall_h = inc_gen = None
else:
    if len(ARGS) != 3:
        raise SystemExit(__doc__)
    out, gen_c, syscall_h = ARGS
    inc_gen = os.path.join(out, 'include')
    os.makedirs(inc_gen, exist_ok=True)

TARGETS = {'x64': 'x86_64-pc-windows-msvc', 'x86': 'i686-pc-windows-msvc'}
COMMON_FLAGS = ['-O2', '-ffreestanding', '-nostdlibinc',
                '-fno-stack-protector', '-mno-stack-arg-probe', '-fms-extensions', '-fasync-exceptions',
                '-Wall', '-Wno-unused-function', '-Werror=implicit-function-declaration',
                '-isystem', os.path.join(HERE, 'include', 'posix'), '-I', os.path.join(HERE, 'include'), '-I', str(inc_gen)]
# The pass a build step belongs to: x64 (System32) or x86 (SysWOW64, for
# 32-bit programs).  The passes run side by side, so the architecture is the
# running task's (this module's ARCH attribute, which build hooks read as
# b.ARCH, is a property of the calling thread; arch() is the same in here).
_task = threading.local()
def arch():
    return getattr(_task, 'arch', 'x64')
class _Module(types.ModuleType):
    ARCH = property(lambda self: arch())
sys.modules[__name__].__class__ = _Module
def cflags():
    # x64: unwind data for every function that saves registers or takes
    # stack, as the Windows ABI requires (clang leaves it off a function
    # that calls nothing, and an exception there could not be unwound)
    extra = ['-msse2'] if arch() == 'x86' else ['-fasynchronous-unwind-tables']
    return ['--target=' + TARGETS[arch()]] + extra + COMMON_FLAGS

# Each system DLL is registered by its own userland/NAME/dll.json (see
# docs/building.md, "Adding a DLL or program"), so a new DLL is a new
# directory, not an edit to a list here:
#   deps      the DLLs it links against (built first)
#   base      x64 load address; base_x86 the 32-bit one.  Leave both out
#             and the DLL gets a free 16 MiB slot (AUTO_X64 / AUTO_X86),
#             so two changes adding DLLs never pick the same address
#   sources   directories its .c files come from (default: its own)
#   entry     "DllMain" for DLLs with an entry point
#             (and userland/NAME/NAME.rc, if there is one, is linked in)
#   tlssup    true: link lib/tlssup.c (implicit TLS)
#   x64_only  true: not built for SysWOW64
#   x86_only  true: built for SysWOW64 alone (ddraw.dll: cnc-ddraw is 32-bit code)
#   ordinals  {name: ordinal}: Windows' export ordinals, for DLLs
#             programs import from by number
#   file      the file name when it is not NAME.dll ("bthprops.cpl")
# and, when it needs more than that, userland/NAME/build.py (hooks the
# build calls with this module: cflags(b), objs(b, odir) and link(b, odir,
# objs, deps, base); see userland/secur32/build.py and msvcrt/build.py).
# Programs (userland/programs/NAME.c or .cpp) may have a NAME.json:
#   x86       true: also built for 32 bits (C:\Programs\x86)
#   system    true: installed in C:\Windows\System32 (SysWOW64)
#   libs      DLLs it links against beyond PROGRAM_LIBS
#   selftest  true: a self-test program README lists
#   msstl     true: a C++ program on the C++ standard library (msvcp140.dll,
#             Microsoft's STL headers; see userland/msvcp140/build.py)
#   gui       true: a GUI program (/subsystem:windows): the shell starts it
#             with no console window, as Windows does
#   winrt_abi true: a C++ program built against the Windows Runtime ABI
#             headers tools/winrt/abigen.py generates (windows.foundation.h,
#             windows.ui.composition.h, microsoft.ui.xaml.h ...)
#   xaml      true: a C++ program built against Microsoft's XAML sources
#             as they are compiled (third_party/microsoft-ui-xaml, WIL,
#             NovaOS's WRL) and linked with the XAML components built so
#             far (userland/windows_ui_xaml/build.py); implies msstl.
#             "parser" or "elements": built with that core library's flags;
#             "core": also linked with the core services (CCoreServices)
#             and stand-ins for the parts of the core not built yet
#   sources   more files compiled into it with its own flags (paths or
#             globs from the repository root, e.g. a vendored library's
#             under third_party/); with "include" (directories searched),
#             and for a C++ program "force_include" (headers each file
#             starts with, as Visual Studio's /FI), also from the
#             repository root
#   headers   additional repository-relative header dependencies for sources
#   cflags    for a C++ program on the standard library: more compiler
#             flags for it and its sources (e.g. a -D its tests build with)
import json
SLOT = 0x01000000
AUTO_X64 = (0x7FFD00000000, 0x7FFE00000000)
AUTO_X86 = (0x97000000, 0xF0000000)        # (cabinet.dll and msxml6.dll filled 0x97000000-0xC0000000)

def load_manifests():
    """{name: manifest} for every userland/*/dll.json, in link order (each
    DLL after the DLLs it depends on), bases filled in"""
    found = {}
    for d in sorted(os.listdir(HERE)):
        f = os.path.join(HERE, d, 'dll.json')
        if os.path.isfile(f):
            try:
                m = json.load(open(f))
            except ValueError as e:
                raise SystemExit(f'{f}: {e}')
            for k in ('base', 'base_x86'):
                if k in m:
                    m[k] = int(m[k], 16)
            hook = os.path.join(HERE, d, 'build.py')
            m['hook'] = hook if os.path.isfile(hook) else None
            found[d] = m
    for arch, key, (lo, hi) in (('x64', 'base', AUTO_X64), ('x86', 'base_x86', AUTO_X86)):
        taken = {}
        for n, m in found.items():
            if key in m:
                if m[key] in taken:
                    raise SystemExit(f'userland/{n}/dll.json: {key} {m[key]:#x} is also '
                                     f'userland/{taken[m[key]]}\'s; leave it out to get a free one')
                taken[m[key]] = n
        slot = lo
        for n in sorted(found):
            if key in found[n] or (arch == 'x64' and found[n].get('x86_only')):
                continue
            while any(b <= slot < b + SLOT or slot <= b < slot + SLOT for b in taken):
                slot += SLOT
            if slot >= hi:
                raise SystemExit(f'no free {arch} DLL slot left for {n}')
            found[n][key] = slot
            taken[slot] = n
    order, state = [], {}
    def visit(n, chain):
        if state.get(n) == 'done':
            return
        if n not in found:
            raise SystemExit(f'userland/{chain[-1]}/dll.json: no DLL "{n}" (no userland/{n}/dll.json)')
        if state.get(n) == 'busy':
            raise SystemExit('DLL dependency cycle: ' + ' -> '.join(chain + [n]))
        state[n] = 'busy'
        for dep in found[n].get('deps', []):
            visit(dep, chain + [n])
        state[n] = 'done'
        order.append(n)
    for n in sorted(found):
        visit(n, [n])
    return {n: found[n] for n in order}

def load_programs():
    """{name: NAME.json's settings} for userland/programs"""
    progs = {}
    for f in sorted(os.listdir(os.path.join(HERE, 'programs'))):
        if f.endswith('.json'):
            try:
                progs[f[:-5]] = json.load(open(os.path.join(HERE, 'programs', f)))
            except ValueError as e:
                raise SystemExit(f'userland/programs/{f}: {e}')
    return progs

def load_hook(name, path):
    import importlib.util
    spec = importlib.util.spec_from_file_location(f'nova_dll_{name.replace("-", "_")}', path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod

DLLS = load_manifests()
PROGRAMS = load_programs()
wm_program = PROGRAMS['nova-wm']
wm_source_set = 'surface_sources' if '--wm-surfaces-only' in sys.argv[1:] else 'migration_sources'
wm_program['sources'] += wm_program[wm_source_set]
if wm_source_set == 'surface_sources':
    for program in ('nova-wm', 'explorer'):
        PROGRAMS[program]['profile_cflags'] = ['-DNOVA_WM_SURFACES_ONLY']
HOOKS = {n: load_hook(n, m['hook']) for n, m in DLLS.items() if m['hook']}
XAML = load_hook('windows_ui_xaml', os.path.join(HERE, 'windows_ui_xaml', 'build.py'))
for _p in PROGRAMS.values():                  # a program on XAML's sources is on the STL
    if _p.get('xaml'):
        _p['msstl'] = True
        _p['libs'] = _p.get('libs', []) + [l for l in XAML.LIBS if l not in _p.get('libs', [])]
# the DLLs every program links against
PROGRAM_LIBS = ['msvcrt', 'kernel32', 'ntdll', 'ws2_32', 'user32', 'gdi32', 'testdll', 'vcruntime140',
                'advapi32', 'ole32', 'oleaut32', 'comctl32', 'shell32', 'msi', 'winmm']
if CHECK:                                 # CI: the manifests load (bases, dependencies), nothing is built
    print(f'userland: {len(DLLS)} DLLs, {len(PROGRAMS)} program manifests: OK')
    # and the XAML framework's IDL still reads as Microsoft's published metadata
    abigen = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'winrt', 'abigen.py')
    sys.exit(subprocess.run([sys.executable, abigen, '--check']).returncode)

SLOTS = threading.BoundedSemaphore(JOBS)      # compiler/linker processes running at once
LOG = threading.Lock()                        # a failed command's output is written in one piece

def fail(text):
    with LOG:
        sys.stderr.write(f'[{arch()}] {text}')
        sys.stderr.flush()
    sys.exit(1)

def run_command(cmd):
    with SLOTS:
        r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        fail(' '.join(cmd) + '\n' + r.stdout + r.stderr)


def atomic_write(path, data):
    """Publish generated data only after it has been written completely."""
    with tempfile.NamedTemporaryFile(dir=os.path.dirname(os.path.abspath(path)), delete=False) as f:
        try:
            f.write(data)
            f.close()
            os.replace(f.name, path)
        finally:
            remove_file(f.name)


def remove_file(path):
    try:
        os.unlink(path)
    except FileNotFoundError:
        pass


def read_state(path):
    try:
        with open(path, encoding='utf-8') as f:
            state = json.load(f)
        return state if isinstance(state, dict) else {}
    except (OSError, ValueError):
        return {}


def write_state(path, state):
    atomic_write(path, json.dumps(state, sort_keys=True).encode())


@functools.lru_cache(maxsize=32768)
def _file_digest(path, identity):
    # The stat identity only avoids rereading shared inputs in this process.
    # Persisted cache keys depend on content, not modification times.
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def file_digest(path):
    path = os.path.abspath(path)
    st = os.stat(path)
    return _file_digest(path, (st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns, st.st_ctime_ns))


def fingerprints(paths):
    try:
        return {path: file_digest(path) for path in sorted(set(paths))}
    except FileNotFoundError:
        return None


TOOL_ENV = ('PATH', 'CPATH', 'C_INCLUDE_PATH', 'CPLUS_INCLUDE_PATH', 'OBJC_INCLUDE_PATH',
            'INCLUDE', 'LIB', 'SDKROOT', 'DEVELOPER_DIR', 'TOOLCHAINS', 'CCC_OVERRIDE_OPTIONS',
            'CLANG_CONFIG_FILE', 'MACOSX_DEPLOYMENT_TARGET', 'SOURCE_DATE_EPOCH',
            'CCACHE_PATH', 'CCACHE_COMPILER', 'CCACHE_PREFIX', 'CCACHE_PREFIX_CPP')


@functools.lru_cache(maxsize=None)
def tool_identity(tool):
    exe = shutil.which(tool)
    if exe is None:
        fail(f'{tool} not found\n')
    binaries = [os.path.abspath(exe)]
    if os.path.basename(os.path.realpath(exe)) == 'ccache':
        # The Docker image puts ccache symlinks before the real compiler.
        # Hash the compiler too, even when its version string is unchanged.
        with SLOTS:
            config = subprocess.check_output([os.path.realpath(exe), '--show-config'], text=True)
        settings = dict(re.findall(r'^\([^\n]*?\) (\w+) = (.*)$', config, re.M))
        compiler = settings.get('compiler') or tool
        search = settings.get('path') or os.environ.get('PATH', os.defpath)
        for directory in search.split(os.pathsep):
            candidate = shutil.which(os.path.join(directory or '.', compiler))
            if candidate and not os.path.samefile(candidate, exe):
                binaries.append(os.path.abspath(candidate))
                break
    if sys.platform == 'darwin' and binaries[-1] in ('/usr/bin/clang', '/usr/bin/clang++'):
        with SLOTS:
            compiler = subprocess.check_output(['/usr/bin/xcrun', '--find', tool], text=True).strip()
        binaries.append(compiler)
    return [(path, os.path.realpath(path), file_digest(path)) for path in binaries]


def command_key(cmd):
    data = [1, os.getcwd(), cmd, tool_identity(cmd[0]), {k: os.environ.get(k) for k in TOOL_ENV}]
    return hashlib.sha256(json.dumps(data, sort_keys=True).encode()).hexdigest()


def link_cached(cmd, inputs, outputs):
    # LINK and _LINK_ can inject inputs unknown to this script.
    if os.environ.get('LINK') or os.environ.get('_LINK_'):
        remove_file(outputs[0] + '.build.json')
        return run_command(cmd)
    stamp = outputs[0] + '.build.json'
    key = command_key(cmd)
    before = fingerprints(inputs)
    state = read_state(stamp)
    if (before is not None and state.get('key') == key and state.get('inputs') == before
            and state.get('outputs') and state['outputs'] == fingerprints(outputs)):
        return
    remove_file(stamp)
    for path in outputs:
        remove_file(path)
    run_command(cmd)
    result = fingerprints(outputs)
    if before is not None and result is not None and fingerprints(inputs) == before:
        write_state(stamp, {'key': key, 'inputs': before, 'outputs': result})


def run(cmd):
    # Build hooks use this same entry point for COFF archives, DLLs and EXEs.
    if cmd[0] == 'lld-link' and ('/nodefaultlib' in cmd or '/lib' in cmd):
        outputs, inputs = {}, []
        options = {'dll', 'nodefaultlib', 'base', 'entry', 'noentry', 'export',
                   'safeseh', 'machine', 'lib', 'subsystem', 'stack'}
        for arg in cmd[1:]:
            option, _, value = arg.partition(':')
            name = option[1:] if option.startswith('/') else ''
            if name in ('out', 'implib', 'map'):
                outputs[name] = value
            elif name == 'def':
                inputs.append(value)
            elif name in options:
                continue
            elif not arg.startswith(('@', '-')) and os.path.isfile(arg):
                inputs.append(arg)
            else:
                break
        else:
            if 'out' in outputs:
                return link_cached(cmd, inputs, [outputs['out']] + [
                    outputs[name] for name in ('implib', 'map') if name in outputs])
        # Future options may introduce implicit inputs. Drop any earlier
        # stamp before running a command we cannot track.
        for arg in cmd[1:]:
            if arg.startswith('/out:'):
                remove_file(arg[5:] + '.build.json')
    run_command(cmd)


def depfile_inputs(path):
    """Read Clang's single Make rule (-MT supplies a fixed target)."""
    try:
        with open(path, encoding='utf-8', errors='surrogateescape') as f:
            rule = f.read().replace('\\\n', '')
        if not rule.startswith('nova-object:') or '\n' in rule.strip():
            return None
        words = re.findall(r'(?:\\[ \t#\\]|[^\s])+', rule[len('nova-object:'):])
        return [re.sub(r'\\([ \t#\\])', r'\1', word).replace('$$', '$') for word in words]
    except OSError:
        return None


def compile_object(src, obj, flags, headers=(), compiler='clang', *, pch=False):
    """Compile a translation unit or PCH and commit its dependency record."""
    depfile = obj + '.d'
    stamp = obj + '.build.json'
    flags = list(flags)
    mode = ['-Xclang', '-fno-pch-timestamp'] if pch else ['-c']
    cmd = [compiler] + flags + mode + [
        '-MD', '-MF', depfile, '-MT', 'nova-object', src, '-o', obj]
    key = command_key(cmd)
    explicit = [src, *headers] + [
        flags[i + 1] for i, flag in enumerate(flags[:-1]) if flag == '-include-pch']
    deps = depfile_inputs(depfile)
    before = fingerprints(explicit + (deps or []))
    state = read_state(stamp)
    if (deps and before is not None and state.get('key') == key and state.get('inputs') == before
            and state.get('outputs') and state['outputs'] == fingerprints([obj, depfile])):
        return
    remove_file(stamp)
    remove_file(depfile)
    remove_file(obj)
    started = time.time_ns()
    run_command(cmd)
    deps = depfile_inputs(depfile)
    result = fingerprints([obj, depfile])
    after = fingerprints(explicit + (deps or []))
    if (deps and result is not None and after is not None
            and all(os.stat(path).st_ctime_ns < started for path in after)
            and all(after[path] == digest for path, digest in (before or {}).items() if path in after)):
        write_state(stamp, {'key': key, 'inputs': after, 'outputs': result})


WINRT_ABI = threading.Lock()
def winrt_abi_flags(m):
    """-I for the Windows Runtime ABI headers (windows.ui.composition.h,
    microsoft.ui.xaml.h ...) when manifest @m says "winrt_abi": true.  The
    first caller generates them (tools/winrt/abigen.py, a few seconds; files
    whose text is unchanged keep their times)."""
    if not m.get('winrt_abi'):
        return []
    d = os.path.join(inc_gen, 'winrt-abi')
    with WINRT_ABI:
        if not getattr(winrt_abi_flags, 'done', False):
            run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'winrt', 'abigen.py'), d])
            winrt_abi_flags.done = True
    return ['-I', d]

def cc(src, obj, extra=()):
    compile_object(src, obj, cflags() + list(extra))

# Serialize independent invocations sharing OUT_DIR. Within an invocation
# the existing task graph still runs both architectures in parallel.
build_lock = open(os.path.join(out, '.build.lock'), 'a')
fcntl.flock(build_lock, fcntl.LOCK_EX)

# 1. syscall numbers from the kernel
nums = {}
for m in re.finditer(r'#define\s+SYSCALL_(Nt\w+)\s+(0x[0-9A-Fa-f]+)', open(syscall_h).read()):
    nums[m.group(1)] = m.group(2)
syscall_numbers = os.path.join(inc_gen, 'syscall_numbers.h')
syscall_text = ('/* generated from kernel/ke/syscall.h */\n#pragma once\n' +
                ''.join(f'#define SYS_{k} {v}\n' for k, v in sorted(nums.items()))).encode()
if not os.path.exists(syscall_numbers) or open(syscall_numbers, 'rb').read() != syscall_text:
    atomic_write(syscall_numbers, syscall_text)

MUSL = os.path.join(os.path.dirname(HERE), 'third_party', 'musl')

def llvm_tool(t):
    for v in [''] + [f'-{n}' for n in range(30, 13, -1)]:
        if shutil.which(t + v):
            return t + v
    raise SystemExit(f'{t} not found (install llvm)')

def musl_math_objs(odir):
    """musl's libm (third_party/musl/src/math and the C99 complex functions
    in src/complex), compiled once for the C runtime DLLs; returns
    (objects, exported names)"""
    objs, names = [], set()
    flags = ['--target=' + TARGETS[arch()], '-O2', '-ffreestanding', '-nostdlibinc', '-fno-builtin',
             '-D_GNU_SOURCE', '-w', '-I', os.path.join(MUSL, 'include'), '-I', os.path.join(MUSL, 'src', 'internal'),
             '-I', os.path.join(HERE, 'include')]
    if arch() == 'x86':
        flags.append('-msse2')
    mdir = os.path.join(odir, 'musl')
    os.makedirs(mdir, exist_ok=True)
    for sub in ('math', 'complex'):
        srcdir = os.path.join(MUSL, 'src', sub)
        for src in sorted(os.listdir(srcdir)):
            if src.endswith('.c'):
                obj = os.path.join(mdir, src[:-2] + '.obj')
                compile_object(os.path.join(srcdir, src), obj, flags)
                objs.append(obj)
    # every public function (musl's internal helpers start with "__")
    r = subprocess.run([llvm_tool('llvm-nm'), '--defined-only', '--extern-only'] + objs,
                       capture_output=True, text=True)
    for line in r.stdout.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] in 'TW':
            n = undecorate(parts[2])
            if not n.startswith('__'):
                names.add(n)
    return objs, sorted(names)

def undecorate(sym):
    """a C symbol's name as exported (x86: _name, _name@N)"""
    if arch() == 'x86':
        m = re.match(r'^_([A-Za-z_]\w*?)(@\d+)?$', sym)
        return m.group(1) if m else sym
    return sym

def hook(name, fn):
    """userland/NAME/build.py's function @fn, or None"""
    return getattr(HOOKS.get(name), fn, None)

def dll_objs(odir, name, srcdirs):
    objs = []
    extra = hook(name, 'cflags')(sys.modules[__name__]) if hook(name, 'cflags') else []
    for d in srcdirs:
        srcdir = os.path.join(HERE, d)
        for src in sorted(os.listdir(srcdir)):
            if src.endswith('.c'):
                obj = os.path.join(odir, f'{name}_{d}_{src[:-2]}.obj')
                cc(os.path.join(srcdir, src), obj, extra)
                objs.append(obj)
    return objs

def compile_many(srcs, odir, prefix, flags, headers=(), compiler='clang'):
    """Compile sources in parallel and return their object paths in order."""
    from concurrent.futures import ThreadPoolExecutor
    srcs, flags, headers = list(srcs), list(flags), tuple(headers)
    objs = [os.path.join(odir, prefix + os.path.splitext(os.path.basename(s))[0] + '.obj') for s in srcs]
    pass_arch = arch()

    def one(job):
        _task.arch = pass_arch
        compile_object(*job, flags, headers, compiler)

    with ThreadPoolExecutor(max_workers=JOBS) as ex:
        for _ in ex.map(one, zip(srcs, objs)):
            pass
    return objs


def defined_names(objs):
    r = subprocess.run([llvm_tool('llvm-nm'), '--defined-only', '--extern-only'] + objs, capture_output=True, text=True)
    return {undecorate(l.split()[-1]) for l in r.stdout.splitlines() if l.strip()}

def ordinal_exports(name, objs):
    """/export:NAME,@N for each ordinal-table name the DLL defines"""
    table = DLLS.get(name, {}).get('ordinals')
    if not table or arch() == 'x86':                # x86: in the .def (x86_def)
        return []
    defined = defined_names(objs)
    return [f'/export:{n},@{o}' for n, o in sorted(table.items(), key=lambda x: x[1]) if n in defined]

def x86_def(odir, name, objs):
    """32-bit DLLs export stdcall functions undecorated, as Windows' do:
    a .def naming each _Name@N the objects export as plain Name (and the
    ordinal-table names with their ordinals)"""
    names = []
    for o in objs:
        r = subprocess.run([llvm_tool('llvm-readobj'), '--coff-directives', o], capture_output=True, text=True)
        for m in re.finditer(r'/EXPORT:"?([^"\s,=]+)"?(?=[\s,]|$)', r.stdout, re.I):
            d = re.match(r'^_([A-Za-z_]\w*)@\d+$', m.group(1))
            if d and d.group(1) not in names:
                names.append(d.group(1))
    table = DLLS.get(name, {}).get('ordinals') or {}
    defined = defined_names(objs) if table else set()
    lines = [f'  {n} @{table[n]}' if n in table and n in defined else f'  {n}' for n in names]
    lines += [f'  {n} @{o}' for n, o in sorted(table.items(), key=lambda x: x[1]) if n in defined and n not in names]
    path = os.path.join(odir, name + '.def')
    open(path, 'w').write(f'LIBRARY {dll_file(name)}\nEXPORTS\n' + '\n'.join(lines) + '\n')
    return ['/def:' + path]

def dll_file(name):
    """the DLL's file name: NAME.dll, or its manifest's "file" (a Control
    Panel item such as bthprops.cpl is a DLL by another extension)"""
    return DLLS.get(name, {}).get('file', name + '.dll')

def image_size(dll):
    """a PE file's SizeOfImage"""
    import struct
    data = open(dll, 'rb').read(4096)
    pe = struct.unpack_from('<I', data, 0x3C)[0]
    return struct.unpack_from('<I', data, pe + 24 + 56)[0]

def link_dll(odir, name, objs, deps, base, extra=(), entry=None):
    extra = list(extra) + ordinal_exports(name, objs)
    if arch() == 'x86':
        extra += x86_def(odir, name, objs) + ['/safeseh:no', '/machine:x86']
    dll = os.path.join(odir, dll_file(name))
    entry = entry or DLLS.get(name, {}).get('entry')
    entry = [f'/entry:{entry}'] if entry else ['/noentry']
    run(['lld-link', '/dll', '/nodefaultlib', f'/base:{base:#x}'] + entry +
        [f'/out:{dll}', f'/implib:{os.path.join(odir, name + ".lib")}', f'/map:{os.path.join(odir, name + ".map")}'] +
        objs + list(extra) +
        [os.path.join(odir, d + '.lib') for d in deps])
    sysdir = 'System32' if arch() == 'x64' else 'SysWOW64'
    built.append((f'\\Windows\\{sysdir}\\{dll_file(name)}', dll))
    placed.append((base, base + image_size(dll), name))

def check_overlaps(pass_arch, spans):
    """no two DLLs of a pass (@spans: (start, end, name)) loaded over each
    other (each needs its own range: they are linked without relocation in mind)"""
    spans = sorted(spans)
    for (b0, e0, n0), (b1, e1, n1) in zip(spans, spans[1:]):
        if b1 < e0:
            raise SystemExit(f'{pass_arch}: {n0}.dll ({b0:#x}-{e0:#x}) overlaps {n1}.dll at {b1:#x}; '
                             f'move one (its dll.json base) or leave its base out')

class Collected:
    """the lists DLL build hooks append to (b.built, b.placed): while a build
    task runs, its appends go to the task's own lists (so concurrent DLLs
    cannot interleave); build_pass puts them in a fixed order afterwards"""
    def __init__(self, attr):
        self.attr, self.main = attr, []
    def cur(self):
        return getattr(_task, self.attr, self.main)
    def append(self, x): self.cur().append(x)
    def extend(self, xs): self.cur().extend(xs)
    def __iadd__(self, xs):
        self.extend(xs)
        return self
    def __getitem__(self, i): return self.cur()[i]
    def __setitem__(self, i, x): self.cur()[i] = x
    def __iter__(self): return iter(self.cur())
    def __len__(self): return len(self.cur())

def run_tasks(tasks):
    """run @tasks, {key: (keys it waits for, function)}, on JOBS threads,
    each once its dependencies are done (of the ready ones, the earliest in
    @tasks first); returns {key: result}.  The first failure stops starting
    new tasks and is raised once running ones end"""
    from concurrent.futures import ThreadPoolExecutor, wait, FIRST_COMPLETED
    results, running, error = {}, {}, None
    todo = dict(tasks)
    with ThreadPoolExecutor(max_workers=JOBS) as ex:
        while todo or running:
            if not error:       # (at most JOBS submitted: tasks that become ready later still go before the rest of todo)
                for key in [k for k, (deps, _) in todo.items() if all(d in results for d in deps)][:JOBS - len(running)]:
                    running[ex.submit(todo.pop(key)[1])] = key
            if not running:
                if todo and not error:
                    raise SystemExit('build tasks wait on each other: ' + ', '.join(sorted(todo)))
                break
            done, _ = wait(running, return_when=FIRST_COMPLETED)
            for f in done:
                key = running.pop(f)
                try:
                    results[key] = f.result()
                except BaseException as e:
                    error = error or e
    if error:
        raise error
    return results

def build_pass(arch, all_tasks):
    """add the DLLs and programs for one architecture to @all_tasks (keys
    "ARCH:name"); returns the function that, given all the tasks' results,
    records what the pass built"""
    odir = out if arch == 'x64' else os.path.join(out, 'x86')
    os.makedirs(odir, exist_ok=True)
    me = sys.modules[__name__]
    tasks = {}                      # key: (keys it waits for, function)
    # (a task's appends to built/placed are its own: see Collected)
    def task(key, deps, fn):
        def go():
            _task.arch, _task.built, _task.placed = arch, [], []
            r = fn()
            return r, _task.built, _task.placed
        tasks[key] = (deps, go)

    # startup code + implicit-TLS support (needed by DLLs and programs)
    crt0 = os.path.join(odir, 'crt0.obj')
    tlssup = os.path.join(odir, 'tlssup.obj')
    rt = os.path.join(odir, 'x86rt.obj')
    task('crt0', [], lambda: cc(os.path.join(HERE, 'crt', 'crt0.c'), crt0))
    task('tlssup', [], lambda: cc(os.path.join(HERE, 'lib', 'tlssup.c'), tlssup))
    # thread_local destructors and run-time initializers, pulled in only where used
    tlregdtr = os.path.join(odir, 'tlregdtr.lib')
    def build_tlregdtr():
        objs = [os.path.join(odir, n + '.obj') for n in ('tlregdtr', 'tlsdyn')]
        for o in objs:
            cc(os.path.join(HERE, 'lib', os.path.basename(o)[:-4] + '.c'), o)
        run(['lld-link', '/lib', f'/out:{tlregdtr}'] + objs)
    task('tlregdtr', [], build_tlregdtr)
    prelude = ['crt0', 'tlssup', 'tlregdtr']
    if arch == 'x86':                              # 64-bit division helpers the compiler calls
        task('x86rt', [], lambda: cc(os.path.join(HERE, 'lib', 'x86rt.c'), rt))
        prelude.append('x86rt')
        crt0_objs = [crt0, rt]
    else:
        crt0_objs = [crt0]

    # system DLLs (userland/*/dll.json), each after its dependencies
    def build_dll(name, m):
        base = m['base'] if arch == 'x64' else m['base_x86']
        deps = m.get('deps', [])
        objs = dll_objs(odir, name, m.get('sources', [name]))
        if hook(name, 'objs'):
            objs += hook(name, 'objs')(me, odir)
        if m.get('tlssup'):
            objs.append(tlssup)
        if arch == 'x86':
            objs.append(rt)
        rc = os.path.join(HERE, m.get('sources', [name])[0], name + '.rc')   # NAME.rc: resources (testdll's type library)
        if os.path.exists(rc):
            res = os.path.join(odir, name + '.res')
            run([build_netsurf.llvm_rc()] + (['/D', 'NOVA_X86'] if arch == 'x86' else []) + ['/FO', res, rc])
            objs.append(res)
        if hook(name, 'link'):
            hook(name, 'link')(me, odir, objs, deps, base)
        else:
            link_dll(odir, name, objs, deps, base)
    dlls = [n for n, m in DLLS.items() if not (arch == 'x86' and m.get('x64_only')) and not (arch == 'x64' and m.get('x86_only'))]
    for name in dlls:
        task('dll:' + name, prelude + ['dll:' + d for d in DLLS[name].get('deps', [])],
             lambda name=name: build_dll(name, DLLS[name]))

    # programs (userland/programs/NAME.c or .cpp, settings in NAME.json)
    progdir = os.path.join(HERE, 'programs')
    progs = []
    for src in sorted(os.listdir(progdir)):
        if not src.endswith(('.c', '.cpp')):
            continue
        name = src.rsplit('.', 1)[0]
        prog = PROGRAMS.get(name, {})
        if arch == 'x86' and not prog.get('x86'):
            continue
        progs.append((src, name, prog))
    stl_libs = ('msvcp140', 'msvcp140_1', 'msvcp140_2', 'msvcp140_atomic_wait')
    compiled, stlobjs, xamlobjs = {}, [], []  # each program's object and resources; what msstl and xaml programs link
    if any(src.endswith('.cpp') and prog.get('msstl') for src, name, prog in progs):
        task('stlprog', [], lambda: stlobjs.extend(HOOKS['msvcp140'].program_objs(me, odir)))
    if any(src.endswith('.cpp') and prog.get('xaml') for src, name, prog in progs):
        task('xamlprog', [], lambda: xamlobjs.extend(XAML.program_objs(me, odir)))
    def compile_prog(src, name, prog):
        obj = os.path.join(odir, f'prog_{name}.obj')
        objs = [obj]
        if src.endswith('.cpp') and prog.get('msstl'):  # C++ on the standard library (msvcp140)
            top = os.path.dirname(HERE)
            flags = (XAML.program_flags(me, prog) if prog.get('xaml') else HOOKS['msvcp140'].program_flags(me)) + \
                [f for d in prog.get('include', []) for f in ('-I', os.path.join(top, d))] + \
                [f for h in prog.get('force_include', []) for f in ('-include', os.path.join(top, h))] + \
                prog.get('cflags', [])
            compile_object(os.path.join(progdir, src), obj, flags, compiler='clang++')
            srcs = [f for g in prog.get('sources', [])  # (a vendored library beside it)
                    for f in sorted(glob.glob(os.path.join(top, g), recursive=True))]
            if srcs:
                objs += compile_many(srcs, odir, f'prog_{name}_', flags, compiler='clang++')
        elif src.endswith('.cpp'):                # C++ (exceptions, RTTI): vcruntime140
            flags = cflags() + winrt_abi_flags(prog) + ['-fcxx-exceptions', '-fexceptions', '-std=c++17']
            compile_object(os.path.join(progdir, src), obj, flags, compiler='clang++')
        else:                                     # C (with a vendored C library's files, if any)
            top = os.path.dirname(HERE)
            inc = [f for d in prog.get('include', []) for f in ('-I', os.path.join(top, d))] + prog.get('profile_cflags', [])
            cc(os.path.join(progdir, src), obj, inc)
            srcs = [f for g in prog.get('sources', []) for f in sorted(glob.glob(os.path.join(top, g), recursive=True))]
            if srcs:
                headers = [h for d in {os.path.dirname(f) for f in srcs} for h in glob.glob(os.path.join(d, '*.h'))]
                headers += [os.path.join(top, h) for h in prog.get('headers', [])]
                prefix = f'prog_{name}_surfaces_' if prog.get('profile_cflags') else f'prog_{name}_'
                objs += compile_many(srcs, odir, prefix, cflags() + inc, headers)
        res = []                                  # NAME.rc: resources (e.g. the icon)
        rc = os.path.join(progdir, name + '.rc')
        if os.path.exists(rc):
            res = [os.path.join(odir, f'prog_{name}.res')]
            run([build_netsurf.llvm_rc(), '/FO', res[0], rc])
        compiled[name] = objs, res
    def link_prog(src, name, prog):
        exe = os.path.join(odir, f'{name}.exe')
        objs, res = compiled[name]
        stl = ((XAML.program_link(prog, xamlobjs) if prog.get('xaml') else []) + stlobjs + [tlregdtr] + [os.path.join(odir, l + '.lib') for l in stl_libs]) \
            if src.endswith('.cpp') and prog.get('msstl') else []
        libs = PROGRAM_LIBS + [l for l in prog.get('libs', []) if l not in PROGRAM_LIBS]
        run(['lld-link', '/subsystem:' + ('windows' if prog.get('gui') else 'console'),
             '/entry:mainCRTStartup', '/nodefaultlib'] +
            (['/safeseh:no', '/machine:x86'] if arch == 'x86' else []) +
            [f'/out:{exe}'] + crt0_objs + [tlssup] + objs + stl + res + [os.path.join(odir, l + '.lib') for l in libs])
        if arch == 'x86':
            folder = '\\Windows\\SysWOW64' if prog.get('system') else '\\Programs\\x86'
        else:
            folder = '\\Windows\\System32' if prog.get('system') else '\\Programs'
        built.append((f'{folder}\\{name}.exe', exe))
    for src, name, prog in progs:
        task('cc:' + name, [], lambda a=(src, name, prog): compile_prog(*a))
        msstl = src.endswith('.cpp') and prog.get('msstl')
        libs = PROGRAM_LIBS + [l for l in prog.get('libs', []) if l not in PROGRAM_LIBS] + (list(stl_libs) if msstl else [])
        deps = ['cc:' + name] + prelude + ['dll:' + l for l in libs if 'dll:' + l in tasks] + \
               (['stlprog'] if msstl else []) + (['xamlprog'] if msstl and prog.get('xaml') else [])
        task('exe:' + name, deps, lambda a=(src, name, prog): link_prog(*a))

    for key, (deps, fn) in tasks.items():
        all_tasks[f'{arch}:{key}'] = ([f'{arch}:{d}' for d in deps], fn)

    def record(results):
        """what the pass built, in a fixed order: the DLLs in link order,
        the programs by name"""
        spans = []
        for key in [f'dll:{n}' for n in dlls] + [f'exe:{n}' for _, n, _ in progs]:
            _, b, p = results[f'{arch}:{key}']
            built.main.extend(b)
            spans.extend(p)
        check_overlaps(arch, spans)
    return record

placed = Collected('placed')      # (start, end, name) of each DLL linked by the running task
built = Collected('built')
passes = (['x64'] if PROGRAM_ONLY else ['x64'] +
          (['x86'] if os.environ.get('NOVA_NO_WOW64') != '1' else []))   # x86: 32-bit programs, the same userland
all_tasks = {}
records = [build_pass(a, all_tasks) for a in passes]

# The NetSurf browser (tools/build_netsurf.py) compiles beside the passes
# (it needs only headers); its link waits for the x64 start-up objects and
# the import libraries of the DLLs it links.
if os.environ.get('NOVA_NO_NETSURF') != '1':
    ns_out = os.path.join(out, 'netsurf')
    ns_jobs, ns_objs = build_netsurf.plan(ns_out, track_headers=False)
    def ns_compile(job):
        _task.arch = 'netsurf'
        src, obj, flags = job
        compile_object(src, obj, build_netsurf.BASE[1:] + flags)
    for i, job in enumerate(ns_jobs):
        all_tasks[f'netsurf:cc:{i}'] = ([], lambda job=job: ns_compile(job))
    def ns_link():
        _task.arch = 'netsurf'
        return build_netsurf.link(ns_out, out, ns_objs, cached_link=link_cached)
    all_tasks['netsurf:link'] = (
        [f'netsurf:cc:{i}' for i in range(len(ns_jobs))] + ['x64:crt0', 'x64:tlssup'] +
        [f'x64:dll:{n}' for n in ('msvcrt', 'kernel32', 'ntdll', 'ws2_32', 'user32', 'gdi32')], ns_link)

if PROGRAM_ONLY:
    target = f'x64:exe:{PROGRAM_ONLY}'
    if target not in all_tasks:
        raise SystemExit(f'no x64 program named {PROGRAM_ONLY!r}')
    required = set()
    def include_dependencies(key):
        if key in required:
            return
        required.add(key)
        for dependency in all_tasks[key][0]:
            include_dependencies(dependency)
    include_dependencies(target)
    results = run_tasks({key: task for key, task in all_tasks.items() if key in required})
    exe = os.path.join(out, PROGRAM_ONLY + '.exe')
    if not os.path.isfile(exe):
        raise SystemExit(f'program build did not produce {exe}')
    print(f'userland: built {PROGRAM_ONLY} only: {exe}')
    raise SystemExit(0)

results = run_tasks(all_tasks)    # (the x64 pass first: its tasks start first)
for record in records:
    record(results)

# 3a0. fonts gdi32 draws text with (C:\Windows\Fonts)
TP = os.path.join(os.path.dirname(HERE), 'third_party')
for src, dst in [('inter/Inter-Regular.ttf', 'inter.ttf'), ('inter/Inter-Bold.ttf', 'interbd.ttf'),
                 ('cascadia/CascadiaMono-Regular.ttf', 'cascadiamono.ttf'),
                 ('dejavu/DejaVuSansMono.ttf', 'dejavumono.ttf'), ('dejavu/DejaVuSansMono-Bold.ttf', 'dejavumonobd.ttf'),
                 ('noto/NotoSansArabic-Regular.ttf', 'notosansarabic.ttf'),
                 ('noto/NotoSansDevanagari-Regular.ttf', 'notosansdevanagari.ttf')]:
    built.append((f'\\Windows\\Fonts\\{dst}', os.path.join(TP, src)))

# 3a0b. ICU, as Windows 10 ships it (tools/build_icu.py builds third_party/icu):
# one icu.dll per architecture with ICU's C API under unversioned names, and
# the data both read from C:\Windows\Globalization\ICU.  .NET formats,
# compares and names cultures through it when icu.dll loads.
ICU = os.path.join(TP, 'icu')
built.append(('\\Windows\\System32\\icu.dll', os.path.join(ICU, 'x64', 'icu.dll')))
if os.environ.get('NOVA_NO_WOW64') != '1':
    built.append(('\\Windows\\SysWOW64\\icu.dll', os.path.join(ICU, 'x86', 'icu.dll')))
built.append(('\\Windows\\Globalization\\ICU\\icudt77l.dat', os.path.join(ICU, 'icudt77l.dat')))

# 3a1. the trusted roots secur32's Schannel and crypt32's chains check
# certificates against (32-bit programs read C:\Windows\System32 as
# SysWOW64): the kernel's Mozilla list (DER certificates back to back),
# then the code-signing roots Windows trusts that the list lacks
# (userland/crypt32/roots, one certificate per file: Microsoft's, which the
# Authenticode chains of Windows software end in)
roots = os.path.join(out, 'ca-bundle.der')
build_netsurf.root_bundle(roots)
CS_ROOTS = os.path.join(HERE, 'crypt32', 'roots')
with open(roots, 'ab') as f:
    for n in sorted(os.listdir(CS_ROOTS)):
        if n.endswith('.cer'):
            f.write(open(os.path.join(CS_ROOTS, n), 'rb').read())
built.append(('\\Windows\\System32\\ca-bundle.der', roots))
if os.environ.get('NOVA_NO_WOW64') != '1':
    built.append(('\\Windows\\SysWOW64\\ca-bundle.der', roots))

# 3a2. the Windows Installer packages the msitest self-test installs
# (tools/msitest/mkpkg.py writes them; their programs are copies of msitest)
msipkg = os.path.join(out, 'msitest')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'msitest', 'mkpkg.py'), msipkg,
     os.path.join(out, 'msitest.exe')])
for n in sorted(os.listdir(msipkg)):
    built.append((f'\\Tests\\Msi\\{n}', os.path.join(msipkg, n)))
# 3a2. and the app packages the appxtest self-test installs (tools/appx/mktest.py:
# a copy of appxtest run packaged, its Windows Runtime class and resources.pri;
# a signed framework package and a signed bundle that depends on it)
appxpkg = os.path.join(out, 'appxtest')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'appx', 'mktest.py'), appxpkg,
     os.path.join(out, 'appxtest.exe')])
for n in sorted(os.listdir(appxpkg)):
    if n.endswith(('.msix', '.msixbundle', '.cer')):
        built.append((f'\\Tests\\Appx\\{n}', os.path.join(appxpkg, n)))
# (and the one winui2test installs, tools/appx/mkuwptest.py: a copy of
# winui2test run as a UWP app)
if os.path.exists(os.path.join(out, 'winui2test.exe')):
    uwppkg = os.path.join(out, 'uwptest')
    run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'appx', 'mkuwptest.py'), uwppkg,
         os.path.join(out, 'winui2test.exe')])
    built.append(('\\Tests\\Appx\\XamlUwpTest.msix', os.path.join(uwppkg, 'XamlUwpTest.msix')))
# 3a2a. the driver package the drvtest self-test installs (tools/drivertest/mkdriver.py)
drvdir = os.path.join(out, 'drivertest')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'drivertest', 'mkdriver.py'), drvdir])
for n in sorted(os.listdir(drvdir)):
    built.append((f'\\Tests\\Driver\\{n}', os.path.join(drvdir, n)))
pnpdrv = os.path.join(out, 'pnpdriver')                   # (and the Plug and Play self-test's)
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'drivertest', 'mkdriver.py'), pnpdrv, '--pnp'])
for n in sorted(os.listdir(pnpdrv)):
    built.append((f'\\Tests\\PnpDriver\\{n}', os.path.join(pnpdrv, n)))
# 3a2b. the Authenticode self-test's signed files (authtest.exe), made by
# tools/authenticode/mktests.py from copies of hello.exe
authdir = os.path.join(out, 'authenticode')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'authenticode', 'mktests.py'), authdir,
     os.path.join(out, 'hello.exe'), os.path.join(out, 'x86' if 'x86' in passes else '', 'hello.exe')])
for n in sorted(os.listdir(authdir)):
    built.append((f'\\Tests\\Authenticode\\{n}', os.path.join(authdir, n)))
# 3a2c. wdmtest.sys, the Windows kernel-mode driver the wdm self-test loads
# (tools/drivertest/mksys.py: clang and lld-link /driver), test-signed,
# and its signing-policy variants (unsigned, tampered, catalog packages)
wdmdir = os.path.join(out, 'wdmtest')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'drivertest', 'mksys.py'), wdmdir])
for d, _, names in sorted(os.walk(wdmdir)):
    for n in sorted(names):
        rel = os.path.relpath(os.path.join(d, n), wdmdir).replace(os.sep, '\\')
        built.append((f'\\Tests\\Wdm\\{rel}', os.path.join(d, n)))
# 3a2d. edutest.sys and its package (INF, catalog), the Plug and Play driver
# for QEMU's edu device the edu self-test installs with pnputil (step 30.3)
edudir = os.path.join(out, 'edutest')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'drivertest', 'mksys.py'), edudir, 'edutest'])
for n in sorted(os.listdir(edudir)):
    built.append((f'\\Tests\\Edu\\{n}', os.path.join(edudir, n)))
# 3a2d. wditest.sys and its package, a WDI Wi-Fi miniport for QEMU's edu
# device the wifi self-test installs with pnputil (step 28.1)
wifidir = os.path.join(out, 'wditest')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'drivertest', 'mksys.py'), wifidir, 'wditest'])
for n in sorted(os.listdir(wifidir)):
    built.append((f'\\Tests\\Wifi\\{n}', os.path.join(wifidir, n)))
# 3a2d. wddmdod.sys and its package, the WDDM display-only driver for QEMU's
# standard VGA the wddm self-test installs with pnputil (Phase 25.3, step 1)
wddmdir = os.path.join(out, 'wddmdod')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'drivertest', 'mksys.py'), wddmdir, 'wddmdod'])
for n in sorted(os.listdir(wddmdir)):
    built.append((f'\\Tests\\Wddm\\{n}', os.path.join(wddmdir, n)))
# 3a2d. wddmtest.sys and its package, the WDDM render miniport whose "GPU"
# is software, on a root-enumerated device the wddm self-test makes and
# installs it on with pnputil (step 3 of docs/design/intel-gpu.md)
wddmtestdir = os.path.join(out, 'wddmtest')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'drivertest', 'mksys.py'), wddmtestdir, 'wddmtest'])
for n in sorted(os.listdir(wddmtestdir)):
    built.append((f'\\Tests\\WddmTest\\{n}', os.path.join(wddmtestdir, n)))
# 3a2d. btfilter.sys and its package, a lower filter on the test Bluetooth
# radio laid out as Intel's ibtusb is (Include = bth.inf, Needs =
# BthUsb.NT...), the bluetooth self-test installs with pnputil (step 28.2),
# and bth.inf, the inbox INF such packages include (bthusb is built into the
# kernel: kernel/nt/bthusb.c)
btfdir = os.path.join(out, 'btfilter')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'drivertest', 'mksys.py'), btfdir, 'btfilter'])
for n in sorted(os.listdir(btfdir)):
    built.append((f'\\Tests\\BtFilter\\{n}', os.path.join(btfdir, n)))
built.append(('\\Windows\\INF\\bth.inf', os.path.join(os.path.dirname(HERE), 'kernel', 'nt', 'bth.inf')))
# 3a2d. KMDF (step 30.4): Wdf01000.sys, the framework, built from Microsoft's
# MIT-licensed Windows-Driver-Frameworks source, and WdfLdr.sys, the loader
# that binds KMDF drivers to it (tools/kmdf/build_kmdf.py), in
# System32\drivers as on Windows, the KMDF test driver kmdftest.sys and the
# package of kmdfedu.sys, the KMDF driver for QEMU's edu device the kmdfedu
# self-test installs with pnputil
kmdfdir = os.path.join(out, 'kmdf')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'kmdf', 'build_kmdf.py'), kmdfdir])
for n in ('Wdf01000.sys', 'WdfLdr.sys'):
    built.append((f'\\Windows\\System32\\drivers\\{n}', os.path.join(kmdfdir, n)))
built.append(('\\Tests\\Kmdf\\kmdftest.sys', os.path.join(kmdfdir, 'kmdftest.sys')))
for n in ('kmdfedu.sys', 'kmdfedu.inf', 'kmdfedu.cat'):
    built.append((f'\\Tests\\KmdfEdu\\{n}', os.path.join(kmdfdir, n)))
# and the package of vhidmini.sys, Microsoft's virtual HID minidriver sample
# (vhidmini2, KMDF, MS-PL: its LICENSE.txt beside it) built unchanged, the
# vhidmini self-test installs with
# pnputil, with MsHidKmdf.inf, the inbox INF its own includes (mshidkmdf
# is built into the kernel: kernel/nt/mshidkmdf.c)
for n in ('vhidmini.sys', 'vhidmini.inf', 'wudf.cat', 'LICENSE.txt'):
    built.append((f'\\Tests\\VhidMini\\{n}', os.path.join(kmdfdir, 'vhidmini', n)))
built.append(('\\Windows\\INF\\MsHidKmdf.inf', os.path.join(os.path.dirname(HERE), 'kernel', 'nt', 'MsHidKmdf.inf')))
# 3a2e. UMDF 2 (step 30.10): Wudfx02000.dll, the user-mode framework, built
# from the same Windows-Driver-Frameworks source, the driver host
# WUDFHost.exe and the reflector WUDFRd.sys (tools/umdf/build_umdf.py), where
# Windows keeps them, and the UMDF test driver's package (umdftest.dll, INF,
# catalog) the umdf self-test installs with pnputil
umdfdir = os.path.join(out, 'umdf')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'umdf', 'build_umdf.py'), umdfdir, out])
built.append(('\\Windows\\System32\\drivers\\WUDFRd.sys', os.path.join(umdfdir, 'WUDFRd.sys')))
for n in ('Wudfx02000.dll', 'WUDFHost.exe'):
    built.append((f'\\Windows\\System32\\{n}', os.path.join(umdfdir, n)))
for n in sorted(os.listdir(os.path.join(umdfdir, 'umdftest'))):
    built.append((f'\\Tests\\Umdf\\{n}', os.path.join(umdfdir, 'umdftest', n)))
# 3a2f. MS-DOS 4.00 (Phase 31), built from Microsoft's MIT-licensed source
# with its own MASM, C compiler and LINK in DOSBox (tools/msdos/
# build_msdos.py), on the 1.44 MB boot disk ntvdm.exe boots
# (tools/msdos/mkdisk.py), and its licence: C:\Windows\System32\DOS
msdosdir = os.path.join(out, 'msdos')
msdosimg = os.path.join(out, 'MSDOS.IMG')
dos_payload = os.environ.get('NOVA_MSDOS_PAYLOAD')
if dos_payload:
    os.makedirs(msdosdir, exist_ok=True)
    shutil.copyfile(os.path.join(dos_payload, 'MSDOS.IMG'), msdosimg)
    shutil.copyfile(os.path.join(dos_payload, 'LICENSE.TXT'), os.path.join(msdosdir, 'LICENSE'))
else:
    run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'msdos', 'build_msdos.py'), msdosdir])
    run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'msdos', 'mkdisk.py'), msdosdir, msdosimg,
         '--novaos'])
built.append(('\\Windows\\System32\\DOS\\MSDOS.IMG', msdosimg))
built.append(('\\Windows\\System32\\DOS\\LICENSE.TXT', os.path.join(msdosdir, 'LICENSE')))
# bootRogue (third_party/bootrogue, BSD 2-clause), a DOS game in 510 bytes
# of 8086 code, assembled as a .COM: dostest plays it (docs/dos.md)
roguecom = os.path.join(out, 'ROGUE.COM')
run(['nasm', '-f', 'bin', '-Dcom_file=1', '-o', roguecom,
     os.path.join(os.path.dirname(HERE), 'third_party', 'bootrogue', 'rogue.asm')])
built.append(('\\Tests\\Dos\\ROGUE.COM', roguecom))
built.append(('\\Tests\\Dos\\ROGUE-LICENSE.TXT', os.path.join(os.path.dirname(HERE), 'third_party', 'bootrogue', 'LICENSE')))
# 3a3. the General MIDI soundfont winmm's synthesizer plays (generated)
sf2 = os.path.join(out, 'gm.sf2')
run([sys.executable, os.path.join(os.path.dirname(HERE), 'tools', 'make_gm_soundfont.py'), sf2])
built.append(('\\Windows\\System32\\drivers\\gm.sf2', sf2))
built.append(('\\Windows\\SysWOW64\\drivers\\gm.sf2', sf2))     # (where WOW64 redirects 32-bit programs)

# 3a4. the audio DSP's Sound Open Firmware, when tools/fetch_sof_firmware.py
# fetched it (it is not in the repository; kernel/drivers/sof.c loads it)
SOF = os.path.join(TP, 'sof-bin')
if os.path.isdir(SOF):
    built.append(('\\Windows\\Firmware\\Intel\\LICENCE.Intel', os.path.join(SOF, 'LICENCE.Intel')))
    for plat in sorted(os.listdir(os.path.join(SOF, 'sof-ipc4'))):
        built.append((f'\\Windows\\Firmware\\Intel\\sof-ipc4\\{plat}\\sof-{plat}.ri',
                      os.path.join(SOF, 'sof-ipc4', plat, f'sof-{plat}.ri')))

# 3a5. the default firmware set (tools/firmware.json: linux-firmware files for
# graphics, Wi-Fi and Bluetooth), the files tools/fetch_firmware.py fetched,
# in linux-firmware's layout under \Windows\Firmware (docs/drivers.md)
FIRMWARE = os.path.join(TP, 'firmware')
with open(os.path.join(os.path.dirname(HERE), 'tools', 'firmware.json')) as f:
    _fw = json.load(f)
for item in [x for s in _fw['sets'] for x in s['files']] + _fw['licences']:
    src = os.path.join(FIRMWARE, *item['path'].split('/'))
    if os.path.isfile(src) and os.path.getsize(src) == item['size']:
        built.append(('\\Windows\\Firmware\\' + item['path'].replace('/', '\\'), src))

# 3a. (wallpapers, icon sets and sample pictures are not embedded: they are
# files beside the kernel, userland/files -> \EFI\NOVA\Files on the boot
# volume, which kernel/fs/bootfiles.c installs on drive C:)

# The Store's offline JSON catalog; refreshed copies persist separately.
built.append(('\\Windows\\AppStore\\default-catalog.json', os.path.join(HERE, 'store', 'catalog.json')))

# 3b. the NetSurf web browser
if os.environ.get('NOVA_NO_NETSURF') != '1':
    built += results['netsurf:link']

# 3c. Mozilla's pinned, checksum-verified Firefox payload (default browser).
# Keep NetSurf available for its focused regression suite and as a fallback.
built += bundle_firefox.stage(out)

# 3d. Mesa's software OpenGL (llvmpipe, mesa-dist-win), pinned and
# checksum-verified: the OpenGL 4.5 NovaOS's opengl32.dll hands programs to
built += bundle_mesa.stage(out)

# 4. embed (.incbin: the browser alone is megabytes, too much for C arrays).
# Files of 1 MiB or more (ICU's data and DLLs, NetSurf) go in zlib-compressed
# and the kernel inflates them at boot: the kernel image stays small.
import zlib
zdir = os.path.join(out, 'z')
os.makedirs(zdir, exist_ok=True)
stored = []                     # (path, file embedded, size, compressed size or 0)
for i, (path, file) in enumerate(built):
    size = os.path.getsize(file)
    if size < (1 << 20):
        stored.append((path, file, size, 0))
        continue
    z = os.path.join(zdir, f'{i}.z')
    stamp = z + '.build.json'
    key = [file_digest(file), zlib.ZLIB_RUNTIME_VERSION, 9]
    state = read_state(stamp)
    if state.get('key') != key or not state.get('outputs') or state['outputs'] != fingerprints([z]):
        remove_file(stamp)
        with open(file, 'rb') as f:
            data = f.read()
        atomic_write(z, zlib.compress(data, 9))
        write_state(stamp, {'key': [hashlib.sha256(data).hexdigest(), *key[1:]],
                            'outputs': fingerprints([z])})
    stored.append((path, z, size, os.path.getsize(z)))
with open(gen_c + '.tmp', 'w') as f:
    f.write('/* generated by tools/build_userland.py — the Windows userland on drive C: */\n')
    f.write('#include "um/userland_files.h"\n\n')
    for symbol, name in (('g_inbox_wdfldr_sha256', 'WdfLdr.sys'),
                         ('g_inbox_wdf01000_sha256', 'Wdf01000.sys')):
        digest = bytes.fromhex(file_digest(os.path.join(kmdfdir, name)))
        values = ', '.join(f'0x{byte:02x}' for byte in digest)
        f.write(f'const unsigned char {symbol}[32] = {{ {values} }};\n')
    f.write('\n')
    for i, (path, file, size, zsize) in enumerate(stored):
        src = os.path.abspath(file).replace('\\', '\\\\').replace('"', '\\"')
        f.write(f'extern const unsigned char nova_userland_{i}[];\n')
        # (compressed ones apart: the kernel gives their pages back once
        # it has unpacked them, UmInit)
        sect = '.userland_z' if zsize else '.rodata.userland'
        f.write(f'__asm__(".section {sect},\\"a\\"\\n.balign 16\\n'
                f'.globl nova_userland_{i}\\nnova_userland_{i}:\\n.incbin \\"{src}\\"\\n.previous");\n')
    f.write('\nconst UserlandFile g_userland_files[] = {\n')
    for i, (path, file, size, zsize) in enumerate(stored):
        cpath = path.replace('\\', '\\\\')
        f.write(f'    {{ "{cpath}", nova_userland_{i}, {size}, {zsize} }},\n')
    f.write('};\n')
    f.write(f'const int g_userland_file_count = {len(built)};\n')
    # what the files are, for an installed C: on its disk: written there
    # again only when this changes (kernel/um/um.c, docs/design/disk-c.md)
    h = hashlib.sha256()
    for path, file in built:
        h.update(path.encode() + b'\0')
        with open(file, 'rb') as src:
            for chunk in iter(lambda: src.read(1 << 20), b''):
                h.update(chunk)
        h.update(b'\0')
    f.write(f'const char g_userland_digest[] = "{h.hexdigest()}";\n')
os.replace(gen_c + '.tmp', gen_c)
print(f'userland: {len(built)} files')
