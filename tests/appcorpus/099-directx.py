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
                print(f'  DirectX: {cab}: {cab_digest_check(open(path, "rb").read())}', flush=True)


def cab_digest_check(data):
    """whether a signed cabinet's digest, computed as wintrust.dll does,
    matches the one its signature holds"""
    import hashlib
    import struct
    if data[:4] != b'MSCF' or not struct.unpack_from('<H', data, 30)[0] & 4:
        return 'not a signed cabinet'
    sigpos, siglen = struct.unpack_from('<II', data, 44)
    sig = data[sigpos:sigpos + siglen]
    algs = {b'\x06\x05\x2b\x0e\x03\x02\x1a': 'sha1', b'\x06\x09\x60\x86\x48\x01\x65\x03\x04\x02\x01': 'sha256'}
    spc = sig.find(b'\x06\x0a\x2b\x06\x01\x04\x01\x82\x37\x02\x01\x04')    # SPC_INDIRECT_DATA_OBJID, as content type
    spc = sig.find(b'\x06\x0a\x2b\x06\x01\x04\x01\x82\x37\x02\x01\x04', spc + 1)  # and in the content
    found = None
    for oid, name in algs.items():
        i = sig.find(oid, spc)
        if i >= 0 and (found is None or i < found[0]):
            found = (i, oid, name)
    if spc < 0 or not found:
        return f'no digest found in its {len(sig)}-byte signature'
    i, oid, name = found
    j = sig.index(b'\x04', i + len(oid))
    want = sig[j + 2:j + 2 + sig[j + 1]]
    h = hashlib.new(name)
    for off, n in ((0, 4), (8, 4), (16, 4), (24, 2), (26, 2), (28, 2), (30, 2), (32, 2), (56, 4)):
        h.update(data[off:off + n])
    folders, flags = struct.unpack_from('<HH', data, 26)
    at = 60
    for _ in range((2 if flags & 1 else 0) + (2 if flags & 2 else 0)):
        k = data.index(b'\0', at)
        h.update(data[at:k + 1])
        at = k + 1
    for _ in range(folders):
        h.update(data[at:at + 8])
        at += 8 + data[38]
    h.update(data[at:sigpos])
    got = h.digest()
    return (f'{name} digest {"matches" if got == want else "differs"} '
            f'(signature {want.hex()}, computed {got.hex()}; signature at {sigpos}, cabinet size field {struct.unpack_from("<I", data, 8)[0]})')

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
