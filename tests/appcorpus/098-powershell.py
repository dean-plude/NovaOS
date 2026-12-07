# PowerShell 7.4 (MIT), the App Store's "PowerShell 7" (tools/appcorpus.py):
# the framework-dependent build Microsoft publishes on NuGet as the
# "PowerShell" .NET tool, which the Store's button unpacks into
# C:\Programs\PowerShell (pwsh.exe, the .NET app host, and pwsh.dll in its
# tools\net8.0\any\win folder).  It needs Microsoft.NETCore.App and
# Microsoft.WindowsDesktop.App 8, so the Store's ".NET Runtime 8" and
# ".NET Desktop Runtime 8" are installed first, as a user would; pwsh.exe
# finds them in C:\Programs\dotnet (%ProgramFiles%\dotnet, where the app
# host looks).  The script loads modules on demand (Measure-Object,
# ConvertTo-Json, Get-Content), reads the registry through its HKLM: drive,
# runs a program (cmd.exe) through .NET's Process class (one or both output
# pipes, read at once or asynchronously) and as a native command (its output
# read, merged with 2>&1, sent to a file, and its exit code), runs a
# pipeline in a second runspace thread, and catches a .NET exception.
# PowerShell asks SHGetFileInfo(SHGFI_EXETYPE) whether cmd.exe is a console
# program before it reads its output.
DOC = ('PowerShell 7.4 (the App Store installs it; it runs a script, and the programs the script starts, '
       'on the App Store\'s .NET Runtime 8 and .NET Desktop Runtime 8)')
import os

DIR = r'C:\Programs\PowerShell\tools\net8.0\any\win'
TEST = r'C:\Programs\PowerShellTest\test.ps1'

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


def unpack(app, files, programs):
    """the test script in C:\\Programs\\PowerShellTest"""
    os.makedirs(os.path.join(programs, 'PowerShellTest'), exist_ok=True)
    with open(os.path.join(programs, 'PowerShellTest', 'test.ps1'), 'w', newline='\r\n') as f:
        f.write(SCRIPT)


APP = App('PowerShell', '7.4.22', 'https://api.nuget.org/v3-flatcontainer/powershell/7.4.22/powershell.7.4.22.nupkg',
          'PowerShell',
          [Test('install .NET Runtime 8', 'store install .NET Runtime 8', store='.NET Runtime 8', timeout=900),
           Test('install .NET Desktop Runtime 8', 'store install .NET Desktop Runtime 8',
                store='.NET Desktop Runtime 8', timeout=900),
           Test('install from the App Store', 'store install PowerShell 7', store='PowerShell 7', timeout=900),
           Test('pwsh -Version', rf'{DIR}\pwsh.exe -Version', [r'PowerShell 7\.4\.22'], timeout=900),
           Test('run a script', rf'{DIR}\pwsh.exe -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass '
                rf'-File {TEST}',
                [r'pwsh: 7\.4\.22 on \.NET 8\.0\.32', r'pwsh: edition Core platform Win32NT',
                 r'pwsh: sum 500500', r'pwsh: json \{"name":"nova","n":3\}', r'pwsh: file alpha,beta,gamma',
                 r'pwsh: regex NovaOS #\.#\.#', r'(?i)pwsh: registry C:\\Programs',
                 r'pwsh: read \[by Process\]', r'pwsh: two pipes \[both redirected\] err \[\]',
                 r'pwsh: async \[read async\]', r'pwsh: merged \[merged\] exit 0',
                 r'pwsh: to file \[into a file\]', r'pwsh: from cmd',
                 r'pwsh: caught FormatException', r'pwsh: async even 5', r'pwsh: dlls \d{2,}', r'pwsh: done'],
                timeout=900)],
          store='PowerShell 7', unpack=unpack, runtimes=['.NET Runtime 8', '.NET Desktop Runtime 8'])
