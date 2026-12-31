## Services that crash come back

`services.exe` started the automatic services and ended. Now it stays, as
Windows' service control manager does, and watches every service, whoever
started it. It is the first step for the parts of the kernel that will
become services.

- A service whose process ends without having said that it stopped has
  failed. What happens then is what its failure actions say
  (`ChangeServiceConfig2`, `sc failure`): start it again, run a program,
  or nothing. They used to be accepted and ignored.
- NovaOS's own services (Plug and Play, Windows Event Log, the driver
  framework, Print Spooler) come back after 1, 5 and 30 seconds. A fourth
  failure within ten minutes leaves them stopped.
- The System log has Windows' events for it: 7031 (it ended, and what will
  be done), 7032 (that did not work) and 7034 (it ended and is left).
- `sc` gained `failure`, `failureflag` and `qfailure`.
- If `services.exe` itself ends, the desktop starts it again after five
  seconds, and it goes on with the services that run.
- Restarting the PC over a failed service, which Windows can be told to
  do, is not done.
