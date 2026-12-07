## WebView2 Runtime in the App Store

With Microsoft Edge Update now able to install for every user, the
WebView2 runtime is in the App Store as "WebView2 Runtime", under
Runtimes. The Store runs Microsoft's offline installer elevated with no
arguments; it installs into `C:\Programs\Microsoft\EdgeWebView`, and the
row says "Installed" once the runtime's `msedgewebview2.exe` is in place.
The nightly WebView2 test installs it with the Store's button, then its
host loads a page and runs a script in it.
