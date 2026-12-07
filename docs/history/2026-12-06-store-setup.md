## The App Store follows its installers to the end

The App Store used to start a downloaded installer (7-Zip's, GIMP's,
Steam's and the rest) and forget it: the row went back to its button
with no word on how the setup ended. It now keeps the installer until it
ends and says so on the row: "Installing" while it runs, then
"Installed" once the program's file is in place (or, for a runtime with
no program file, once the installer exits with success or "restart
needed"), "Setup closed without installing it" when the user cancels the
wizard, or the installer's error code. The outcome goes to the serial
log as an unpack's does, so `store install` reports on an installer as
it does on an archive. A catalog refresh waits for running installers,
as it waits for a download.

When an app corpus test fails, its report now keeps a line that a
program repeats (a call it retries) once, with how many times it came,
so the report reaches back past the loop to what came before it.
