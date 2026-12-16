## A fault the page no longer calls for runs again

Krita crashed once in the nightly app tests while drawing: an access
violation executing its own QML code at the start of a page
(`push rbp; mov rbp, rsp; ...`), called from `qt5qml.dll`.  The bytes were
there and the page was meant to run code, so the fault came from an entry
the CPU still remembered from before the page was made executable, not
from the page as it stood.

- A page fault on a present page now checks the page's entry first: if it
  allows the access (user page, writable for a write, executable for an
  instruction fetch), the CPU's old copy is dropped and the instruction
  runs again, as Windows and Linux do.  The same page faulting again more
  than four times in a row is reported as before, so a fault the entry
  really calls for still reaches the program.
- An instruction fetch that is refused writes one line to the log with the
  page's entry and the CPU's error code, so the next such crash says
  whether the page was not executable or not there.
