# PowerShell 7.4 (MIT) on the App Store's .NET 8 (tools/appcorpus.py):
# the framework-dependent build Microsoft publishes on NuGet as the
# "PowerShell" .NET tool (its tools/net8.0/any/win folder: pwsh.exe, the
# .NET app host, and pwsh.dll), which needs Microsoft.NETCore.App and
# Microsoft.WindowsDesktop.App 8, so the Store's ".NET Runtime 8" and
# ".NET Desktop Runtime 8" are installed first, as a user would.  pwsh.exe
# finds them in C:\Programs\dotnet (%ProgramFiles%\dotnet, where the app
# host looks).  The script loads modules on demand (Measure-Object,
# ConvertTo-Json, Get-Content), reads the registry through its HKLM: drive,
# runs a program (cmd.exe) and a pipeline in a second runspace thread, and
# catches a .NET exception.
DOC = 'PowerShell 7.4 (runs a script on the App Store\'s .NET Runtime 8 and .NET Desktop Runtime 8)'
import os, zipfile

DIR = A + r'\PowerShell'
WIN = 'tools/net8.0/any/win/'

SCRIPT = r'''
$ErrorActionPreference = 'Stop'
"pwsh: " + $PSVersionTable.PSVersion + " on " + [System.Runtime.InteropServices.RuntimeInformation]::FrameworkDescription
"pwsh: edition " + $PSVersionTable.PSEdition + " platform " + $PSVersionTable.Platform
"pwsh: sum " + (1..1000 | Measure-Object -Sum).Sum
"pwsh: json " + ([pscustomobject]@{ name = 'nova'; n = 3 } | ConvertTo-Json -Compress)
$file = Join-Path $env:TEMP 'pwsh-test.txt'
Set-Content -Path $file -Value 'gamma', 'alpha', 'beta'
"pwsh: file " + ((Get-Content $file | Sort-Object) -join ',')
Remove-Item $file
"pwsh: regex " + ('NovaOS 0.2.2' -replace '\d', '#')
"pwsh: registry " + (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion').ProgramFilesDir
$psi = [System.Diagnostics.ProcessStartInfo]::new('cmd.exe', '/c echo by Process')
$psi.RedirectStandardOutput = $true
$psi.UseShellExecute = $false
$child = [System.Diagnostics.Process]::Start($psi)
"pwsh: read [" + $child.StandardOutput.ReadToEnd().Trim() + "]"
$child.WaitForExit()
try {
    $psi.RedirectStandardError = $true
    $psi.Arguments = '/c echo both redirected'
    $child = [System.Diagnostics.Process]::Start($psi)
    "pwsh: two pipes [" + $child.StandardOutput.ReadToEnd().Trim() + "] err [" + $child.StandardError.ReadToEnd().Trim() + "]"
    $child.WaitForExit()
    $psi.RedirectStandardError = $false
    $psi.Arguments = '/c echo read async'
    $child = [System.Diagnostics.Process]::Start($psi)
    "pwsh: async [" + $child.StandardOutput.ReadToEndAsync().GetAwaiter().GetResult().Trim() + "]"
    $child.WaitForExit()
} catch { "pwsh: Process failed: " + $_.Exception.GetBaseException().ToString() }
"pwsh: merged [" + (& cmd.exe /c echo merged 2>&1) + "] exit $LASTEXITCODE"
$out = Join-Path $env:TEMP 'pwsh-native.txt'
& cmd.exe /c echo into a file > $out
"pwsh: to file [" + ((Get-Content $out) -join '|') + "]"
"pwsh: " + (& cmd.exe /c echo from cmd)
try { [int]::Parse('nova') } catch { "pwsh: caught " + $_.Exception.GetBaseException().GetType().Name }
$ps = [powershell]::Create().AddScript({ 1..10 | Where-Object { $_ % 2 -eq 0 } | Measure-Object | Select-Object -ExpandProperty Count })
$handle = $ps.BeginInvoke()
"pwsh: async even " + $ps.EndInvoke($handle)[0]
$ps.Dispose()
"pwsh: dlls " + @(Get-ChildItem $PSHOME -Filter *.dll).Count
"pwsh: done"
'''


def unpack(app, files, dest):
    """the package's Windows folder (pwsh.exe, pwsh.dll, its libraries and
    modules) into C:\\Apps\\PowerShell, and the test script beside it"""
    os.makedirs(dest)
    with zipfile.ZipFile(files[0]) as z:
        for m in z.namelist():
            if m.startswith(WIN) and not m.endswith('/'):
                out = os.path.join(dest, *m[len(WIN):].split('/'))
                os.makedirs(os.path.dirname(out), exist_ok=True)
                with z.open(m) as src, open(out, 'wb') as f:
                    f.write(src.read())
    with open(os.path.join(dest, 'test.ps1'), 'w', newline='\r\n') as f:
        f.write(SCRIPT)


APP = App('PowerShell', '7.4.22', 'https://api.nuget.org/v3-flatcontainer/powershell/7.4.22/powershell.7.4.22.nupkg',
          'PowerShell',
          [Test('install .NET Runtime 8', 'store install .NET Runtime 8', store='.NET Runtime 8', timeout=900),
           Test('install .NET Desktop Runtime 8', 'store install .NET Desktop Runtime 8',
                store='.NET Desktop Runtime 8', timeout=900),
           Test('pwsh -Version', rf'{DIR}\pwsh.exe -Version', [r'PowerShell 7\.4\.22'], timeout=900),
           Test('run a script', rf'{DIR}\pwsh.exe -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass '
                rf'-File {DIR}\test.ps1',
                [r'pwsh: 7\.4\.22 on \.NET 8\.0\.32', r'pwsh: edition Core platform Win32NT',
                 r'pwsh: sum 500500', r'pwsh: json \{"name":"nova","n":3\}', r'pwsh: file alpha,beta,gamma',
                 r'pwsh: regex NovaOS #\.#\.#', r'(?i)pwsh: registry C:\\Programs', r'pwsh: from cmd',
                 r'pwsh: caught FormatException', r'pwsh: async even 5', r'pwsh: dlls \d{2,}', r'pwsh: done'],
                timeout=900)],
          unpack=unpack, runtimes=['.NET Runtime 8', '.NET Desktop Runtime 8'])
