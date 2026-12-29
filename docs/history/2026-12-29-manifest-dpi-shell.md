## Manifests, DPI awareness and Shell.Application

Three fixes found with ImageGlass, a .NET 9 image viewer that shows its
first-start setup in WebView2:

- A program's requestedExecutionLevel comes from the element itself.
  NovaOS also matched the levels that Visual Studio's manifest template
  lists in a comment above it, so programs built from that template ran
  as administrator. ImageGlass did, and WebView2 in an elevated program
  asks Explorer, out of process, to start its browser unelevated, which
  NovaOS cannot answer.
- A program can set its DPI awareness after it has made windows, as on
  Windows, where only a second setting fails. The WebView2 browser sets
  per-monitor v2 after its first windows. It stayed DPI unaware, and its
  per-monitor v2 host stopped with "a mismatch in DPI awareness".
- shell32 has Shell.Application and ShellWindows. The window list is
  empty, since NovaOS has no Explorer windows. ImageGlass creates the
  object when it starts.

ole32 now logs a class that has no local server, as it logs one with no
in-process server. The WebView2 corpus test also runs its host as a
per-monitor v2 program. rawtest no longer counts the release of the
Enter that started it as a key message.
