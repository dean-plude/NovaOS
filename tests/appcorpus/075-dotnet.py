# .NET Runtime 10 from the App Store (tools/appcorpus.py): the Store's
# button unpacks Microsoft's portable zip (dotnet.exe, its host and
# Microsoft.NETCore.App 10) into C:\Programs\dotnet, where .NET programs
# look for it; tests/dotnet/culturetest.dll formats German and Japanese
# through ICU; tests/dotnet/exceptiontest.dll reports an unhandled
# exception with its type, message and stack trace
import os, shutil

DOC = ('.NET Runtime 10 (the App Store installs it; German and Japanese formatting through ICU; '
       'an unhandled exception reported with its stack trace)')
DOTNET = r'C:\Programs\dotnet\dotnet.exe'
T = r'C:\Programs\DotNetTest'


def unpack(app, files, programs):
    """the test programs in C:\\Programs\\DotNetTest"""
    os.makedirs(os.path.join(programs, 'DotNetTest'), exist_ok=True)
    for n in ('culturetest.dll', 'culturetest.runtimeconfig.json',
              'exceptiontest.dll', 'exceptiontest.runtimeconfig.json'):
        shutil.copy(os.path.join(ROOT, 'tests', 'dotnet', n), os.path.join(programs, 'DotNetTest'))


APP = App('.NET', '10.0.15', 'https://builds.dotnet.microsoft.com/dotnet/Runtime/10.0.15/dotnet-runtime-10.0.15-win-x64.zip',
          'dotnet', [Test('install from the App Store', 'store install .NET Runtime 10', store='.NET Runtime 10',
                          timeout=900),
                     Test('dotnet runtimes', rf'{DOTNET} --list-runtimes',
                          [r'Microsoft\.NETCore\.App 10\.0\.15'], timeout=300),
                     Test('culture formats', rf'{DOTNET} {T}\culturetest.dll',
                          [r'globalization: ICU', r'culturetest: ok'], timeout=300),
                     # (through cmd.exe, which ends with exit 0: the program itself ends with the
                     # unhandled exception's crash, as on Windows, and the check is what it printed)
                     Test('unhandled exception', rf'cmd.exe /c "{DOTNET} {T}\exceptiontest.dll '
                          r'unhandled & echo exceptiontest ended & exit 0"',
                          [r'caught: caught one', r'trace has Thrower: True',
                           r'Unhandled exception\. System\.InvalidOperationException: exceptiontest unhandled',
                           r'at Program\.Thrower', r'(?m)^exceptiontest ended'], timeout=300)],
          store='.NET Runtime 10', unpack=unpack)
