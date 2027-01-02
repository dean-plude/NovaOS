#!/usr/bin/env python3
"""Run unmodified Windows programs on NovaOS and say which still work.

    tools/appcorpus.py [--img build/nova.img] [--cache DIR] [--out DIR]
                       [--only NAME,...] [--summary FILE] [--update-reference]

The programs are tests/appcorpus/*.py, one file each, run in file-name
order.  Downloads each program's official Windows x64 release into --cache (kept
between runs), unpacks it onto drive C: (C:\\Apps\\NAME) with a few sample
files, boots NovaOS once and types each program's commands into the
Terminal (tools/novarun.py's Nova class).  A command passes as a self-test
does (tools/selftest.py): it exits with code 0 and prints what is expected.
Before it, NovaOS's own screens are checked (Phase 17.6): `dir` on drives
C: and D: (an empty NTFS disk made with mkntfs, from the ntfs-3g package)
must name each drive and give its own free space, and File Explorer's This
PC must list both drives.  The windowed programs (App(gui=True)) run last,
one at a time (each takes the keyboard): SumatraPDF opens a PDF, WinMerge
compares two files, KeePassXC unlocks a password database, Firefox is
installed by the App Store from Mozilla's installer and loads a page from
an HTTPS server this script runs on the host, Notepad++ opens a file and
PuTTY makes a raw connection
to an echo server this script runs on the host (10.0.2.2 on QEMU's user
network) and types a line, which the server must receive.  A program that
prints (App(printer=True): Notepad++ and SumatraPDF, Phase 33.5) prints
its document from its own Print dialog (Ctrl+P) twice: to a network
printer (tools/ippprinter.py on the host, which the program's first test
adds) and to Microsoft Print to PDF; the page the printer got must match
tests/reference/NAME-print.png and the PDF must be the same file
(spooltest same).  Each one's
screenshot (and This PC's) must match tests/reference/NAME.png
(--update-reference writes those files from this run instead); the
screenshots are kept in --out.  When a program needs sound (App(mic=True)
hears a 523 Hz tone on the microphone, App(sound=(hz, ms)) must play that
tone for that long, App(sound=(None, ms)) any sound, such as a game's
music, for that long while it runs), NovaOS boots with a sound card on a private
PulseAudio server (as tools/selftest.py's core suite does) and what it
played is kept in --out/sound.wav and checked after the run; without
pulseaudio those programs are skipped, which is not a failure.  When a
program plays with a game pad (App(pad=KIND)), NovaOS boots with one
plugged in: tools/padpeer.py behind a QEMU usb-redir device on an xHCI
controller (as tools/selftest.py's gamepad boot has), which the
program's interaction moves through pad() (the peer's control port).

The exit status counts failed and unrun programs; skips do not fail the run.  --summary appends
a Markdown pass/fail table, one row per program (the nightly workflow,
.github/workflows/nightly.yml, posts it).
"""
import argparse, hashlib, io, json, http.server, math, os, re, shutil, socket, ssl, struct, subprocess, sys, tempfile, threading, time, zipfile, zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from novarun import Nova, ROOT, accel_args
from selftest import Test, verdict, store_verdict, PANIC, REC_HZ, smap_report
import wavcheck
from download_cache import DownloadCache

REFERENCES = os.path.join(ROOT, 'tests', 'reference')
DRIVE_LABEL = 'NOVACORPUS'
ANSI = re.compile(r'\x1b\[[0-9;]*m')
SAMPLE = 'NovaOS app corpus\na needle in a haystack\nthe end\n'
PAD_PORT = 10720                    # the game pad's peer (tools/padpeer.py); its control port is PAD_PORT + 100
ECHO_PORT = 2323                    # the echo server PuTTY connects to (on the host)
HTTPS_PORT = 8443                   # the HTTPS server Firefox loads a page from (on the host)
TRACKER_PORT = 6969                 # the BitTorrent tracker qBittorrent announces to (on the host)
BT_PORT = 6881                      # the BitTorrent peer that seeds corpus.torrent (on the host)
SSH_PORT = 2222                     # the SSH and SFTP server PuTTY and WinSCP sign in to (on the host)
POP3_PORT = 1110                    # the POP3 mailbox Thunderbird gets its mail from (on the host)
SSH_USER = SSH_PASSWORD = 'novaos'  # its one account
SSH_HOSTKEY = '@SSH_HOSTKEY@'       # in a test's command: the server's host key fingerprint (SHA256:...)
SSH_FILE = 'NovaOS SFTP test file: the transfer came through.'   # hello.txt's line on the server
IPP_PORT = 18631                    # the network printer the printing programs print to (tools/ippprinter.py)
IPP_BASE = f'http://10.0.2.2:{IPP_PORT}'
IPP_PRINTER = 'NovaOS Test Printer'  # (after Microsoft Print to PDF in the Print dialog's list)
STORE_JSON = os.path.join(ROOT, 'userland', 'store', 'catalog.json')
SEVENZIP = 'https://github.com/ip7z/7zip/releases/download/26.03/7z2603-x64.exe'   # unpacks App Store archives


class App:
    """@url's download (and @extra's), unpacked by @unpack into
    C:\\Apps\\@dir; @tests run in order.  @unpack may be a function
    (app, [downloaded files], dest) for a program its file stages itself.
    A windowed program (@gui) is started with each test's command, has its
    test's timeout to bring its window up, and its screenshot is compared
    with tests/reference/NAME.png; @interact(nova, echo) runs before the
    screenshot (typing into it) and returns why it failed, or None.  A
    windowed program's tests whose command does not start a program run in
    the Terminal after its window closed.  @online enables QEMU networking
    without a local server.  @net gives NovaOS QEMU's user
    network and starts the echo server; @https also starts the HTTPS
    server (https://10.0.2.2:8443/ in NovaOS) and sets app.ca to its CA
    certificate's file before @unpack runs.  @mic: the program hears a tone
    of REC_HZ (523 Hz) on the microphone; @sound=(hz, ms): it must play a
    tone of @hz for @ms, checked in the sound NovaOS played once the run
    ends; @sound=(None, ms): it must play some sound (music, effects) for
    @ms in all, between its first test starting and its last one ending.

    @mutable: the primary URL serves changing bytes (24-hour refresh by default).
    @store: the program's name in the App Store's catalog
    (userland/store/catalog.json), whose download @url must be.  The download is
    put in C:\\Downloads under the catalog's file name and 7-Zip in
    C:\\Programs\\7-Zip, so a test with Test(store=NAME) installs it with
    the Store's own button and no network; @unpack (a function) then gets
    the folder that becomes C:\\Programs, for settings the program reads.
    @processes: a windowed program of many processes of one executable
    (Firefox: a launcher that exits once the browser is up, child
    processes the browser ends itself), so only a crash fails it before
    the screenshot.  @runtimes: names of App Store runtimes (such as
    "Mesa 3D") whose downloads are put in C:\\Downloads the same way, for
    the program's tests to install first with Test(store=NAME).  @pad: a
    game pad of that kind (tools/padpeer.py --kind: xbox360, xboxone or
    hid) is plugged in before NovaOS boots; the interaction moves it with
    pad("buttons=0x1000 lx=32767") (padpeer's control lines).  @reference:
    False for a program whose screen differs from run to run (a game in
    play), so its interaction alone decides and its screenshot is only
    kept in --out.  @close_wait: seconds a windowed program may take to end
    after its Alt+F4 (Godot needs minutes without KVM).  @closes: how many
    Alt+F4s close it (WinSCP: its Login dialog, then its main window), or
    the keys that do, in turn (Git Extensions: a Yes/No box that Alt+F4
    leaves open takes "n"), or functions of the Nova that do (a click on a
    button no key reaches); @close_gap: seconds between them, for a next
    window that takes a while to come up.
    @printer: the program prints its document after its interaction
    (print_check); the fake IPP printer runs on the host and NovaOS gets
    the network.  @ssh: the SSH and SFTP server (SshServer) runs on the
    host and NovaOS gets the network; app.hostkey is its host key's
    fingerprint before @unpack runs, and SSH_HOSTKEY in a test's command
    becomes it.  @pop3: the POP3 mailbox (Pop3Server), with hello.eml in
    it, runs on the host and NovaOS gets the network.  @bt: the BitTorrent tracker and seeder of corpus.torrent
    (BtSeeder) run on the host and NovaOS gets the network.  @dump: the
    program whose threads a test's "did not finish" failure shows (from
    the dump of every process that Ctrl+Alt+F12 writes to the kernel log),
    when that is not the one the test starts (HandBrake's encoder runs in
    its worker).  @logs: files the program writes about a failure, such as
    a crash log (Windows paths), which a failing test prints as "its
    log"."""
    def __init__(self, name, version, url, dir, tests, unpack='zip', strip=0, extra=(),
                 gui=False, net=False, interact=None, https=False, store=None, processes=False,
                 mic=False, sound=None, runtimes=(), pad=None, mutable=False, online=False, reference=True,
                 close_wait=120, closes=1, close_gap=5, printer=False, ssh=False, bt=False, pop3=False,
                 dump=None, logs=()):
        self.name, self.version, self.url, self.dir, self.tests = name, version, url, dir, tests
        self.unpack, self.strip, self.extra = unpack, strip, list(extra)
        self.gui, self.net, self.interact = gui, net, interact
        self.https, self.store, self.ca, self.processes = https, store, None, processes
        self.mic, self.sound = mic, sound
        self.runtimes = list(runtimes)
        self.pad, self.mutable, self.online, self.reference = pad, mutable, online, reference
        self.close_wait = close_wait
        self.closes = closes
        self.close_gap = close_gap
        self.printer = printer
        self.ssh, self.hostkey = ssh, None
        self.bt = bt
        self.dump = dump
        self.logs = list(logs)
        self.pop3 = pop3


def pad(line):
    """Set the game pad's buttons and sticks (App(pad=KIND)): one of
    tools/padpeer.py's control lines, such as "buttons=0x1000 lx=32767";
    why it failed, or None"""
    try:
        with socket.create_connection(('127.0.0.1', PAD_PORT + 100), timeout=10) as s:
            s.sendall((line + '\n').encode())
            reply = s.makefile().readline().strip()
        return None if reply == 'ok' else f'the game pad answered "{reply}"'
    except OSError as e:
        return f'the game pad: {e}'


