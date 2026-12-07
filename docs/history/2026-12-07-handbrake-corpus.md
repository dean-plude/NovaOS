## HandBrake joins the app corpus

HandBrake, a WPF program on .NET 8, was only ever checked by hand, and
its window had not shown. The corpus now installs it as a user would,
from the App Store with the .NET Runtime 8 and .NET Desktop Runtime 8
first, starts it, and compares its main window with a reference.

A program's first corpus run has no reference screenshot. The log now
carries that run's screenshot as base64 PNG, as it already did when a
screenshot differed, so the reference can be made from the log alone.

Crash reports say more too. An event that a program logs (a .NET crash
with its stack trace, say) now reaches the kernel log whole, up to 4000
characters over several lines, where before it stopped after one line.
RaiseFailFastException also names the module and offset of the address
that failed, next to the raw address.

HandBrake's first runs stopped in WPF's text layout with an access
violation. DirectWrite's CreateNumberSubstitution, which WPF calls for
every paragraph, now gives a number substitution object instead of
failing (NovaOS still shapes digits as they are). An access violation at
an address that isn't near NULL now also goes on the debug output, with
the module and offset where it happened, before any handler runs, so a
runtime that turns it into its own exception no longer hides where it
was.

HandBrake still stopped in the same place, and the new access-violation line
stayed silent, which means the bad read was at a low address. The logging now
covers low-address faults too when they happen inside a loaded library (the
JIT's own null checks are still left out), and it lists the library return
addresses found on the stack, so the next run names the caller. AnalyzeScript
also now hands the sink a whole DWRITE_SCRIPT_ANALYSIS: the shapes field is a
32-bit enum, and the old 16-bit field left the sink reading stray stack bytes.

The update self-test also showed a rare race: `update install` could print
"The update failed." even though the update had been staged. The status read
copied the updater's state before checking whether it was still busy, so it
could pair a mid-download state with "done". It now checks busy first.

With the callers logged, the HandBrake crash pointed straight at DirectWrite's
number substitution: `AnalyzeNumberSubstitution` passed the source's NULL
substitution on to the sink, and WPF's sink takes a reference to whatever it
is given without checking. Ranges with no substitution are now left out, and
dw3test checks that no NULL reaches the sink.

With that, HandBrake opens its main window, the Source Selection pane over
the empty queue, and the corpus now compares it with a reference made from
that run. HandBrake moves from Borked to Bronze: it starts and shows its
window, but nothing is encoded yet.
