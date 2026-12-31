## Services run as the system

`services.exe`, and with it every service it starts, runs as the system
(`S-1-5-18`, "NT AUTHORITY\SYSTEM"), as on Windows. It used to run as the
person who signed in first, with an administrator's rights if that person
had them, so on a PC where a standard user signed in first the services
could not change the machine's settings.

- An administrator's program may still end or look into a service, as
  Windows' debug privilege lets it.
- A service that a program starts itself, through `StartService`, runs as
  before: with the administrator's half of its user's rights.
- Renaming a printer now follows into every user's default printer, not
  only the signed-in one's.
- `svctest` checks who a service started by `services.exe` is.