A = r'C:\Apps'


def load_apps():
    """The programs in tests/appcorpus/*.py, in file-name order.  Each file
    defines APP (an App; App, Test, A and DRIVE_LABEL are given to it) and
    DOC, its name in README's list (tools/docgen.py), and may define STORE,
    the program's App Store listing (tools/ci/build_catalog.py: a catalog
    entry, the name of the entry it is listed under, or False for a test
    that is not of a Store program).  One file per program, so changes
    adding programs add files instead of editing a shared list."""
    import glob
    apps = []
    for f in sorted(glob.glob(os.path.join(ROOT, 'tests', 'appcorpus', '*.py'))):
        ns = {'App': App, 'Test': Test, 'A': A, 'DRIVE_LABEL': DRIVE_LABEL, 'ROOT': ROOT, 'ECHO_PORT': ECHO_PORT,
              'HTTPS_PORT': HTTPS_PORT, 'IPP_BASE': IPP_BASE, 'IPP_PRINTER': IPP_PRINTER, 'pad': pad, '__file__': f,
              'SSH_PORT': SSH_PORT, 'SSH_USER': SSH_USER, 'SSH_PASSWORD': SSH_PASSWORD, 'SSH_HOSTKEY': SSH_HOSTKEY,
              'SSH_FILE': SSH_FILE, 'bt_uploaded': lambda: bt_uploaded(), 'SAMPLE': SAMPLE,
              'POP3_PORT': POP3_PORT, 'pop3_retrieved': lambda: pop3_retrieved(),
              'show_screen': lambda nova, name: show_screen(nova, name),
              'maximize': lambda nova, x=600, y=105: maximize(nova, x, y),
              'until_like_reference': lambda nova, name, timeout, least=0: until_like_reference(nova, name, timeout, least)}
        exec(compile(open(f).read(), f, 'exec'), ns)
        if not isinstance(ns.get('APP'), App):
            sys.exit(f'{f}: APP must be an App')
        ns['APP'].file = os.path.basename(f)     # tools/ci/store_badges.py matches docs/compatibility by it
        ns['APP'].listing = ns.get('STORE')       # tools/ci/build_catalog.py
        apps.append(ns['APP'])
    return apps


APPS = load_apps()


def pad_boot(kind, work):
    """tools/padpeer.py as a game pad of @kind on an xHCI controller: QEMU's
    arguments and the peer"""
    log = os.path.join(work, 'padpeer.log')
    p = subprocess.Popen([sys.executable, '-u', os.path.join(ROOT, 'tools', 'padpeer.py'), '--port', str(PAD_PORT),
                          '--kind', kind], stdout=open(log, 'w'), stderr=subprocess.STDOUT)
    for _ in range(100):
        if 'listening' in open(log).read() or p.poll() is not None:
            break
        time.sleep(0.05)
    return ['-device', 'qemu-xhci,id=padxhci', '-chardev', f'socket,id=pad,host=127.0.0.1,port={PAD_PORT}',
            '-device', 'usb-redir,id=pad,chardev=pad,bus=padxhci.0'], p


def fetch(url, cache, mutable=False, version=None):
    if not isinstance(cache, DownloadCache):
        cache = DownloadCache(cache)
    return cache.fetch(url, mutable=mutable, version=version)


def stage(app, archive, dest):
    """Unpack @archive into @dest, dropping @app.strip leading folders (or
    keeping only the folder named @app.strip)"""
    if app.unpack is None:                        # nothing to download (NovaOS's own screens)
        return
    if app.unpack == 'exe':
        os.makedirs(dest)
        shutil.copy(archive, os.path.join(dest, app.dir + '.exe'))
        return
    if app.unpack == '7z':
        subprocess.run(['7z', 'x', '-y', f'-o{dest}', archive], check=True, stdout=subprocess.DEVNULL)
        return
    with zipfile.ZipFile(archive) as z:
        for m in z.infolist():
            parts = m.filename.split('/')
            if isinstance(app.strip, str):
                if parts[0] != app.strip:
                    continue
                parts = parts[1:]
            else:
                parts = parts[app.strip:]
            if not parts or not parts[-1]:
                continue
            path = os.path.join(dest, *parts)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with z.open(m) as src, open(path, 'wb') as out:
                shutil.copyfileobj(src, out)


def catalog_entry(name):
    """(download URL, file name) of @name in the App Store's catalog"""
    with open(STORE_JSON, encoding='utf-8') as f:
        catalog = json.load(f)
    if type(catalog.get('schema_version')) is not int or catalog['schema_version'] != 1:
        raise RuntimeError('unsupported App Store catalog schema')
    entries = catalog.get('apps')
    if not isinstance(entries, list):
        raise RuntimeError('App Store catalog apps must be a list')
    matches = [entry for entry in entries if isinstance(entry, dict) and entry.get('name') == name]
    if len(matches) != 1:
        raise RuntimeError(f'the App Store must have exactly one "{name}"')
    url, file = matches[0].get('url'), matches[0].get('file')
    if (not isinstance(url, str) or not url.startswith(('https://', 'http://')) or
            not isinstance(file, str) or not file or file in ('.', '..') or
            any(c in file for c in '/\\:\"\r\n')):
        raise RuntimeError(f'invalid download fields for App Store entry "{name}"')
    return url, file


def catalog_file(app):
    """The file name the App Store saves @app.store's download as; its
    catalog entry must have @app.url as the download"""
    url, file = catalog_entry(app.store)
    if url != app.url:
        raise RuntimeError(f'the App Store has no "{app.store}" downloading {app.url}')
    return file


def failure_lines(out):
    """@out's lines for a failure's report: the scheduler's left out, and a
    line said again (a program retrying the same call) kept once, where it
    first appeared, with how many times it came, so the report's tail
    reaches back past a loop"""
    count, order = {}, []
    for l in out.splitlines():
        if l.startswith('[SCHED]'):
            continue
        if l not in count:
            order.append(l)
        count[l] = count.get(l, 0) + 1
    return [l + (f'  (x{count[l]})' if count[l] > 1 and l.strip() else '') for l in order]


PROCESS_LINE = re.compile(r'\[UM\] (?:Started |  command line: |[^\n]*? \(PID \d+\) (?:exited|crashed|terminated))')


def process_lines(out, width=1500):
    """@out's lines on the programs it started and how they ended (with
    each one's command line, cut at @width characters), for a failure's
    report: a stuck window's thread dump fills the report's tail, and the
    program that opened it (a .NET program's error report, started with
    what went wrong on its command line) would be left out"""
    return [l[:width] for l in out.splitlines() if PROCESS_LINE.search(l)]


def log_text(out, command, limit=6000):
    """What cmd's type showed of a log file in @out, without the kernel's
    lines ("[UM] ...", "[SCHED] ...") and the @command's echo; the end of it, at most @limit characters"""
    keep = [l.rstrip() for l in ANSI.sub('', out).splitlines()
            if l.strip() and not re.match(r'\s*\[[A-Z0-9]+\] ', l) and command not in l
            and not re.fullmatch(r'\s*[A-Za-z]:\\.*>\s*', l)]
    return '\n'.join(keep)[-limit:]


def log_files(nova, paths):
    """What the program's own log files (@paths, Windows paths) say, each
    under a "==== PATH" line, for a failure's report: a .NET program's crash
    log has the exception and its stack"""
    told = []
    for p in paths:
        cmd = f'cmd.exe /c type "{p}"'
        out, _ = nova.run(cmd, 60)
        text = log_text(out, cmd)
        if text:
            told.append(f'==== {p}\n{text}')
    return '\n'.join(told)


CRASH_LINE = re.compile(r'\[UM\] .+ \(PID \d+\) crashed: ')


def crash_lines(out, limit=40):
    """@out's lines on a program's crash: the kernel's line on it and the
    stack and code lines after it, for a failure's report: thread dumps
    and window lists after it fill the report's tail, and where the crash
    came from was cut off (ImageGlass's Magick.NET ended in abort() with no
    sign of its caller)"""
    lines, keep, on = out.splitlines(), [], False
    for l in lines:
        if CRASH_LINE.search(l):
            keep.append(l)
            on = True
        elif on and re.search(r'\[UM\]   (stack \+|code: )', l):
            keep.append(l)
        else:
            on = False
    return keep[-limit:]


def program_lines(out):
    """@out's lines that the programs printed (not the kernel's), for a
    failure's report: the kernel's lines fill the report's tail, and what
    the program said last (how far it got) would be cut off"""
    return [l for l in out.splitlines() if l.strip() and not l.lstrip().startswith('[')]


DUMP_HEAD = re.compile(r'\[UM\] (\S+) \(PID (\d+)\):\s*$')


def thread_dump(out, exe, limit=24000):
    """The thread dump of @exe (the program a test timed out in) from @out,
    the last one it holds, at most @limit characters: the dump of every
    process fills a report's tail, and the hung program's own threads come
    first in it, so they would be cut off.  (A .NET program with a pool of
    worker threads, as HandBrake.Worker.exe, has some forty of them, each
    with its stack: 6000 characters cut it off halfway.)"""
    lines, keep, block = out.splitlines(), None, None
    for l in lines:
        m = DUMP_HEAD.search(l)
        if m:
            block = [l] if m.group(1).lower() == exe.lower()[:31] else None
            if block is not None:
                keep = block
        elif block is not None:
            if l.startswith('[WM]') or not l.lstrip().startswith('[UM]'):
                block = None
            else:
                block.append(l)
    return '\n'.join(keep or [])[:limit]


def stage_7zip(work, sevenzip):
    """7-Zip in Programs\\7-Zip, which the Store unpacks archives with"""
    programs = os.path.join(work, 'Programs')
    if not os.path.exists(os.path.join(programs, '7-Zip')):
        subprocess.run(['7z', 'x', '-y', '-o' + os.path.join(programs, '7-Zip'), sevenzip],
                       check=True, stdout=subprocess.DEVNULL)


