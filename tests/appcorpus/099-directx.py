# The DirectX End-User Runtimes (June 2010), the App Store's DirectX 9
# runtime (tools/appcorpus.py): Microsoft's directx_Jun2010_redist.exe is a
# self-extracting cabinet, which the Store unpacks with 7-Zip into
# C:\Programs\DirectX and then runs its own setup in, DXSETUP.exe /silent,
# as the redistributable's readme says to (the catalog's "run").  DXSETUP
# puts D3DX, D3DCompiler, XInput and XAudio2 in System32 and SysWOW64.
# dxtest then loads them by name the way an older game does, 64-bit and
# 32-bit: D3DX 9's maths, shader assembler and HLSL compiler, and
# D3DCompiler 43's vs_4_0 compile, none of which needs a Direct3D device.
DOC = 'DirectX End-User Runtimes (June 2010) (the App Store installs them; D3DX 9 and D3DCompiler 43 work, 64- and 32-bit)'
import os
import struct
import re
import subprocess
import tempfile


def unpack(app, files, programs):
    """nothing to stage beyond the download: say what the cabinet holds
    for DXSETUP (its setup files and the libraries' cabinets), for the log"""
    r = subprocess.run(['7z', 'l', '-ba', '-slt', files[0]], capture_output=True, text=True)
    names = [line[7:] for line in r.stdout.splitlines() if line.startswith('Path = ')]
    setup = [n for n in names if not n.lower().endswith('.cab')]
    cabs = [n for n in names if n.lower().endswith('.cab')]
    print(f'  DirectX: 7-Zip ({r.returncode}) lists {len(names)} files: {", ".join(setup)}; '
          f'{len(cabs)} cabinets, among them {", ".join(n for n in cabs if "d3dx9_43" in n.lower() or "xaudio" in n.lower())}',
          flush=True)
    # the setup checks each cabinet's Authenticode signature: the digest
    # wintrust.dll computes for a cabinet, worked out here the same way
    # (the header's kept fields, the folder entries, then everything up to
    # the signature), against the one the signature holds, for the log
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run(['7z', 'x', '-y', '-o' + tmp, files[0], 'dxupdate.cab', 'Jun2010_d3dx9_43_x64.cab'], capture_output=True)
        for cab in ('dxupdate.cab', 'Jun2010_d3dx9_43_x64.cab'):
            path = os.path.join(tmp, cab)
            if os.path.exists(path):
                data = open(path, 'rb').read()
                print(f'  DirectX: {cab}: {cab_digest_check(data)}', flush=True)
                # the certificates its signature carries: the chain WinVerifyTrust builds
                sigpos, siglen = struct.unpack_from('<II', data, 44)
                r = subprocess.run(['openssl', 'pkcs7', '-inform', 'der', '-print_certs', '-noout'],
                                   input=data[sigpos:sigpos + siglen], capture_output=True)
                certs = r.stdout.decode('latin-1', 'replace').strip().splitlines()
                print(f'  DirectX: {cab} signature certificates:\n' + '\n'.join('    | ' + l for l in certs if l.strip()), flush=True)


