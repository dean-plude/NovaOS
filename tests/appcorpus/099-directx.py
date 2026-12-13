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
import subprocess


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
          store='DirectX End-User Runtimes (June 2010)', unpack=unpack)
