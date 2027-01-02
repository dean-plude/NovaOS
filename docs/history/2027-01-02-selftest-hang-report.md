## A self-test that runs out of time shows its program's threads

When a self-test's program doesn't finish in time, the report now shows
what the program printed and where each of its threads was (from the
dump of every process the kernel writes), ahead of the log's tail. The
tail is filled by the other processes' threads, so the program's own
were cut off. The network suite's sleep test ran out of time this way
now and then, and the report never said where sleeptest was. The app
corpus already reported its programs this way, and now uses the same
code.