def cab_digest_check(data):
    """which way of computing a signed cabinet's digest matches the one its
    signature holds (wintrust.dll's is the first), for the log"""
    import hashlib
    import struct
    if data[:4] != b'MSCF' or not struct.unpack_from('<H', data, 30)[0] & 4:
        return 'not a signed cabinet'
    sigpos, siglen = struct.unpack_from('<II', data, 44)
    sig = data[sigpos:sigpos + siglen]
    # DigestInfo { sha1, NULL, OCTET STRING (20) } in SpcIndirectDataContent
    pat = bytes.fromhex('3021300906052b0e03021a05000414')
    i = sig.find(pat)
    if i < 0:
        return f'no SHA-1 DigestInfo in its {len(sig)}-byte signature'
    want = sig[i + len(pat):i + len(pat) + 20]
    kind = 'SPC_CAB_DATA_OBJID' if bytes.fromhex('060a2b060104018237020119') in sig else 'not SPC_CAB_DATA_OBJID'
    folders, flags = struct.unpack_from('<H', data, 26)[0], struct.unpack_from('<H', data, 30)[0]

    def body_from(at):
        for _ in range((2 if flags & 1 else 0) + (2 if flags & 2 else 0)):
            at = data.index(b'\0', at) + 1
        return at

    def osslsign(fields, tail_end=sigpos, folders_8=True):
        h = hashlib.sha1()
        for off, n in fields:
            h.update(data[off:off + n])
        at = 60
        if folders_8:
            names_end = body_from(at)
            h.update(data[at:names_end])
            at = names_end
            for _ in range(folders):
                h.update(data[at:at + 8])
                at += 8 + data[38]
        h.update(data[at:tail_end])
        return h.digest()

    base = [(0, 4), (8, 26), (56, 4)]
    zeroed = bytearray(data[:sigpos])
    zeroed[44:52] = bytes(8)
    variants = {
        'wintrust (osslsigncode fields)': osslsign(base),
        'fields only (earlier)': osslsign([(0, 4), (8, 4), (16, 4), (24, 10), (56, 4)]),
        'header 0-60 with 44-52 zeroed': hashlib.sha1(bytes(zeroed)).digest(),
        'from 60 only': osslsign([]),
        'whole file to the signature': hashlib.sha1(data[:sigpos]).digest(),
        'base, to the end of the file': osslsign(base, tail_end=len(data)),
    }
    hits = [k for k, v in variants.items() if v == want]
    if not hits:
        # every choice of the header's fields (each kept or left out), then the rest
        import itertools
        import time
        cuts = [0, 4, 8, 12, 16, 20, 24, 26, 28, 30, 32, 34, 36, 38, 39, 40, 44, 48, 52, 56, 60]
        fields = list(zip(cuts, cuts[1:]))
        tail = hashlib.sha1()
        prefixes = {}
        for mask in range(1 << len(fields)):
            pre = b''.join(data[a:b] for k, (a, b) in enumerate(fields) if mask >> k & 1)
            prefixes.setdefault(pre, mask)
        t0, tried = time.time(), 0
        for pre, mask in prefixes.items():
            if time.time() - t0 > 240:
                break
            tried += 1
            if hashlib.sha1(pre + data[60:sigpos]).digest() == want:
                hits.append('fields ' + ','.join(f'{a}-{b}' for k, (a, b) in enumerate(fields) if mask >> k & 1))
                break
        hits = hits or [f'none of {tried} of {len(prefixes)} header choices']
    return (f'{kind}, signature digest {want.hex()}; matches: {", ".join(hits) or "none"} '
            f'(wintrust computes {variants["wintrust (osslsigncode fields)"].hex()}; flags {flags:#x}, '
            f'cbCFHeader {struct.unpack_from("<H", data, 36)[0]}, cbCFFolder {data[38]}, cbCFData {data[39]}, '
            f'reserve {data[40:60].hex()}, signature at {sigpos} of {len(data)})')

APP = App('DirectX', 'June 2010',
          'https://download.microsoft.com/download/8/4/A/84A35BF1-DAFE-4AE8-82AF-AD2AE20B6B14/directx_Jun2010_redist.exe',
          'DirectX', [Test('install from the App Store', 'store install DirectX End-User Runtimes (June 2010)',
                           store='DirectX End-User Runtimes (June 2010)', timeout=1200),
                      Test('its files', r'cmd.exe /c "dir /b C:\Windows\System32\d3dx9_43.dll C:\Windows\SysWOW64\d3dx9_43.dll '
                                        r'C:\Windows\System32\d3dcompiler_43.dll C:\Windows\SysWOW64\d3dcompiler_43.dll"',
                           [r'(?i)d3dx9_43\.dll[\s\S]*d3dx9_43\.dll', r'(?i)d3dcompiler_43\.dll[\s\S]*d3dcompiler_43\.dll']),
                      Test('64-bit D3DX', 'dxtest.exe', [r'dxtest: a 64-bit program', r'dxtest: \d+ passed, 0 failed'],
                           timeout=300),
                      Test('32-bit D3DX', r'C:\Programs\x86\dxtest.exe', [r'dxtest: a 32-bit program',
                                                                          r'dxtest: \d+ passed, 0 failed'], timeout=300)],
          store='DirectX End-User Runtimes (June 2010)', unpack=unpack,
          logs=[r'type C:\Windows\Logs\DXError.log', r'type C:\Windows\Logs\DirectX.log', r'type C:\Windows\DXError.log'])
