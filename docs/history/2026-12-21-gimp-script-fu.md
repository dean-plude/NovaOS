## GIMP edits and exports

GIMP was Bronze. The corpus had only checked that it installs and opens
a picture in its window, and nothing had edited or saved one. Now, after
its window closes, the corpus runs GIMP's console,
`gimp-console-2.10.exe`, with a Script-Fu batch. The batch loads the
corpus's picture, inverts its colours, scales it to 64 by 48 and exports
it as a PNG, and the PNG must then be on drive C:. That takes GIMP's
image core, its plug-in protocol (Script-Fu and the PNG exporter are both
plug-ins, separate programs talking to GIMP over pipes) and its file
writing. It passed on its first run, in 35 seconds under KVM, so GIMP is
Silver now. Painting by hand in its window and printing are still
unchecked.
