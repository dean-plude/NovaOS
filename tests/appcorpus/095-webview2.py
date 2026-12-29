# The Microsoft Edge WebView2 runtime's offline installer (tools/appcorpus.py),
# the runtime Roblox's login screen and many other programs embed, installed
# with the App Store's button ("WebView2 Runtime"), as a user would: the
# Store starts the installer elevated with no arguments, so it installs for
# every user into C:\Programs\Microsoft\EdgeWebView, and reports
# "Installed" once it has ended with the runtime's msedgewebview2.exe in
# place.  The installer is Microsoft Edge Update (MicrosoftEdgeUpdate.exe,
# 32-bit) carrying the runtime's own setup.  Edge Update starts, reads its
# manifests with MSXML 6, installs itself, registers its COM servers and
# proxy/stub DLLs and runs the runtime's setup; then wv2host must find the
# runtime, create an environment and controller, load its page, execute
# JavaScript with the expected result and finish, and once more as a
# per-monitor v2 DPI aware host (a Windows Forms program on .NET is one); then
# a click on a page's button must reach the page, which sends the host a
# message (chrome.webview.postMessage), as the buttons of programs' WebView2
# pages do (ImageGlass's quick setup).  Missing runtimes and
# full disks are failures, not evidence of compatibility.
DOC = 'Microsoft Edge WebView2 runtime (the App Store installs it; a host creates a controller, loads a page and executes JavaScript)'
import os, zipfile


def click(nova):
    """The page's one button, in the middle of wv2host's window (40, 40, 800 x 560)"""
    import time
    time.sleep(3)
    nova.click(440, 320)


SDK = 'https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/1.0.4258.31'


def unpack(app, files, programs):
    """the SDK's x64 loader in C:\\Apps\\WebView2, for wv2host; the Store installs the runtime"""
    dest = os.path.join(os.path.dirname(programs), 'Apps', app.dir)
    os.makedirs(dest, exist_ok=True)
    with zipfile.ZipFile(files[1]) as z:
        with open(os.path.join(dest, 'WebView2Loader.dll'), 'wb') as f:
            f.write(z.read('runtimes/win-x64/native/WebView2Loader.dll'))


APP = App('WebView2', 'evergreen', 'https://go.microsoft.com/fwlink/?linkid=2124701', 'WebView2',
          [Test('install from the App Store', 'store install WebView2 Runtime', store='WebView2 Runtime',
                timeout=1500),
           Test('load a page and execute JavaScript',
                rf'cmd.exe /c "cd /d {A}\WebView2 & wv2host"',
                [r'wv2host: runtime [^\r\n]+', r'wv2host: environment\r?\n',
                 r'wv2host: controller \(browser process \d+\)', r'wv2host: navigation ok\r?\n',
                 r'wv2host: script "NovaOS WebView2 / 42"\r?\n', r'wv2host: done\r?\n'], timeout=600),
           Test('a per-monitor v2 DPI aware host',
                rf'cmd.exe /c "cd /d {A}\WebView2 & wv2host WebView2Loader.dll - 0 pmv2"',
                [r'wv2host: pmv2 DPI aware', r'wv2host: script "NovaOS WebView2 / 42"\r?\n', r'wv2host: done\r?\n'],
                timeout=600),
           Test('a click in the page', rf'cmd.exe /c "cd /d {A}\WebView2 & wv2host WebView2Loader.dll click"',
                [r'wv2host: message clicked', r'wv2host: done\r?\n'], timeout=600,
                acts=[(r'wv2host: click the page', click)])],
          store='WebView2 Runtime', unpack=unpack, extra=[SDK], mutable=True, online=True)
