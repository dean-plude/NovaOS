## HandBrake encodes in its worker process

HandBrake keeps its encodes out of its window's process when the machine
has four or more processors, as most PCs do: it starts
`HandBrake.Worker.exe`, which runs `hb.dll`, and drives it over HTTP on
`127.0.0.1:8037`, the worker listening with .NET's `HttpListener`.  That
needs the HTTP Server API, which NovaOS now has
([httpapi.dll](2026-12-20-httpapi.md)); before it, HandBrake could only
encode on a machine with fewer processors
([HandBrake encodes a clip](2026-12-16-handbrake-encode.md)).

The corpus test now takes the worker's path: `DOTNET_PROCESSOR_COUNT=4`
in the user's environment (`reg add HKCU\Environment`, which programs
started afterwards get) makes .NET report four processors in the test's
two-processor machine,
so HandBrake starts its worker, sends it the job and follows the encode
over HTTP.  The kernel's log must show `HandBrake.Worker.exe` starting,
and the encoded video and the muxer's summary in HandBrake's log are
checked as before.  (A first check looked for the worker's own log file,
but HandBrake tells the worker not to write one.)
