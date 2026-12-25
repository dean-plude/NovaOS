## cmd's dir lists every name it is given

`dir` in NovaOS's cmd listed only the last name on its command line, so
`dir /s /b C:\*.jpg C:\*.jpeg` said File Not Found on a drive that had
.jpg files but no .jpeg ones. It now lists each name in turn, as
Windows' dir does, and says File Not Found only when none of them
matched. A new core self-test lists two names and two patterns.
