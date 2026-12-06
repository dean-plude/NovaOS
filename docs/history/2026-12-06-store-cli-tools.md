## ripgrep, fd, jq and FFmpeg in the App Store

Four programs the nightly app corpus already checks are now in the App
Store: ripgrep, fd, jq and FFmpeg. The nightly tests for ripgrep, fd and
FFmpeg now install them with the Store's button, so the Store's own
install of each is checked every night, not a copy the test unpacked.
jq is a single program that runs from `C:\Downloads`, and its test
downloads the same file the Store does.
