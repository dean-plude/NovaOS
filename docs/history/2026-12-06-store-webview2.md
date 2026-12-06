## The App Store follows its installers; WebView2 Runtime in the Store

The App Store used to start a downloaded installer (7-Zip's, GIMP's,
Steam's and the rest) and forget it: the row went back to its button
with no word on how the setup ended. It now keeps the installer until it
ends and says so on the row: "Installing" while it runs, then
"Installed" once the program's file is in place (or, for a runtime with
no program file, once the installer exits with success or "restart
needed"), "Setup closed without installing it" when the user cancels the
wizard, or the installer's error code. The outcome goes to the serial
log as an unpack's does, so a test can install a program that comes as
an installer with `store install`. A catalog refresh waits for running
installers, as it waits for a download.

The Microsoft Edge WebView2 runtime, which Roblox's and Steam's sign-in
windows and many other programs embed, is in the App Store's Runtimes as
"WebView2 Runtime". The nightly corpus test
`tests/appcorpus/095-webview2.py` now installs it with the Store's
button, running Microsoft's offline installer with no arguments as a
user would, before `wv2host` loads a page and runs a script in it.
