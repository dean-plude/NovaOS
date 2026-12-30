## Clicks in WebView2 pages, and keys after a window closes

A click now reaches a WebView2 page. The WebView2 corpus test proves it
with a page that is one button, which messages its host when clicked.
ImageGlass's first-start setup had taken no click.

- Chrome's GPU process draws the page in a window of its own, embedded
  over the browser's window and disabled, so that the mouse goes to the
  browser. NovaOS gave that window the clicks. user32 now tells the
  desktop that a window was created disabled, and the desktop passes the
  mouse over a disabled embedded window to the window under it, as
  Windows does for a disabled child window.
- An embedded window is never the active window: activating it
  activates its host, as a child window is part of its parent on Windows.
- A program's windows go as soon as it has ended, not once its threads
  are off the CPU. An embedded window whose host goes away stays hidden.

Before the last two fixes, the focus could stay on a window with no
program behind it once WebView2's host closed. The next command typed
in the Terminal lost its first keys, so "cmd.exe" arrived as "d.exe".

The App corpus harness now acts on a test's output (Test(acts=...)), as
the OS test harness does. A failure's report also shows what the program
printed.
