## ImageGlass in the App Store

ImageGlass, the image viewer, is a .NET 9 Windows Forms program that draws
with Direct2D and shows its first-start setup and its settings in WebView2.
The App Store has it, and its Get installs the WebView2 runtime first. The
nightly corpus starts it, clicks "Skip this and launch ImageGlass" in its
quick setup, and checks the welcome picture in its window.

It took the fixes of two earlier changes: manifests, DPI awareness and
Shell.Application, and clicks in WebView2 pages. One more fix was needed
here. Since Windows 8 an HWND render target is a device context too:
QueryInterface gives its ID2D1DeviceContext, a second interface of the same
object. ImageGlass's Direct2D control draws through it, and stopped with
"ID2D1DeviceContext is null". d2dctxtest now draws through that interface
into a window.
