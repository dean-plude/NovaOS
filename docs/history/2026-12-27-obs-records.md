## OBS Studio records a clip

OBS Studio's test now records: after adding its scene it presses Start
Recording, answers Yes to OBS's question about recording with no sources,
and presses Stop Recording half a minute later. OBS's muxer,
obs-ffmpeg-mux, writes x264 video and AAC audio to an MKV in `C:\Videos`
(the Videos folder of NovaOS's profile, `C:\`), and the test checks that
the file is there and several hundred kilobytes or more. The canvas is
empty, so no capture source is checked yet.
