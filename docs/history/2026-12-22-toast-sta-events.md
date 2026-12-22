## Toast events come back on the thread that asked for them

A Windows notification (a toast) raises `Activated`, `Dismissed` or
`Failed` when it is clicked, closed or can't be shown. NovaOS raised all
three on a thread of its own, the one that runs the toast's window.
Windows does that only for a handler that is agile. A handler that isn't
agile, added on a thread in a single-threaded apartment, is called back
on that thread, because COM marshals the call there. Firefox and
Thunderbird make their handlers that way, with WRL's `Callback<>`, and
count on it. Thunderbird's `Dismissed` handler calls JavaScript, which
stops the program on purpose when it runs on any other thread. So once
its new-mail toast went away, Thunderbird crashed, at a breakpoint in
`xul.dll`.

Now such a handler is called on the thread that added it, and
Thunderbird gets mail with its new-mail notification on, as it is by
default. It is Silver now. A hidden
window, made on that thread when the handler was added, gets the call as
a posted message. Agile handlers, and handlers added on a thread in the
multithreaded apartment, are still called on the toast's own thread, as
on Windows. `toasttest` checks a handler that isn't agile, added on a
single-threaded apartment's thread.
