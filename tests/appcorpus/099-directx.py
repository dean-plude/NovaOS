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
    # what DXSETUP needs from the system, for the log: the advpack and
    # setupapi calls its setup files name, and what a library's cabinet
    # holds (its INF, when it has one)
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run(['7z', 'x', '-y', '-o' + tmp, files[0], 'DXSETUP.exe', 'DSETUP.dll', 'dsetup32.dll',
                        'dxupdate.cab', 'dxdllreg_x86.cab', 'Jun2010_d3dx9_43_x64.cab', 'Jun2010_XAudio_x64.cab'],
                       capture_output=True)
        for name in ('DXSETUP.exe', 'DSETUP.dll', 'dsetup32.dll'):
            path = os.path.join(tmp, name)
            if os.path.exists(path):
                data = open(path, 'rb').read()
                words = set(w.decode() for w in re.findall(rb'[A-Za-z_][A-Za-z0-9_]{5,}', data))
                words |= set(w.decode('utf-16-le') for w in re.findall(rb'(?:[A-Za-z_.]\x00){6,}', data))
                calls = sorted(w for w in words if re.match(r'(?i)(advpack|setupapi|cabinet|Setup[A-Z]|Run[A-Z]|Launch|Extract|Execute|'
                                                            r'RegInstall|DelNode|Adv[A-Z]|GetVersionFrom|TranslateInf|IsNTAdmin|Fdi|FCI|'
                                                            r'.*\.(inf|dll)$)', w))
                print(f'  DirectX: {name} names: {", ".join(calls)[:3000]}', flush=True)
        for cab in ('dxupdate.cab', 'dxdllreg_x86.cab', 'Jun2010_d3dx9_43_x64.cab', 'Jun2010_XAudio_x64.cab'):
            path = os.path.join(tmp, cab)
            if not os.path.exists(path):
                print(f'  DirectX: no {cab}', flush=True)
                continue
            r = subprocess.run(['7z', 'l', '-ba', '-slt', path], capture_output=True, text=True)
            inside = [line[7:] for line in r.stdout.splitlines() if line.startswith('Path = ')]
            print(f'  DirectX: {cab} holds {", ".join(inside)}', flush=True)
            for inf in [n for n in inside if n.lower().endswith('.inf')]:
                r = subprocess.run(['7z', 'e', '-so', path, inf], capture_output=True)
                text = r.stdout.decode('utf-16' if r.stdout[:2] in (b'\xff\xfe', b'\xfe\xff') else 'latin-1', 'replace')
                lines = text.splitlines()
                if cab == 'dxupdate.cab':
                    # the operating systems it knows, and the June 2010 D3DX 9 entries
                    keep = [i for i, l in enumerate(lines) if l.startswith('; ----') or 'jun2010_d3dx9_43' in l.lower()]
                    lines = [lines[j] for i in keep for j in range(i, min(i + 6, len(lines)))]
                print(f'  DirectX: {cab}/{inf}:\n' + '\n'.join('    | ' + l for l in lines[:400]), flush=True)
            for exe in [n for n in inside if n.lower().endswith('.exe')]:
                subprocess.run(['7z', 'e', '-y', '-o' + tmp, path, exe], capture_output=True)
                data = open(os.path.join(tmp, exe), 'rb').read()
                words = sorted(set(w.decode() for w in re.findall(rb'[A-Za-z_][A-Za-z0-9_.]{5,}', data)
                                   if re.match(rb'(?i)(Setup|Di[A-Z]|Install|Inf|Cm_|.*\.dll$)', w)))
                print(f'  DirectX: {cab}/{exe} names: {", ".join(words)[:3000]}', flush=True)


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
