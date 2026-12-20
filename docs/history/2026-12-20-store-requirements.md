## Git Extensions installs with one Get

Git Extensions needs .NET Runtime 10, .NET Desktop Runtime 10 and Git,
and its App Store listing named none of them: a user had to find and
install all three first, in the right order, or Git Extensions would not
start.  Its listing now says what it requires, as HandBrake's and
PowerShell 7's do, and one Get installs those three first, one after
another, then Git Extensions itself.

The corpus test now does just that, a single `store install Git
Extensions`, and checks that git runs, that the App Store put it on the
Path, and that Git Extensions opens its first window.  The App Store's
"needs 3 more first" line, which starts such a Get, is no longer taken
for the install's outcome by the test tools.