def stage_store(app, files, work):
    """@app's download in Downloads (C:\\Downloads) and 7-Zip in
    Programs\\7-Zip, so the Store can install it without a network"""
    downloads, programs = os.path.join(work, 'Downloads'), os.path.join(work, 'Programs')
    os.makedirs(downloads, exist_ok=True)
    shutil.copy(files[0], os.path.join(downloads, catalog_file(app)))
    stage_7zip(work, files[-1])
    if callable(app.unpack):
        app.unpack(app, files[:-1], programs)


def stage_runtimes(app, cache, work):
    """The downloads of @app.runtimes in Downloads and 7-Zip, so the Store
    can install them without a network.  A runtime NovaOS builds itself
    (VKD3D-Proton: tools/build_vkd3d_proton.py) is taken from the folder
    $CORPUS_LOCAL_DOWNLOADS when it is there, so a change to it is tested
    before the "latest" release carries it"""
    downloads = os.path.join(work, 'Downloads')
    os.makedirs(downloads, exist_ok=True)
    local = os.environ.get('CORPUS_LOCAL_DOWNLOADS')
    for name in app.runtimes:
        url, file = catalog_entry(name)
        built = os.path.join(local, file) if local else None
        shutil.copy(built if built and os.path.isfile(built) else fetch(url, cache), os.path.join(downloads, file))
    stage_7zip(work, fetch(SEVENZIP, cache))


class HttpsServer:
    """What Firefox loads: a page over HTTPS, with a certificate for
    10.0.2.2 from a test CA made for this run (openssl); .ca is the CA's
    certificate (PEM) and .requests the paths asked for"""
    PAGE = ('<!DOCTYPE html>\n<html><head><meta charset="utf-8"><title>NovaOS app corpus</title></head>\n'
            '<body style="font-family: sans-serif; background: #f4f6fb">\n'
            '<h1 style="color: #2a5db0">Hello from NovaOS</h1>\n'
            "<p>This page came over <b>HTTPS</b> from the app corpus's test server.</p>\n"
            '<ul><li>a needle in a haystack</li><li>the end</li></ul>\n</body></html>\n')

    def __init__(self, work, port=HTTPS_PORT):
        d = os.path.join(work, 'pki')
        os.makedirs(d)
        self.ca, key, csr, cert = (os.path.join(d, n) for n in ('ca.pem', 'ca.key', 'srv.csr', 'srv.pem'))
        skey, ext = os.path.join(d, 'srv.key'), os.path.join(d, 'ext')
        ssl_cmd = lambda *a: subprocess.run(['openssl', *a], check=True, stdout=subprocess.DEVNULL,
                                            stderr=subprocess.DEVNULL)
        ssl_cmd('req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-keyout', key, '-out', self.ca, '-days', '30',
                '-subj', '/CN=NovaOS app corpus test CA', '-addext', 'basicConstraints=critical,CA:TRUE',
                '-addext', 'keyUsage=critical,keyCertSign,cRLSign')
        ssl_cmd('req', '-newkey', 'rsa:2048', '-nodes', '-keyout', skey, '-out', csr, '-subj', '/CN=10.0.2.2')
        with open(ext, 'w') as f:
            f.write('subjectAltName=IP:10.0.2.2\nbasicConstraints=CA:FALSE\nextendedKeyUsage=serverAuth\n')
        ssl_cmd('x509', '-req', '-in', csr, '-CA', self.ca, '-CAkey', key, '-CAcreateserial', '-out', cert,
                '-days', '30', '-extfile', ext)
        self.requests = []
        server = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                server.requests.append(self.path)
                body = (server.PAGE if self.path == '/' else 'not found\n').encode()
                self.send_response(200 if self.path == '/' else 404)
                self.send_header('Content-Type', 'text/html; charset=utf-8')
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *a):
                pass

        self.httpd = http.server.ThreadingHTTPServer(('0.0.0.0', port), Handler)
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(cert, skey)
        self.httpd.socket = ctx.wrap_socket(self.httpd.socket, server_side=True)
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def close(self):
        self.httpd.shutdown()
        self.httpd.server_close()


def make_pdf(path, lines):
    """A one-page PDF with @lines in Helvetica (for SumatraPDF to show)"""
    text = 'BT /F1 24 Tf 72 720 Td 32 TL ' + ' '.join('(' + l.replace('\\', '\\\\').replace('(', '\\(').replace(')', '\\)') + ') Tj T*'
                                                      for l in lines) + ' ET'
    objs = ['<< /Type /Catalog /Pages 2 0 R >>',
            '<< /Type /Pages /Kids [3 0 R] /Count 1 >>',
            '<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << /F1 5 0 R >> >> >>',
            f'<< /Length {len(text)} >>\nstream\n{text}\nendstream',
            '<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>']
    out, offs = '%PDF-1.4\n', []
    for i, o in enumerate(objs):
        offs.append(len(out))
        out += f'{i + 1} 0 obj\n{o}\nendobj\n'
    xref = len(out)
    out += f'xref\n0 {len(objs) + 1}\n0000000000 65535 f \n' + ''.join(f'{o:010d} 00000 n \n' for o in offs)
    out += f'trailer\n<< /Size {len(objs) + 1} /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n'
    with open(path, 'w', newline='\n') as f:
        f.write(out)


class EchoServer:
    """What PuTTY talks to: greets each connection and echoes its lines;
    .lines collects what was received"""
    def __init__(self, port=ECHO_PORT):
        self.lines = []
        self.sock = socket.socket()
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(('0.0.0.0', port))
        self.sock.listen(5)
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            threading.Thread(target=self.serve, args=(c,), daemon=True).start()

    def serve(self, c):
        try:
            c.sendall(b'Welcome to the NovaOS echo server\r\nType a line and it comes back.\r\n')
            buf = b''
            while True:
                d = c.recv(256)
                if not d:
                    break
                buf += d
                while b'\r' in buf or b'\n' in buf:
                    i = min(x for x in (buf.find(b'\r'), buf.find(b'\n')) if x >= 0)
                    line, buf = buf[:i], buf[i + 1:].lstrip(b'\r\n')
                    self.lines.append(line.decode('latin-1'))
                    c.sendall(b'echo: ' + line + b'\r\n')
        except OSError:
            pass
        c.close()

    def close(self):
        self.sock.close()


