## curl and wget leave the kernel

`curl` (`C:\Windows\System32\curl.exe`, where Windows has it) and `wget`
are programs now, on `winhttp.dll`, and no longer part of the kernel's
Terminal and its own HTTP client. `cmd`, batch files and installers can run
them.

- `curl` prints the page alone, as curl does, so its output can be piped
  or saved; `-i` shows the status and headers the Terminal's always
  showed. It takes the options scripts use most (`-o`, `-O`, `-L`, `-s`,
  `-S`, `-f`, `-i`, `-I`, `-H`, `-A`, `-X`, `-d`, `-m`, `-k`, `-4`, `-6`),
  follows a redirect only with `-L`, and ends with curl's exit codes. An
  option it does not know stops it. It is NovaOS's own small program, not
  the curl project's.
- `wget` still saves to `C:\Downloads`, and now takes `-O` for a file and
  `-P` for a folder.
- Both use HTTP/2 where the server has it.
