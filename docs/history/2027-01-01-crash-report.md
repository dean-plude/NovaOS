## A crash's report names where it came from

When a program crashes in an app corpus test, the test's report now has an
"its crash:" section: the kernel's line on the crash and the stack lines
after it. Before, the window list and thread dumps that follow a failure
pushed them out of the report. ImageGlass sometimes ends at start in its
Magick.NET DLL, and the report didn't show what called abort() there.

The kernel's line for a fail fast now says "fail fast" instead of "fail fast
(a security check)". The longer wording cut off the last digit of the
offset after a long DLL name: ImageGlass's "+0x24c63" was really
"+0x24c639", Magick.NET's copy of abort().
