# Microsoft Build of OpenJDK 21, the App Store's Java (tools/appcorpus.py):
# the Store's button unpacks its zip into C:\Programs\Java\jdk-21.*.
# java -version must name the build; then java runs a program from its
# source file (Java 11's source-file mode: the JDK's compiler, javac,
# compiles it in memory first), which uses threads, exceptions, a deep
# recursion caught as StackOverflowError, files, lambdas and streams.
# The download is aka.ms's "latest 21" link, so its bytes change.
DOC = 'Microsoft Build of OpenJDK 21 (the App Store installs it; java compiles and runs a program from its source)'
import os, zipfile

SOURCE = r'''
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.*;
import java.util.stream.*;

public class Hello {
    static int depth;
    static void down() { depth++; down(); }

    public static void main(String[] args) throws Exception {
        System.out.println("java: " + System.getProperty("java.vendor") + " " + Runtime.version()
                           + " on " + System.getProperty("os.name") + " " + System.getProperty("os.arch"));
        ExecutorService pool = Executors.newFixedThreadPool(4);
        List<Future<Long>> parts = new ArrayList<>();
        for (int t = 0; t < 4; t++) {
            final long from = t * 250_000L;
            parts.add(pool.submit(() -> LongStream.range(from, from + 250_000L).sum()));
        }
        long sum = 0;
        for (Future<Long> f : parts) sum += f.get();
        pool.shutdown();
        System.out.println("java: threads sum " + sum);
        try {
            Object o = null;
            o.toString();
        } catch (NullPointerException e) {
            System.out.println("java: caught " + e.getClass().getSimpleName());
        }
        try {
            down();
        } catch (StackOverflowError e) {
            System.out.println("java: stack overflow caught" + (depth > 1000 ? " deep" : " shallow"));
        }
        Path dir = Files.createTempDirectory("novajava");
        Path file = dir.resolve("words.txt");
        Files.write(file, List.of("gamma", "alpha", "beta"));
        String sorted = Files.readAllLines(file).stream().sorted().collect(Collectors.joining(","));
        System.out.println("java: file " + sorted + " " + Files.size(file) + " bytes");
        Files.delete(file);
        Files.delete(dir);
        Map<Boolean, Long> parity = IntStream.rangeClosed(1, 10).boxed()
            .collect(Collectors.partitioningBy(i -> i % 2 == 0, Collectors.counting()));
        System.out.println("java: even " + parity.get(true) + " odd " + parity.get(false));
        System.out.println("java: done");
    }
}
'''

JAVA = r'C:\Programs\Java\JDK\bin\java.exe'      # (JDK: the zip's jdk-21.* folder, found in unpack)


def unpack(app, files, programs):
    """the program's source in C:\\Programs\\JavaTest; the commands get
    the folder the zip's JDK unpacks into"""
    with zipfile.ZipFile(files[0]) as z:
        top = sorted({n.split('/')[0] for n in z.namelist() if n.split('/')[0].startswith('jdk-')})
    jdk = top[0] if top else 'jdk-21'
    for t in app.tests:
        t.cmd = t.cmd.replace('\\JDK\\', '\\' + jdk + '\\')
        t.line = t.line.replace('\\JDK\\', '\\' + jdk + '\\')
    os.makedirs(os.path.join(programs, 'JavaTest'), exist_ok=True)
    with open(os.path.join(programs, 'JavaTest', 'Hello.java'), 'w', newline='\r\n') as f:
        f.write(SOURCE)


APP = App('OpenJDK 21', 'latest 21', 'https://aka.ms/download-jdk/microsoft-jdk-21-windows-x64.zip',
          'OpenJDK', [Test('install from the App Store', 'store install OpenJDK 21', store='OpenJDK 21', timeout=900),
                      Test('java -version', rf'{JAVA} -version',
                           [r'openjdk version "21\.', r'Microsoft-\d+'], timeout=300),
                      Test('run a program from its source', rf'{JAVA} C:\Programs\JavaTest\Hello.java',
                           [r'java: Microsoft 21\.\S+ on Windows[^\r\n]* amd64', r'java: threads sum 499999500000',
                            r'java: caught NullPointerException', r'java: stack overflow caught deep',
                            r'java: file alpha,beta,gamma \d+ bytes', r'java: even 5 odd 5', r'java: done'],
                           timeout=600)],
          store='OpenJDK 21', unpack=unpack, mutable=True)
