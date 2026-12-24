## A stalled HandBrake encode shows its threads

HandBrake's encode usually takes about a minute. Twice it has not
finished, once after four minutes and once after ten, with nothing to
show where its worker was stuck. Now, when the encode has not finished
in ten minutes, the test presses Ctrl+Alt+F12, which writes every
process's threads to the kernel log. It then fails with the worker's
threads in its report, named by the system DLL functions they are in. A
test can name the process whose threads its report should show.
The report now keeps up to 24,000 characters of those threads, up from
6,000, because the worker has about forty threads and the old limit cut
it off halfway.
