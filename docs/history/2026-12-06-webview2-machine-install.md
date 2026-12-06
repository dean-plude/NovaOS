## WebView2 Runtime installs machine-wide, elevated

Microsoft Edge Update, the WebView2 runtime's installer, stopped with
error 0x8007007A ("the data area passed to a system call is too small")
whenever it ran elevated and installed for every user, as the App Store
runs setup programs. It adds an entry to the access list of its own
registry keys, and asked advapi32 for that list with
GetNamedSecurityInfo. NovaOS answered for a registry key with no access
list at all, which Edge Update's ATL code takes as a failure, and the
error it then read was a stale "buffer too small" left behind by
advapi32 measuring the security descriptor it built. advapi32 now
reports Windows' usual access list for a registry key (SYSTEM and
Administrators full control, Users read, CREATOR OWNER full control on
subkeys), from GetNamedSecurityInfo and GetSecurityInfo alike, and
builds its security descriptors without leaving an error behind. The
WebView2 corpus test now installs the runtime machine-wide and elevated,
then runs its host as before.

When `store install` times out in an OS test, the test now asks the
kernel for a dump of every thread first, so the report shows where the
installer was waiting.