class SshServer:
    """What PuTTY and WinSCP sign in to: an SSH server (paramiko, the
    python3-paramiko package) on SSH_PORT with one account, SSH_USER and
    SSH_PASSWORD, and a host key made for this run, whose fingerprint
    (.hostkey, "SHA256:...", as PuTTY's -hostkey and WinSCP's -hostkey take
    it) replaces SSH_HOSTKEY in the tests' commands.  A command run over
    SSH (plink's) prints "ran: COMMAND" and exits 0; a shell (PuTTY's
    window) greets and echoes its lines as the echo server does; SFTP
    serves a folder made for the run, which starts with hello.txt
    (SSH_FILE).  .commands, .lines and .files collect what came in."""
    def __init__(self, work, port=SSH_PORT):
        import base64, paramiko
        self.paramiko = paramiko
        self.key = paramiko.RSAKey.generate(2048)
        self.hostkey = 'SHA256:' + base64.b64encode(hashlib.sha256(self.key.asbytes()).digest()).decode().rstrip('=')
        self.root = os.path.join(work, 'sftp')
        os.makedirs(self.root, exist_ok=True)
        with open(os.path.join(self.root, 'hello.txt'), 'w', newline='\r\n') as f:
            f.write(SSH_FILE + '\n')
        self.commands, self.lines = [], []
        self.sock = socket.socket()
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(('0.0.0.0', port))
        self.sock.listen(5)
        threading.Thread(target=self.accept, daemon=True).start()

    @property
    def files(self):
        return sorted(os.listdir(self.root))

    def accept(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            threading.Thread(target=self.serve, args=(c,), daemon=True).start()

    def serve(self, c):
        pm, server = self.paramiko, self
        class Iface(pm.ServerInterface):
            def check_auth_password(self, user, password):
                return pm.AUTH_SUCCESSFUL if (user, password) == (SSH_USER, SSH_PASSWORD) else pm.AUTH_FAILED
            def get_allowed_auths(self, user):
                return 'password'
            def check_channel_request(self, kind, chanid):
                return pm.OPEN_SUCCEEDED if kind == 'session' else pm.OPEN_FAILED_ADMINISTRATIVELY_PROHIBITED
            def check_channel_pty_request(self, *args):
                return True
            def check_channel_window_change_request(self, *args):
                return True
            def check_channel_env_request(self, *args):
                return True
            def check_channel_exec_request(self, chan, command):
                cmd = command.decode('utf-8', 'replace')
                server.commands.append(cmd)
                def run():
                    time.sleep(0.5)         # (after the request's reply)
                    chan.sendall(f'ran: {cmd}\n'.encode())
                    chan.send_exit_status(0)
                    chan.close()
                threading.Thread(target=run, daemon=True).start()
                return True
            def check_channel_shell_request(self, chan):
                threading.Thread(target=server.shell, args=(chan,), daemon=True).start()
                return True
        t = pm.Transport(c)
        t.add_server_key(self.key)
        t.set_subsystem_handler('sftp', pm.SFTPServer, sftp_folder(pm, self.root))
        try:
            t.start_server(server=Iface())
            while t.is_active():
                time.sleep(0.5)
        except Exception:
            pass
        t.close()

    def shell(self, chan):
        try:
            chan.sendall(b'Welcome to the NovaOS SSH test server\r\nType a line and it comes back.\r\n')
            buf = b''
            while True:
                d = chan.recv(256)
                if not d:
                    break
                chan.sendall(d.replace(b'\r', b'\r\n'))      # (a terminal's own echo)
                buf += d
                while b'\r' in buf or b'\n' in buf:
                    i = min(x for x in (buf.find(b'\r'), buf.find(b'\n')) if x >= 0)
                    line, buf = buf[:i], buf[i + 1:].lstrip(b'\r\n')
                    self.lines.append(line.decode('utf-8', 'replace'))
                    chan.sendall(b'echo: ' + line + b'\r\n')
        except Exception:
            pass
        chan.close()

    def close(self):
        self.sock.close()


def sftp_folder(pm, root):
    """paramiko's SFTP server interface over the folder @root (what the
    SSH server's SFTP serves): files and folders in it, none outside"""
    class Handle(pm.SFTPHandle):
        def stat(self):
            try:
                return pm.SFTPAttributes.from_stat(os.fstat(self.readfile.fileno()))
            except OSError as e:
                return pm.SFTPServer.convert_errno(e.errno)
        def chattr(self, attr):
            return pm.SFTP_OK

    class Folder(pm.SFTPServerInterface):
        def real(self, path):
            path = os.path.normpath('/' + (path or '/').replace('\\', '/')).lstrip('/')
            return os.path.join(root, path)
        def canonicalize(self, path):
            rel = os.path.relpath(self.real(path), root)
            return '/' if rel == '.' else '/' + rel.replace(os.sep, '/')
        def list_folder(self, path):
            try:
                d = self.real(path)
                out = []
                for n in os.listdir(d):
                    a = pm.SFTPAttributes.from_stat(os.stat(os.path.join(d, n)))
                    a.filename = n
                    out.append(a)
                return out
            except OSError as e:
                return pm.SFTPServer.convert_errno(e.errno)
        def stat(self, path):
            try:
                return pm.SFTPAttributes.from_stat(os.stat(self.real(path)))
            except OSError as e:
                return pm.SFTPServer.convert_errno(e.errno)
        lstat = stat
        def open(self, path, flags, attr):
            p = self.real(path)
            try:
                fd = os.open(p, flags | getattr(os, 'O_BINARY', 0), 0o644)
            except OSError as e:
                return pm.SFTPServer.convert_errno(e.errno)
            if flags & os.O_WRONLY:
                mode = 'ab' if flags & os.O_APPEND else 'wb'
            elif flags & os.O_RDWR:
                mode = 'a+b' if flags & os.O_APPEND else 'r+b'
            else:
                mode = 'rb'
            f = os.fdopen(fd, mode)
            h = Handle(flags)
            h.filename, h.readfile, h.writefile = p, f, f
            return h
        def remove(self, path):
            return self.do(os.remove, self.real(path))
        def rename(self, old, new):
            return self.do(os.rename, self.real(old), self.real(new))
        def posix_rename(self, old, new):
            return self.do(os.replace, self.real(old), self.real(new))
        def mkdir(self, path, attr):
            return self.do(os.mkdir, self.real(path))
        def rmdir(self, path):
            return self.do(os.rmdir, self.real(path))
        def chattr(self, path, attr):
            if getattr(attr, 'st_mtime', None) is not None and os.path.exists(self.real(path)):
                return self.do(os.utime, self.real(path), (attr.st_atime or attr.st_mtime, attr.st_mtime))
            return pm.SFTP_OK
        def do(self, fn, *args):
            try:
                fn(*args)
            except OSError as e:
                return pm.SFTPServer.convert_errno(e.errno)
            return pm.SFTP_OK
    return Folder


OOXML_RELS = ('<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
              '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
              '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/'
              'officeDocument" Target="{}"/></Relationships>')


def make_docx(path, lines):
    """A Word document (.docx) with a paragraph for each of @lines (for
    LibreOffice Writer to open, edit and save)"""
    w = 'http://schemas.openxmlformats.org/wordprocessingml/2006/main'
    body = ''.join(f'<w:p><w:r><w:t>{l}</w:t></w:r></w:p>' for l in lines)
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('[Content_Types].xml',
                   '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
                   '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
                   '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
                   '<Default Extension="xml" ContentType="application/xml"/>'
                   '<Override PartName="/word/document.xml" ContentType="application/'
                   'vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/></Types>')
        z.writestr('_rels/.rels', OOXML_RELS.format('word/document.xml'))
        z.writestr('word/document.xml', f'<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
                                        f'<w:document xmlns:w="{w}"><w:body>{body}</w:body></w:document>')


def make_xlsx(path, numbers):
    """An Excel workbook (.xlsx): one sheet with @numbers down column A
    (for LibreOffice Calc to open, edit and save)"""
    s = 'http://schemas.openxmlformats.org/spreadsheetml/2006/main'
    r = 'http://schemas.openxmlformats.org/officeDocument/2006/relationships'
    rows = ''.join(f'<row r="{i}"><c r="A{i}"><v>{n}</v></c></row>' for i, n in enumerate(numbers, 1))
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('[Content_Types].xml',
                   '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
                   '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
                   '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
                   '<Default Extension="xml" ContentType="application/xml"/>'
                   '<Override PartName="/xl/workbook.xml" ContentType="application/'
                   'vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>'
                   '<Override PartName="/xl/worksheets/sheet1.xml" ContentType="application/'
                   'vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/></Types>')
        z.writestr('_rels/.rels', OOXML_RELS.format('xl/workbook.xml'))
        z.writestr('xl/workbook.xml', f'<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
                                      f'<workbook xmlns="{s}" xmlns:r="{r}"><sheets>'
                                      f'<sheet name="Sums" sheetId="1" r:id="rId1"/></sheets></workbook>')
        z.writestr('xl/_rels/workbook.xml.rels',
                   '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
                   '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
                   '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/'
                   'relationships/worksheet" Target="worksheets/sheet1.xml"/></Relationships>')
        z.writestr('xl/worksheets/sheet1.xml', f'<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
                                               f'<worksheet xmlns="{s}"><sheetData>{rows}</sheetData></worksheet>')


def bencode(v):
    """@v (bytes, str, int, list or dict) in BitTorrent's encoding"""
    if isinstance(v, int):
        return b'i%de' % v
    if isinstance(v, str):
        v = v.encode()
    if isinstance(v, bytes):
        return b'%d:%s' % (len(v), v)
    if isinstance(v, list):
        return b'l' + b''.join(map(bencode, v)) + b'e'
    return b'd' + b''.join(bencode(k) + bencode(v[k]) for k in sorted(v)) + b'e'


def torrent_info(name, data):
    """The info dictionary of a one-file torrent, @name holding @data"""
    piece = 16384
    pieces = b''.join(hashlib.sha1(data[i:i + piece]).digest() for i in range(0, len(data), piece))
    return {'name': name, 'length': len(data), 'piece length': piece, 'pieces': pieces}


def make_torrent(name, data):
    """A .torrent of one file, @name holding @data, announced to the
    corpus's tracker (BtSeeder, on the host, when a program asks for it)"""
    return bencode({'announce': f'http://10.0.2.2:{TRACKER_PORT}/announce', 'created by': 'NovaOS app corpus',
                    'creation date': 1767268800, 'info': torrent_info(name, data)})


class BtSeeder:
    """What qBittorrent downloads corpus.torrent from: an HTTP tracker on
    TRACKER_PORT whose one peer is this seeder, at 10.0.2.2:BT_PORT on
    QEMU's user network, which has the whole file (hello.txt, SAMPLE) and
    answers in plain BitTorrent (BEP 3: handshake, bitfield, unchoke, piece
    for each request; no encryption or extensions).  .announces and
    .uploaded count what came in and went out."""
    def __init__(self, data=SAMPLE.encode()):
        self.data = data
        self.info = torrent_info('hello.txt', data)
        self.hash = hashlib.sha1(bencode(self.info)).digest()
        self.announces, self.uploaded = 0, 0
        seeder = self

        class Tracker(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                seeder.announces += 1
                peer = socket.inet_aton('10.0.2.2') + struct.pack('>H', BT_PORT)
                body = bencode({'interval': 30, 'complete': 1, 'incomplete': 0, 'peers': peer})
                self.send_response(200)
                self.send_header('Content-Type', 'text/plain')
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        self.tracker = http.server.ThreadingHTTPServer(('0.0.0.0', TRACKER_PORT), Tracker)
        threading.Thread(target=self.tracker.serve_forever, daemon=True).start()
        self.sock = socket.socket()
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(('0.0.0.0', BT_PORT))
        self.sock.listen(5)
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            threading.Thread(target=self.serve, args=(c,), daemon=True).start()

    @staticmethod
    def recv(c, n):
        b = b''
        while len(b) < n:
            d = c.recv(n - len(b))
            if not d:
                raise OSError('closed')
            b += d
        return b

    def serve(self, c):
        try:
            c.settimeout(120)
            hs = self.recv(c, 68)
            if hs[:20] != b'\x13BitTorrent protocol' or hs[28:48] != self.hash:
                return
            c.sendall(b'\x13BitTorrent protocol' + bytes(8) + self.hash + b'-NV0001-' + b'corpusseeder')
            npieces = len(self.info['pieces']) // 20
            field = bytearray((npieces + 7) // 8)
            for i in range(npieces):
                field[i // 8] |= 0x80 >> (i % 8)
            c.sendall(struct.pack('>IB', 1 + len(field), 5) + bytes(field))      # bitfield
            c.sendall(struct.pack('>IB', 1, 1))                                     # unchoke
            plen = self.info['piece length']
            while True:
                n = struct.unpack('>I', self.recv(c, 4))[0]
                if not n:
                    continue                                                        # keep-alive
                msg = self.recv(c, n)
                if msg[0] == 2:                                                     # interested
                    c.sendall(struct.pack('>IB', 1, 1))
                elif msg[0] == 6 and n == 13:                                       # request
                    index, begin, length = struct.unpack('>III', msg[1:])
                    block = self.data[index * plen + begin:index * plen + begin + length]
                    c.sendall(struct.pack('>IBII', 9 + len(block), 7, index, begin) + block)
                    self.uploaded += len(block)
        except (OSError, struct.error, IndexError):
            pass
        finally:
            c.close()

    def close(self):
        self.tracker.shutdown()
        self.tracker.server_close()
        self.sock.close()


def hello_eml():
    """The corpus's e-mail message (hello.eml, and the one in the POP3
    mailbox), with CRLF line ends"""
    return ('From: NovaOS <corpus@novaos.invalid>\nTo: Dean <dean@novaos.invalid>\n'
            'Subject: Hello from the NovaOS app corpus\nDate: Thu, 01 Jan 2026 12:00:00 +0000\n'
            'Message-ID: <corpus-1@novaos.invalid>\nMIME-Version: 1.0\n'
            'Content-Type: text/plain; charset=utf-8\n\n' + SAMPLE).replace('\n', '\r\n').encode()


class Pop3Server:
    """What Thunderbird gets its mail from: a POP3 mailbox (RFC 1939) at
    10.0.2.2:POP3_PORT on QEMU's user network, signed in to as
    SSH_USER/SSH_PASSWORD (USER and PASS, in plain text), holding one
    message, hello_eml().  It is never emptied (DELE is answered and
    forgotten), so every run finds it.  .retrieved counts RETRs."""
    def __init__(self, msg=None):
        self.msg = msg or hello_eml()
        self.retrieved, self.signins = 0, 0
        self.sock = socket.socket()
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(('0.0.0.0', POP3_PORT))
        self.sock.listen(5)
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            threading.Thread(target=self.serve, args=(c,), daemon=True).start()

    def serve(self, c):
        msg = self.msg
        uid = hashlib.sha1(msg).hexdigest()
        user, ok = None, False
        try:
            c.settimeout(300)
            f = c.makefile('rb')
            c.sendall(b'+OK NovaOS app corpus POP3 ready\r\n')
            for line in f:
                words = line.decode('latin-1').strip().split(' ')
                cmd, args = words[0].upper(), words[1:]
                if cmd == 'CAPA':
                    c.sendall(b'+OK\r\nUSER\r\nUIDL\r\nTOP\r\n.\r\n')
                elif cmd == 'USER':
                    user = args[0] if args else None
                    c.sendall(b'+OK\r\n')
                elif cmd == 'PASS':
                    ok = user == SSH_USER and ' '.join(args) == SSH_PASSWORD
                    self.signins += ok
                    c.sendall(b'+OK signed in\r\n' if ok else b'-ERR wrong user name or password\r\n')
                elif cmd == 'QUIT':
                    c.sendall(b'+OK bye\r\n')
                    return
                elif not ok:
                    c.sendall(b'-ERR sign in first\r\n')
                elif cmd == 'STAT':
                    c.sendall(b'+OK 1 %d\r\n' % len(msg))
                elif cmd == 'LIST':
                    c.sendall(b'+OK 1 %d\r\n' % len(msg) if args else b'+OK 1 message\r\n1 %d\r\n.\r\n' % len(msg))
                elif cmd == 'UIDL':
                    c.sendall(b'+OK 1 %s\r\n' % uid.encode() if args else b'+OK\r\n1 %s\r\n.\r\n' % uid.encode())
                elif cmd in ('RETR', 'TOP'):
                    body = msg
                    if cmd == 'TOP':                                    # the header and @n lines of the body
                        head, _, rest = msg.partition(b'\r\n\r\n')
                        n = int(args[1]) if len(args) > 1 else 0
                        body = head + b'\r\n\r\n' + b''.join(l + b'\r\n' for l in rest.split(b'\r\n')[:n] if l)
                    else:
                        self.retrieved += 1
                    lines = [b'.' + l if l.startswith(b'.') else l for l in body.split(b'\r\n')]
                    c.sendall(b'+OK\r\n' + b'\r\n'.join(lines).rstrip(b'\r\n') + b'\r\n.\r\n')
                elif cmd in ('DELE', 'NOOP', 'RSET'):
                    c.sendall(b'+OK\r\n')
                else:
                    c.sendall(b'-ERR not supported\r\n')
        except (OSError, ValueError, IndexError):
            pass
        finally:
            c.close()

    def close(self):
        self.sock.close()


def pop3_retrieved():
    """How many times the POP3 mailbox's message was downloaded (0 when it
    is not running)"""
    return g_pop3.retrieved if g_pop3 else 0


g_pop3 = None


def bt_uploaded():
    """What the corpus's BitTorrent seeder has sent (0 when it is not running)"""
    return g_seeder.uploaded if g_seeder else 0


g_seeder = None


def make_png(path, w=320, h=240):
    """A 24-bit PNG of colour bars over a grey gradient, for image editors"""
    bars = [(255, 255, 255), (255, 255, 0), (0, 255, 255), (0, 255, 0), (255, 0, 255), (255, 0, 0), (0, 0, 255),
            (0, 0, 0)]
    rows = b''
    for y in range(h):
        row = bytearray(b'\0')
        for x in range(w):
            if y < h * 2 // 3:
                row += bytes(bars[x * len(bars) // w])
            else:
                row += bytes((x * 255 // (w - 1),) * 3)
        rows += row
    chunk = lambda kind, data: (struct.pack('>I', len(data)) + kind + data +
                                struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def make_data(d):
    """C:\\Apps\\data: text to search, a PDF, a Word document and an Excel
    workbook, an e-mail message, a .torrent, a picture, two files to compare
    and a git repository to clone"""
    os.makedirs(d)
    with open(os.path.join(d, 'hello.txt'), 'w', newline='\n') as f:
        f.write(SAMPLE)
    with open(os.path.join(d, 'hello2.txt'), 'w', newline='\n') as f:
        f.write(SAMPLE.replace('a needle', 'no needle') + 'one more line\n')
    make_pdf(os.path.join(d, 'corpus.pdf'), SAMPLE.splitlines())
    make_docx(os.path.join(d, 'letter.docx'), SAMPLE.splitlines())
    make_xlsx(os.path.join(d, 'sums.xlsx'), [40, 2])
    make_png(os.path.join(d, 'picture.png'))
    with open(os.path.join(d, 'notes.txt'), 'w', newline='\n') as f:
        f.write('more text\n')
    with open(os.path.join(d, 'hello.eml'), 'wb') as f:
        f.write(hello_eml())
    with open(os.path.join(d, 'ab.json'), 'w') as f:
        f.write('{"a": 40, "b": 2}\n')
    with open(os.path.join(d, 'corpus.torrent'), 'wb') as f:
        f.write(make_torrent('hello.txt', SAMPLE.encode()))
    work = tempfile.mkdtemp(prefix='corpus-git')
    env = dict(os.environ, GIT_AUTHOR_NAME='NovaOS', GIT_AUTHOR_EMAIL='ci@novaos.invalid',
               GIT_COMMITTER_NAME='NovaOS', GIT_COMMITTER_EMAIL='ci@novaos.invalid',
               GIT_AUTHOR_DATE='2026-01-01T00:00:00Z', GIT_COMMITTER_DATE='2026-01-01T00:00:00Z')
    git = lambda *a: subprocess.run(['git', '-C', work, *a], check=True, env=env, stdout=subprocess.DEVNULL)
    git('init', '-q', '-b', 'main')
    shutil.copy(os.path.join(d, 'hello.txt'), work)
    git('add', '.')
    git('commit', '-q', '-m', 'First commit')
    shutil.copy(os.path.join(d, 'notes.txt'), work)
    git('add', '.')
    git('commit', '-q', '-m', 'Add the corpus notes')
    subprocess.run(['git', 'clone', '-q', '--bare', work, os.path.join(d, 'src.git')], check=True)
    shutil.rmtree(work)


def make_ntfs(path, mb=128):
    """A disk with one empty NTFS partition from 1 MiB (drive D:), or None
    without mkntfs"""
    mkntfs = shutil.which('mkntfs') or ('/usr/sbin/mkntfs' if os.path.exists('/usr/sbin/mkntfs') else None)
    if not mkntfs:
        return None
    vol = path + '.vol'
    with open(vol, 'wb') as f:
        f.truncate((mb - 1) << 20)
    subprocess.run([mkntfs, '-F', '-Q', '-L', DRIVE_LABEL, '-p', '2048', '-H', '255', '-S', '63', vol],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    mbr = bytearray(512)
    mbr[446:462] = struct.pack('<B3sB3sII', 0, b'\xfe\xff\xff', 0x07, b'\xfe\xff\xff', 2048, (mb - 1) * 2048)
    mbr[510:512] = b'\x55\xaa'
    with open(path, 'wb') as out, open(vol, 'rb') as src:
        out.write(mbr)
        out.write(bytes((1 << 20) - 512))
        shutil.copyfileobj(src, out)
    os.unlink(vol)
    return path


def compare(shot, ref, size=(640, 400), level=48):
    """The share of pixels (both images scaled to @size) whose colour
    differs from the reference by more than @level in some channel"""
    from PIL import Image, ImageChops
    a = Image.open(shot).convert('RGB').resize(size, Image.BOX)
    b = Image.open(ref).convert('RGB').resize(size, Image.BOX)
    diff = ImageChops.difference(a, b).convert('L').point(lambda v: 255 if v > level else 0)
    return diff.histogram()[255] / (size[0] * size[1])


def diff_map(shot, ref, cols=32, rows=20, level=48):
    """Where a screenshot differs from its reference, for the log: the
    differing pixels' bounding box on the 1280x800 screen, or None when none
    differ, and a @cols x @rows map of the screen ('#': over a quarter of a
    cell's pixels differ, '+': some, '.': none)"""
    from PIL import Image, ImageChops
    a = Image.open(shot).convert('RGB').resize((1280, 800), Image.BOX)
    b = Image.open(ref).convert('RGB').resize((1280, 800), Image.BOX)
    diff = ImageChops.difference(a, b).convert('L').point(lambda v: 255 if v > level else 0)
    box = diff.getbbox()
    cw, ch = 1280 // cols, 800 // rows
    lines = []
    for r in range(rows):
        line = ''
        for c in range(cols):
            n = diff.crop((c * cw, r * ch, (c + 1) * cw, (r + 1) * ch)).histogram()[255]
            line += '#' if n * 4 > cw * ch else '+' if n else '.'
        lines.append(line)
    return box, lines


def reference_png(shot):
    """@shot as base64 text of the PNG that --update-reference would save
    for it, for the log: the run's artifacts are not always reachable from
    where the log is read, and a change found right can be taken from it"""
    import base64
    from PIL import Image
    buf = io.BytesIO()
    Image.open(shot).convert('RGB').resize((1280, 800), Image.BOX).save(buf, 'PNG', optimize=True)
    return base64.b64encode(buf.getvalue()).decode()


def network_required(apps):
    """Network access belongs to the selected apps, independently of fixtures."""
    return any(app.net or app.https or app.online or app.printer or app.ssh or app.bt or app.pop3 for app in apps)


def reference_desktop(nova, work):
    """Select Sunset via the desktop menu without opening a cascading window.

    References use Sunset. Normal boots retain Aurora; application screenshots
    still compare the entire screen with the existing references and tolerance.
    Fail setup if the wallpaper selection did not take effect.
    """
    from PIL import Image, ImageChops
    nova.click(1100, 100, button=2)
    nova.click(1100, 234)  # Next wallpaper: Aurora -> Sunset
    nova.move_to(1270, 790)
    time.sleep(1)
    shot = os.path.join(work, 'reference-desktop.png')
    nova.shot(shot)
    region = (1100, 40, 1150, 80)  # clear desktop, outside Terminal and icons
    with Image.open(shot) as im:
        actual = im.convert('RGB').resize((1280, 800), Image.BOX).crop(region)
    with Image.open(os.path.join(REFERENCES, 'this-pc.png')) as im:
        expected = im.convert('RGB').crop(region)
    extrema = ImageChops.difference(actual, expected).getextrema()
    if max(high for low, high in extrema) > 12:
        raise RuntimeError('reference desktop setup failed: Sunset wallpaper did not match')


def selected_apps(apps, only):
    if only is None:
        selected = list(apps)
    else:
        names = only.split(',')
        if not names or any(not n for n in names) or len(names) != len(set(names)):
            raise ValueError('invalid or duplicate corpus selection')
        selected = [app for app in apps if app.name in names]
        missing = set(names) - {app.name for app in selected}
        if missing:
            raise ValueError('unknown corpus programs: ' + ', '.join(sorted(missing)))
    if not selected:
        raise ValueError('corpus selection must not be empty')
    return selected


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--img', default=os.path.join(ROOT, 'build', 'nova.img'))
    ap.add_argument('--cache', default=os.path.join(ROOT, 'build', 'appcorpus-cache'))
    ap.add_argument('--out', default='appcorpus-out')
    ap.add_argument('--only')
    ap.add_argument('--mutable-max-age', type=float, default=86400,
                    help='mutable download lifetime in seconds (default: 24 hours; 0: refresh each run)')
    ap.add_argument('--download-lock', help='replay hashes from a previous downloads.json; reject changed/missing inputs')
    ap.add_argument('--summary')
    ap.add_argument('--update-reference', action='store_true')
    ap.add_argument('--max-diff', type=float, default=0.03, help='share of differing pixels allowed')
    a = ap.parse_args()

    try:
        apps = selected_apps(APPS, a.only)
    except ValueError as e:
        ap.error(str(e))
    os.makedirs(a.out, exist_ok=True)
    a.cache = DownloadCache(a.cache, a.mutable_max_age, a.download_lock,
                            os.path.join(a.out, 'downloads.json'))
    work = tempfile.mkdtemp(prefix='appcorpus')
    apps_dir = os.path.join(work, 'Apps')
    results = {}                    # app name -> (why it failed or None, seconds, [(test, why)])
    staged = []
    https = HttpsServer(work) if any(x.https for x in apps) else None
    try:
        ssh = SshServer(work) if any(x.ssh for x in apps) else None
    except ImportError:             # (python3-paramiko)
        ssh = None
    for app in apps:
        app.ca = https and https.ca
        if app.ssh and not ssh:
            results[app.name] = (SKIPPED + ': python3-paramiko is not installed', 0, [])
            print(f'SKIP  {app.name:10s} {results[app.name][0]}', flush=True)
            continue
        if app.ssh:
            app.hostkey = ssh.hostkey
            for t in app.tests:
                t.cmd, t.line = t.cmd.replace(SSH_HOSTKEY, ssh.hostkey), t.line.replace(SSH_HOSTKEY, ssh.hostkey)
        try:
            if app.runtimes:
                stage_runtimes(app, a.cache, work)
            if app.store:
                stage_store(app, [fetch(u, a.cache, mutable=app.mutable if u == app.url else False,
                                                   version=app.version if u == app.url else None) for u in [app.url] + app.extra + [SEVENZIP]], work)
            elif callable(app.unpack):
                app.unpack(app, [fetch(u, a.cache, mutable=app.mutable if u == app.url else False,
                                                   version=app.version if u == app.url else None) for u in [app.url] + app.extra],
                           os.path.join(apps_dir, app.dir))
            else:
                stage(app, fetch(app.url, a.cache, app.mutable, app.version), os.path.join(apps_dir, app.dir))
            staged.append(app)
        except Exception as e:
            results[app.name] = (f'download or unpack failed: {e}', 0, [])
            print(f'FAIL  {app.name:10s} {results[app.name][0]}', flush=True)
    make_data(os.path.join(apps_dir, 'data'))

    ntfs = make_ntfs(os.path.join(work, 'ntfs.img')) if any(x.name == 'NovaOS' for x in staged) else None
    echo = EchoServer() if any(x.net for x in staged) else None
    global g_seeder, g_pop3
    g_seeder = BtSeeder() if any(x.bt for x in staged) else None
    g_pop3 = Pop3Server() if any(x.pop3 for x in staged) else None
    ipp = subprocess.Popen([sys.executable, '-u', os.path.join(ROOT, 'tools', 'ippprinter.py'), '--port', str(IPP_PORT)],
                           stdout=open(os.path.join(a.out, 'ippprinter.log'), 'w'), stderr=subprocess.STDOUT) \
        if any(x.printer for x in staged) else None
    rec = wav = None
    if any(x.mic or x.sound for x in staged):
        if shutil.which('pulseaudio'):
            rec = make_tone(os.path.join(work, 'mic.wav'))
            wav = os.path.join(a.out, 'sound.wav')
        else:
            for app in [x for x in staged if x.mic or x.sound]:
                results[app.name] = (SKIPPED + ': pulseaudio is not installed', 0, [])
                print(f'SKIP  {app.name:10s} {results[app.name][0]}', flush=True)
            staged = [x for x in staged if not (x.mic or x.sound)]
    puts = [(apps_dir, A)] + [(os.path.join(work, d), 'C:\\' + d) for d in ('Downloads', 'Programs')
                              if os.path.isdir(os.path.join(work, d))]
    pads = sorted({x.pad for x in staged if x.pad})
    extra, padpeer = (pad_boot(pads[0], work) if pads else ([], None))
    if ntfs:
        extra += ['-drive', f'format=raw,file={ntfs}']
    t_boot = time.time()
    try:
        # Drive C: gets about 2.3 GB of programs before the first one starts,
        # and Roblox, Steam and WebView2 install about 2.7 GB more.  C: is the
        # data disk's NTFS volume, as on an installed system (a FAT one would
        # be reported as FAT32, and Audacity refuses its temporary files
        # there), so files are in memory only while open
        nova = Nova(a.img, os.path.join(work, 'boot'), puts, mem=6144, data_mb=12288, data_fs='ntfs',
                    extra_args=extra, serial_path=os.path.join(a.out, 'serial-raw.log'),
                    net=network_required(staged), rec=rec, wav=wav)
    except RuntimeError as e:
        print(e)
        if padpeer:
            padpeer.kill()
        for app in staged:
            results[app.name] = (NOT_RUN + ': NovaOS did not boot', 0, [])
        report(a, apps, results)
        return len(apps)
    print(f'booted in {time.time() - t_boot:.0f} s', flush=True)
    log = nova.boot_log
    stopped = None
    try:
        if any(app.gui or app.name == 'NovaOS' for app in staged):
            try:
                reference_desktop(nova, a.out)
            except RuntimeError as e:
                stopped = str(e)
                print(f'FAIL  {stopped}', flush=True)
        for app in staged:
            if stopped:
                results[app.name] = (NOT_RUN + ': ' + stopped, 0, [])
                continue
            t0, steps, why = time.time(), [], None
            for t in app.tests:
                ts = time.time()
                if t.store:
                    out, _ = nova.run(t.cmd, 30)
                    w, out = store_verdict(nova, t, out)
                elif app.gui and t.cmd.startswith('start '):
                    if app.store:                # the App Store's window, opened behind the Terminal by
                        log += nova.run('store close', 15)[0]    # "store install", stays out of the screenshot
                    out, w = gui(nova, t, a, app, echo, close=app is not staged[-1] or len(app.tests) > 1)
                elif app.name == 'NovaOS':
                    out, w = screen(nova, t, a, ntfs)
                else:
                    out, ok = nova.run(t.line, t.timeout, acts=t.acts)   # (t.line: 'sudo ' + t.cmd for Test(elevated=True))
                    out = ANSI.sub('', out)          # rg and fd colour their output in a console
                    exe = re.split(r'[\\/]', t.cmd.split()[0])[-1]
                    w = verdict(t, out, ok, exe)
                    if t.settle and not w:           # (a server it opened gets ready; what it logs is kept)
                        time.sleep(t.settle)
                        out += nova.sr.read_new()
                if app.name == 'WebView2':
                    version = re.search(r'wv2host: runtime ([0-9]+(?:\.[0-9]+)+)', out)
                    if version:
                        a.cache.observe_version(app.url, version.group(1), 'wv2host runtime discovery')
                elif app.name == 'Roblox':
                    version = re.search(r'Versions\\(version-[0-9a-f]+)\\RobloxPlayerBeta\.exe', out)
                    if version:
                        a.cache.observe_version(app.url, version.group(1), 'installer output directory')

                if PANIC.search(out):
                    w = stopped = 'kernel panic'
                log += out
                steps.append((t.name, w))
                print(f'  {"ok  " if not w else "FAIL"}  {t.name:14s} {time.time() - ts:6.1f} s  {w or ""}', flush=True)
                if w:
                    started = process_lines(out)
                    if started:
                        print('    programs:\n      ' + '\n      '.join(started)[-8000:])
                    dump = thread_dump(out, getattr(app, 'dump', None) or re.split(r'[\\/]', t.cmd.split()[0])[-1]) \
                        if w.startswith('did not finish') and t.cmd.split() else ''
                    if dump:
                        print('    its threads:\n      ' + dump.replace('\n', '\n      '))
                    crash = crash_lines(out)
                    if crash:
                        print('    its crash:\n      ' + '\n      '.join(crash))
                    said = program_lines(out)
                    if said:
                        print('    its output:\n      ' + '\n      '.join(said)[-4000:])
                    told = log_files(nova, getattr(app, 'logs', ())) if not stopped and nova.q.poll() is None else ''
                    if told:
                        print('    its log:\n      ' + told.replace('\n', '\n      '))
                    print('    ' + '\n    '.join(failure_lines(out))[-6000:])
                    why = why or f'{t.name}: {w}'
                    break
            if app.store and not stopped:    # the App Store window stays out of the next screenshots
                log += nova.run('store close', 15)[0]
            results[app.name] = (why, time.time() - t0, steps)
            app.window = (t0 - t_boot, time.time() - t_boot)    # (where its sound is in the recording)
            print(f'{"PASS" if not why else "FAIL"}  {app.name:10s} {time.time() - t0:6.1f} s', flush=True)
            if not stopped and nova.q.poll() is None:  # drive C: lives in memory: what each program's files leave taken
                out, _ = nova.run('mem', 15)
                log += out
                if PANIC.search(out):
                    stopped = 'kernel panic during memory diagnostics'
                    why = why or stopped
                    results[app.name] = (why, time.time() - t0, steps + [('memory diagnostics', stopped)])
                for m in re.finditer(r'(Physical memory: .*?MB free|Drive C: \d+ files.*?taking \d+ MB|The rest is read .*?MB\))', out):
                    print(f'      {m.group(1)}', flush=True)
            if nova.q.poll() is not None and not stopped:
                stopped = 'NovaOS stopped'
    finally:
        nova.close()
        if echo:
            echo.close()
        if ssh:
            ssh.close()
        if g_seeder:
            g_seeder.close()
        if g_pop3:
            g_pop3.close()
        if https:
            https.close()
        if ipp:
            ipp.kill()
        if padpeer:
            padpeer.kill()
        log += nova.sr.read_new()
        with open(os.path.join(a.out, 'serial.log'), 'w') as f:
            f.write(log)
        smap_report(log)
        shutil.rmtree(work, ignore_errors=True)
    for app in staged:                              # the sound NovaOS played, now that the file is complete
        why, secs, steps = results[app.name]
        if app.sound and not why:
            hz, ms = app.sound
            if hz is None:
                heard = wavcheck.sounding_ms(wav, *app.window) if os.path.exists(wav) else 0
                print(f'  {app.name} played {heard:.0f} ms of sound', flush=True)
                if heard < ms:
                    results[app.name] = (f'it played {heard:.0f} ms of sound, not {ms} ms', secs,
                                         steps + [('sound', 'too little')])
                    print(f'FAIL  {app.name:10s} {results[app.name][0]}', flush=True)
                else:
                    results[app.name] = (why, secs, steps + [('sound', None)])
            elif not os.path.exists(wav) or not wavcheck.has_tone(wav, hz, ms):
                heard = [seg for seg in wavcheck.segments(wav) if app.window[0] <= seg[0] < app.window[1]] \
                    if os.path.exists(wav) else []                  # (what it did play, to say why)
                results[app.name] = (f'no {hz} Hz tone of {ms} ms in the sound NovaOS played (heard: ' +
                                     (', '.join(f'{seg[1]:.0f} ms at ~{seg[3]:.0f} Hz' for seg in heard[:6]) or 'nothing') +
                                     ')', secs, steps + [('sound', 'no tone')])
                print(f'FAIL  {app.name:10s} {results[app.name][0]}', flush=True)
            else:
                results[app.name] = (why, secs, steps + [('sound', None)])
    report(a, apps, results)
    return sum(result_status(r[0]) in ('failed', 'not run') for r in results.values())


SKIPPED = 'skipped'
NOT_RUN = 'not run'


def result_status(why):
    if not why:
        return 'passed'
    if why.startswith(SKIPPED + ':'):
        return 'skipped'
    if why.startswith(NOT_RUN + ':'):
        return 'not run'
    return 'failed'



def make_tone(path):
    """A 10 s WAV of the microphone's tone (REC_HZ), as tools/selftest.py makes"""
    import wave
    with wave.open(path, 'wb') as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(48000)
        w.writeframes(b''.join(struct.pack('<hh', v, v) for v in
                               (int(12000 * math.sin(2 * math.pi * REC_HZ * i / 48000)) for i in range(48000 * 10))))
    return path


def gui(nova, t, a, app, echo, close):
    """Start a windowed program (t.timeout seconds for its window to come
    up, or it dies), run its interaction (PuTTY types a line the echo
    server must receive); t.expect's patterns must be in what the run
    logged, up to its programs' end.  The screenshot must match the reference; @close
    closes the window after it (Alt+F4) so the next program gets the
    keyboard.  Either way the next program starts only once every process
    this one started has ended (settle)."""
    out, ok = nova.run(t.cmd, 30)
    exe = re.escape(re.search(r'([^\\/" ]+\.exe)', t.cmd, re.I).group(1))   # paths may be quoted
    m = None
    for _ in range(t.timeout):
        time.sleep(1)
        out += nova.sr.read_new()
        ends = 'crashed' if app.processes else '(exited|crashed|terminated)'
        m = re.search(rf'\[UM\] {exe} \(PID \d+\) {ends}[^\n]*', out, re.I)
        if m:
            break
    if m:
        out, _ = settle(nova, out)
        return out, m.group(0).split(') ', 1)[1]
    w = app.interact(nova, echo) if app.interact else None
    if getattr(app, 'printer', False) and not w:
        w = print_check(nova, a, app.name.lower())
    time.sleep(3)
    if getattr(app, 'reference', True):        # (tests stand in a bare namespace for the App)
        visual = check_shot(nova, a, app.name.lower() + '.png')
    else:
        nova.shot(os.path.join(a.out, app.name.lower() + '.png'))
        visual = None
    w = w or visual  # retain the semantic failure while always keeping a capture
    if close:
        closes = getattr(app, 'closes', 1)
        shots = []                                  # (the screen before each key, for the log if it hangs)
        for k, key in enumerate(['alt-f4'] * closes if isinstance(closes, int) else closes):
            if k:
                time.sleep(getattr(app, 'close_gap', 5))   # (the next window takes the focus)
                shots.append(os.path.join(a.out, f'{app.name.lower()}-before-{k + 1}.png'))
                nova.shot(shots[-1])
            if callable(key):
                key(nova)                           # (a click, where no key answers: WordCraft's Don't Save)
            else:
                nova.keys(key)
        stuck = os.path.join(a.out, f'{app.name.lower()}-stuck.png')
        out, why = settle(nova, out, getattr(app, 'close_wait', 120), stuck)
        if why and os.path.exists(stuck):           # (which window the keys did not close, and the ones before)
            for shot in shots + [stuck]:
                print_shot(shot, os.path.basename(shot))
        w = w or why
    for e in getattr(t, 'expect', ()):             # (what the program logged while it ran, such as a helper it started)
        if not w and not re.search(e, out):
            w = f'missing "{e}"'
    return out, w


def ipp_received(what):
    """What the fake IPP printer's /ipp/print last got (print.bin,
    print.txt), or b''"""
    import urllib.request
    try:
        with urllib.request.urlopen(f'http://127.0.0.1:{IPP_PORT}/received/{what}', timeout=10) as r:
            return r.read()
    except OSError:
        return b''


def pdf_page(pdf):
    """The first page of a PDF NovaOS's printer DC wrote (one RGB image
    per page, Flate; userland/gdi32/print.c) as a PIL image, or None"""
    from PIL import Image
    m = re.search(rb'/Width (\d+) /Height (\d+) /ColorSpace /DeviceRGB /BitsPerComponent 8 '
                  rb'/Filter /FlateDecode /Length (\d+) >>\nstream\n', pdf)
    if not m:
        return None
    w, h, n = (int(x) for x in m.groups())
    try:
        rgb = zlib.decompress(pdf[m.end():m.end() + n])
    except zlib.error:
        return None
    return Image.frombytes('RGB', (w, h), rgb) if len(rgb) == w * h * 3 else None


def print_check(nova, a, name, wait=240):
    """Print the program's document from its Print dialog (Ctrl+P), as
    someone would: first to the network printer (the last in the dialog's
    list; the fake IPP printer must get a PDF whose page matches
    tests/reference/@name-print.png), then to Microsoft Print to PDF (the
    first), saved as C:\\Temp\\@name.pdf from its Save As box (the program's
    next test compares the two).  Why it failed, or None"""
    before = ipp_received('print.txt')
    nova.keys('ctrl-p')
    time.sleep(8)                                   # (the dialog lists the printers)
    nova.shot(os.path.join(a.out, name + '-print-dialog.png'))
    nova.keys('alt-n end ret')
    end, txt = time.time() + wait, b''
    while time.time() < end:
        time.sleep(2)
        txt = ipp_received('print.txt')
        if txt and txt != before:
            break
    else:
        return 'the network printer got nothing from the Print dialog'
    print('    the printer got: ' + txt.decode(errors='replace').replace('\n', '; '), flush=True)
    pdf = ipp_received('print.bin')
    page = pdf_page(pdf) if b'document-format=application/pdf' in txt else None
    if page is None:
        return 'the network printer did not get a PDF page'
    shot, ref = os.path.join(a.out, name + '-print.png'), os.path.join(REFERENCES, name + '-print.png')
    from PIL import Image
    page.resize((850, 1100), Image.BOX).save(shot, optimize=True)
    if a.update_reference:
        shutil.copyfile(shot, ref)
    elif not os.path.exists(ref):
        return f'no reference page {name}-print.png (run with --update-reference)'
    else:
        d = compare(shot, ref, size=(425, 550))
        print(f'  {name}-print.png differs from the reference in {d:.1%} of pixels', flush=True)
        if d > a.max_diff:
            return f'the printed page differs from the reference in {d:.1%} of pixels'
    time.sleep(5)                                   # (the program is done with its print job)
    nova.keys('ctrl-p')
    time.sleep(8)
    nova.keys('alt-n home ret')
    time.sleep(10)                                  # (Save Print Output As)
    nova.shot(os.path.join(a.out, name + '-print-save.png'))
    nova.keys('ctrl-a')
    nova.qmp.type(f'C:\\Temp\\{name}.pdf\n')
    time.sleep(20)                                  # (the page is drawn and spooled)
    return None


def settle(nova, out, wait=120, stuck=None):
    """Wait (up to @wait seconds) for every process started in @out to end,
    stop any still running (taskkill) and check the Terminal has the
    keyboard again.  Keys typed while a closing program still has the
    focus (Firefox takes a while to shut down its processes) never reach
    the Terminal, and the next program's Alt+F4 would close the Terminal
    instead.  A program that keeps the focus (VLC failing to open its file
    raises an error box that Alt+F4 closes and its --loop opens again; VLC
    hanging as it exits) would take every later program's keys too, so
    when the Terminal does not answer a second one is opened from Start
    (reopen_terminal) to stop it, then closed (`exit`) so the first one
    has the keyboard again and later screenshots show the usual desktop.
    A program that keeps opening windows (VLC's error box, again on every
    pass of --loop) can still take the new Terminal's keys: three tries.
    @stuck: where to keep a screenshot of the screen when a program is
    still running at the end of the wait (before it is stopped).
    Returns (the log, why the Terminal was not usable or None)."""
    started = set(re.findall(r'\[UM\] Started [^\n]*? \(PID (\d+)\)', out))
    end = time.time() + wait
    while True:
        ended = set(re.findall(r'\[UM\] [^\n]*? \(PID (\d+)\) (?:exited|crashed|terminated)', out))
        if started <= ended or time.time() > end:
            break
        time.sleep(1)
        out += nova.sr.read_new()
    why, second = None, False
    if started - ended:
        if stuck:
            try:
                nova.shot(stuck)
            except RuntimeError:
                pass
        o, ok = nova.run('echo ready', 15)
        out += o
        if not ok:
            why = 'the Terminal did not get the keyboard back after the program ended'
            for _ in range(3):                      # (a window the program opens meanwhile takes the keys)
                out += reopen_terminal(nova)
                o, ok = nova.run('echo ready', 10)
                out += o
                if ok:
                    break
            second = ok                             # (only that one is closed again)
    for pid in sorted(started - ended, key=int):
        o, _ = nova.run(f'taskkill /F /PID {pid}', 15)
        out += o
        if 'Access is denied' in o:                 # (an administrator's)
            out += nova.run(f'sudo taskkill /F /PID {pid}', 30)[0]
    if second:
        time.sleep(3)                               # (the stopped program's windows go)
        nova.qmp.type('exit\n')
        time.sleep(2)
    o, ok = nova.run('echo ready', 15)
    out += o
    if not ok:
        why = 'the Terminal did not get the keyboard back after the program ended'
        out += reopen_terminal(nova)
        out += nova.run('echo ready', 15)[0]
    return out, why


def reopen_terminal(nova):
    """A new Terminal window from Start (the Windows key, then "terminal");
    the Windows key reaches Start whichever window has the focus.  Copying
    to the serial port is one switch for every Terminal (Nova.start turned
    it on), said again here so the new one reports [TERM-DONE]"""
    nova.keys('esc')
    nova.qmp.key('meta_l')
    time.sleep(1)
    nova.qmp.type('terminal\n')
    time.sleep(3)
    nova.wait_open('novaterminal.exe', '[TERMINAL] Open', 20)
    out = nova.sr.read_new()
    nova.qmp.type('serial on\n')
    more, _ = nova.sr.wait('[TERM-DONE]', 30)
    return out + more.replace('\n[TERM-DONE]\n', '')



def check_shot(nova, a, name):
    """Screenshot @name into --out; why it differs from its reference, or None"""
    shot, ref = os.path.join(a.out, name), os.path.join(REFERENCES, name)
    nova.shot(shot)
    time.sleep(1)
    if a.update_reference:
        os.makedirs(REFERENCES, exist_ok=True)
        from PIL import Image
        Image.open(shot).convert('RGB').resize((1280, 800), Image.BOX).save(ref, optimize=True)
        return None
    if not os.path.exists(ref):                     # (a new program: its first run gives the reference)
        print_shot(shot, name)
        return 'no reference screenshot (run with --update-reference)'
    d = compare(shot, ref)
    print(f'  {name} differs from the reference in {d:.1%} of pixels', flush=True)
    if d > a.max_diff:                              # (where, so the log alone can tell what changed)
        box, lines = diff_map(shot, ref)
        print(f'    differing area (x0, y0, x1, y1 of 1280x800): {box}', flush=True)
        for line in lines:
            print('    ' + line, flush=True)
        print_shot(shot, name)
    elif d >= 0.001:                                # (passing, but changed: the log carries the new
        print_shot(shot, name)                      #  screenshot, so its reference can be refreshed)
    return None if d <= a.max_diff else f'screenshot differs from the reference in {d:.1%} of pixels'


def until_like_reference(nova, name, timeout, least=0, step=15, close=0.005):
    """Wait, at least @least seconds and at most @timeout, until the screen
    looks like tests/reference/@name (within @close of its pixels), as a
    user waits for a job to finish rather than for a fixed time; the
    seconds waited.  With no reference yet, the whole @timeout"""
    import tempfile
    ref = os.path.join(REFERENCES, name)
    start = time.time()
    if not os.path.exists(ref):
        time.sleep(timeout)
        return timeout
    time.sleep(least)
    with tempfile.TemporaryDirectory() as work:
        shot = os.path.join(work, name)
        while time.time() - start < timeout:
            nova.shot(shot)
            time.sleep(1)
            if compare(shot, ref) <= close:
                break
            time.sleep(step)
    return round(time.time() - start)


def maximize(nova, x=600, y=105):
    """Maximize the window whose title bar is at (@x, @y) with a double
    click there, as a user would; then a moment for it to redraw.  A
    program that starts beside the Terminal (wider than the screen, it is
    held to about its size, but its left edge stays where it started) then
    covers it, so its screenshot no longer shows the Terminal's text"""
    nova.move_to(x, y)
    for _ in range(2):
        nova.hmp('mouse_button 1')
        time.sleep(0.05)
        nova.hmp('mouse_button 0')
        time.sleep(0.1)
    time.sleep(30)


def show_screen(nova, name):
    """A screenshot now, into the log (print_shot), for an interaction
    to show a step that may not get as far as the test's own screenshot"""
    path = os.path.join(tempfile.mkdtemp(prefix='corpus-shot'), name)
    nova.shot(path)
    print_shot(path, name)


def print_shot(shot, name):
    """@shot into the log as --update-reference would save it (base64 PNG),
    so a run's log alone carries what a reference needs"""
    text = reference_png(shot)
    print(f'    screenshot {name} as base64 PNG follows', flush=True)
    for i in range(0, len(text), 4000):
        print('    b64 ' + text[i:i + 4000], flush=True)
    print('    end of screenshot', flush=True)


def screen(nova, t, a, ntfs):
    """NovaOS's own screens: `dir` names each drive and gives its own free
    space; File Explorer's This PC lists the drives"""
    if t.name == 'This PC':
        out, ok = nova.run(t.cmd, 30)
        if not ok:
            return out, 'did not start'
        time.sleep(4)                               # the window opens and draws
        w = check_shot(nova, a, 'this-pc.png')
        nova.keys('alt-f4')                         # back to the Terminal
        time.sleep(2)
        return out, w
    if t.name == 'dir D:' and not ntfs:
        return '', 'no drive D: (mkntfs, from the ntfs-3g package, is not installed)'
    out, ok = nova.run(t.cmd, 60)
    if not ok:
        return out, 'did not finish in 60 s'
    for e in t.expect:
        if not re.search(e, out):
            return out, f'missing "{e}"'
    free = re.search(r'Dir\(s\)\s+([\d,]+) bytes free', out).group(1)
    screen.free[t.name] = free
    if t.name == 'dir D:':
        time.sleep(1)
        nova.shot(os.path.join(a.out, 'dir.png'))
        if screen.free.get('dir C:') == free:
            return out, f"D: reports C:'s free space ({free} bytes)"
    return out, None


screen.free = {}


def report(a, apps, results):
    counts = dict.fromkeys(('passed', 'failed', 'skipped', 'not run'), 0)
    for app in apps:
        why = results.get(app.name, (NOT_RUN + ': no result recorded', 0, []))[0]
        counts[result_status(why)] += 1
    summary = (f'{counts["passed"]} passed, {counts["failed"]} failed, '
               f'{counts["skipped"]} skipped, {counts["not run"]} not run '
               f'({len(apps)} programs selected)')
    print('\n' + summary)
    if getattr(a, 'out', None):
        outcomes = [{'name': app.name, 'version': app.version,
                     'outcome': result_status(results.get(app.name, (NOT_RUN + ': no result recorded', 0, []))[0]),
                     'reason': results.get(app.name, (NOT_RUN + ': no result recorded', 0, []))[0]}
                    for app in apps]
        with open(os.path.join(a.out, 'results.json'), 'w') as out:
            json.dump({'counts': counts, 'programs': outcomes}, out, indent=2)

    if a.summary:
        with open(a.summary, 'a') as f:
            f.write(f'### NovaOS app corpus: {summary}\n\n')
            f.write(f'Test VMs ran under {accel_args()[1].upper()}.\n\n')
            f.write('| Program | Version | Result | Checks | Time |\n|---|---|---|---|---|\n')
            for app in apps:
                why, secs, steps = results.get(app.name, (NOT_RUN + ': no result recorded', 0, []))
                checks = ', '.join(f'`{n}`' + ('' if not w else ' ❌') for n, w in steps)
                mark = '✅ pass' if not why else ('⏭ ' if result_status(why) in ('skipped', 'not run') else '❌ ') + why.replace('|', '/')
                f.write(f'| {app.name} | {app.version} | {mark} '
                        f'| {checks} | {secs:.0f} s |\n')
            f.write('\n')


if __name__ == '__main__':
    sys.exit(main())
