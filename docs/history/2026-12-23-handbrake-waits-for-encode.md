## HandBrake's test waits for the encode to finish

HandBrake's test started the encode and then waited a fixed four
minutes. On a slow run the encode was still going when the window was
closed, so the log held no muxer summary and the test failed, though
nothing in NovaOS had changed. The test now waits, for up to ten
minutes, until the window shows the encode done, as a user would. Other
tests can wait the same way.
