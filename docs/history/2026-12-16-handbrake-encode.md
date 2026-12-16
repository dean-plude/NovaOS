## HandBrake encodes a clip

HandBrake's corpus test used to stop at its main window.  It now starts
HandBrake with a clip on its command line, as Windows does when a video
is dropped on its icon: two seconds of SMPTE colour bars with a 440 Hz
tone, H.264 and AAC at 160x120, made on the host with ffmpeg and put in
`C:\Apps\HandBrake`.  HandBrake scans it as it comes up and shows its
details (160x120, 10 FPS, one audio track) and preview pictures.  Ctrl+E
starts the encode with the default preset, Fast 1080p30.  The window
then reads "Queue Finished", the video is in `C:\Videos\Clip.mp4` (the
Videos folder, which HandBrake names its output after the source in), and
HandBrake's log in `C:\AppData\Roaming\HandBrake\logs` holds the
muxer's summary of the frames it wrote.

HandBrake encodes in its own process with `hb.dll` when the machine has
fewer than four processors, as the test's virtual machine does (two).
With four or more it starts `HandBrake.Worker.exe` and drives it over
HTTP on `localhost:8037`.  The worker listens with .NET's
`HttpListener`, which on Windows sits on the HTTP Server API
(`httpapi.dll` and the `http.sys` driver); NovaOS has neither yet, so
that path is not covered.
