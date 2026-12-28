# Wine Mono 9.4, the App Store's .NET Framework replacement (an MSI, which
# runs a second MSI of its own and lays out Mono's GAC with links): the
# Store installs it in C:\Windows\mono\mono-2.0, and NovaOS's mscoree.dll
# starts .NET Framework programs on its Mono (userland/mscoree).  Mono's
# C# compiler (mcs.exe, itself a .NET Framework program) compiles two
# programs from their source: a console program (threads, exceptions,
# files, LINQ, generics, string formatting) that must print its results,
# and a Windows Forms program that opens a form with a label and a button,
# draws it to a bitmap, checks the button's colour there, clicks the
# button in code and closes itself.  Both are 32-bit programs (AnyCPU
# runs as 32-bit here), as most .NET Framework programs are built; they are
# written to C:\Apps\data, as C:\Programs takes only an administrator.
import os

DOC = ('Wine Mono (the App Store installs it; .NET Framework programs start on it: Mono\'s C# compiler '
       'compiles a console program and a Windows Forms program, which run)')
MONO = r'C:\Windows\mono\mono-2.0\lib\mono\4.5'
T = r'C:\Programs\MonoTest'                    # (the sources)
O = r'C:\Apps\data'                            # (the programs: a folder the user may write)

HELLO = r'''
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;

class Hello
{
    static int Fib(int n) { return n < 2 ? n : Fib(n - 1) + Fib(n - 2); }

    static void Main(string[] args)
    {
        Console.WriteLine("mono: runtime " + Environment.Version + " on " + Environment.OSVersion.Platform
                          + (IntPtr.Size == 4 ? " 32-bit" : " 64-bit"));
        long sum = 0;
        var threads = new List<Thread>();
        for (int t = 0; t < 4; t++) {
            int from = t * 250000;
            var th = new Thread(() => {
                long s = 0;
                for (int i = from; i < from + 250000; i++) s += i;
                Interlocked.Add(ref sum, s);
            });
            th.Start();
            threads.Add(th);
        }
        foreach (var th in threads) th.Join();
        Console.WriteLine("mono: threads sum " + sum);
        try {
            object o = null;
            o.ToString();
        } catch (NullReferenceException e) {
            Console.WriteLine("mono: caught " + e.GetType().Name);
        }
        string dir = Path.Combine(Path.GetTempPath(), "novamono");
        Directory.CreateDirectory(dir);
        string file = Path.Combine(dir, "words.txt");
        File.WriteAllLines(file, new[] { "gamma", "alpha", "beta" });
        var sorted = File.ReadAllLines(file).OrderBy(w => w).ToArray();
        Console.WriteLine("mono: file " + string.Join(",", sorted) + " " + new FileInfo(file).Length + " bytes");
        File.Delete(file);
        Directory.Delete(dir);
        var parity = Enumerable.Range(1, 10).GroupBy(i => i % 2 == 0).ToDictionary(g => g.Key, g => g.Count());
        Console.WriteLine("mono: even " + parity[true] + " odd " + parity[false]);
        Console.WriteLine("mono: fib " + Fib(20) + " " + string.Format("{0:N2}", 1234.5));
        Console.WriteLine("mono: done");
    }
}
'''

FORMS = r'''
using System;
using System.Drawing;
using System.Windows.Forms;

class FormsTest
{
    [STAThread]
    static void Main()
    {
        Application.EnableVisualStyles();
        var form = new Form { Text = "Mono Forms", ClientSize = new Size(320, 160) };
        var label = new Label { Text = "Hello from Windows Forms", Location = new Point(16, 16), AutoSize = true };
        var button = new Button { Text = "Press", Location = new Point(16, 60), Size = new Size(120, 40),
                                  BackColor = Color.FromArgb(0, 128, 255), UseVisualStyleBackColor = false };
        bool clicked = false;
        button.Click += (s, e) => clicked = true;
        form.Controls.Add(label);
        form.Controls.Add(button);
        var timer = new Timer { Interval = 1500 };
        timer.Tick += (s, e) => {
            timer.Stop();
            using (var bmp = new Bitmap(form.ClientSize.Width, form.ClientSize.Height)) {
                form.DrawToBitmap(bmp, new Rectangle(0, 0, bmp.Width, bmp.Height));
                int blue = 0;
                for (int x = 20; x < 132; x++)
                    for (int y = 0; y < bmp.Height; y++) {
                        Color p = bmp.GetPixel(x, y);
                        if (p.B > 200 && p.R < 60 && p.G > 90 && p.G < 170) blue++;
                    }
                Console.WriteLine("forms: shown " + form.Visible + ", " + form.Controls.Count + " controls");
                Console.WriteLine("forms: button drawn " + (blue > 500));
            }
            button.PerformClick();
            Console.WriteLine("forms: clicked " + clicked);
            form.Close();
        };
        form.Shown += (s, e) => timer.Start();
        Application.Run(form);
        Console.WriteLine("forms: done");
    }
}
'''


def unpack(app, files, programs):
    """the two programs' source in C:\\Programs\\MonoTest"""
    os.makedirs(os.path.join(programs, 'MonoTest'), exist_ok=True)
    for name, text in (('hello.cs', HELLO), ('forms.cs', FORMS)):
        with open(os.path.join(programs, 'MonoTest', name), 'w', newline='\r\n') as f:
            f.write(text)


APP = App('Wine Mono', '9.4.0', 'https://dl.winehq.org/wine/wine-mono/9.4.0/wine-mono-9.4.0-x86.msi',
          'Wine Mono', [Test('install from the App Store', 'store install Wine Mono', store='Wine Mono', timeout=1200),
                        Test('TEMP msi log', r'cmd.exe /c "msiexec /i C:\Downloads\wine-mono-9.4.0-x86.msi /qn /l*v C:\Apps\data\wm.log & findstr /i /c:CREATELINKS /c:Symlinks /c:createlinks /c:Forms C:\Apps\data\wm.log & dir /s C:\Windows\mono\mono-2.0\lib\mono\gac\System.Windows.Forms"',
                             [r'TEMP never matches'], timeout=900),
                        Test('compile a console program', rf'{MONO}\mcs.exe -out:{O}\hello.exe {T}\hello.cs',
                             timeout=300),
                        Test('run the console program', rf'{O}\hello.exe',
                             [r'mono: runtime 4\.0\.30319\.\d+ on Win32NT 32-bit', r'mono: threads sum 499999500000',
                              r'mono: caught NullReferenceException', r'mono: file alpha,beta,gamma \d+ bytes',
                              r'mono: even 5 odd 5', r'mono: fib 6765 1,234\.50', r'mono: done'], timeout=300),
                        Test('compile a Windows Forms program',
                             rf'{MONO}\mcs.exe -r:System.Windows.Forms.dll -r:System.Drawing.dll '
                             rf'-out:{O}\forms.exe {T}\forms.cs', timeout=300),
                        Test('run the Windows Forms program', rf'cmd.exe /c "dir /s C:\Windows\mono\mono-2.0\lib\mono\gac\System.Windows.Forms C:\Windows\mono\mono-2.0\lib\mono\4.5\System.Windows.Forms.dll C:\Windows\mono\mono-2.0\lib\mono\gac\System.Drawing & {O}\forms.exe"',  # TEMP dir
                             [r'forms: shown True, 2 controls', r'forms: button drawn True', r'forms: clicked True',
                              r'forms: done'], timeout=300)],
          store='Wine Mono', unpack=unpack)
