"""Private QEMU D-Bus audio for NovaOS regression tests on macOS."""

from pathlib import Path
import os
import select
import shlex
import shutil
import subprocess
import sys
import wave


def available(qemu):
    if sys.platform != 'darwin' or not all(shutil.which(name) for name in ('dbus-daemon', 'pkg-config', 'cc')):
        return False
    try:
        if subprocess.run(['pkg-config', '--exists', 'gio-unix-2.0'], timeout=5).returncode:
            return False
        backends = subprocess.run([qemu, '-audiodev', 'help'], text=True, capture_output=True, timeout=5)
        return 'dbus' in (backends.stdout + backends.stderr).split()
    except (OSError, subprocess.TimeoutExpired):
        return False


def stop(process):
    if not process:
        return
    if process.poll() is None:
        process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()


class DbusAudio:
    """Feed the test WAV to QEMU's real HDA input and retain its output PCM."""

    def __init__(self, work, record, wav):
        self.bus = self.peer = None
        self.wav = Path(wav).resolve() if wav else None
        self.output = Path(work) / 'audio-output.pcm'
        self.input = Path(work) / 'audio-input.pcm'
        self.program = Path(work) / 'qemu-audio-dbus'
        self.log = self.wav.with_suffix('.dbus.log') if self.wav else Path(work) / 'audio-dbus.log'
        with wave.open(str(record), 'rb') as source:
            if (source.getframerate(), source.getnchannels(), source.getsampwidth()) != (48000, 2, 2):
                raise ValueError('QEMU D-Bus test audio requires stereo 48 kHz 16-bit PCM')
            self.input.write_bytes(source.readframes(source.getnframes()))
        if not self.input.stat().st_size:
            raise ValueError('The test microphone WAV has no samples')

        fixture = Path(__file__).resolve().parents[1] / 'tests/tools/fixtures/qemu-audio-dbus.c'
        cflags = shlex.split(subprocess.check_output(['pkg-config', '--cflags', 'gio-unix-2.0'], text=True))
        libs = shlex.split(subprocess.check_output(['pkg-config', '--libs', 'gio-unix-2.0'], text=True))
        subprocess.run(['cc', '-std=c17', '-O2', *cflags, str(fixture), *libs, '-o', str(self.program)], check=True)
        self.env = os.environ.copy()
        try:
            self.bus = subprocess.Popen(['dbus-daemon', '--session', '--nofork', '--address=unix:tmpdir=/tmp',
                                         '--print-address=1'], stdout=subprocess.PIPE, text=True)
            if not select.select([self.bus.stdout], [], [], 5)[0]:
                raise RuntimeError('Private audio D-Bus did not start')
            address = self.bus.stdout.readline().strip()
            if not address:
                raise RuntimeError('Private audio D-Bus did not publish an address')
            self.env['DBUS_SESSION_BUS_ADDRESS'] = address
        except BaseException:
            self.close()
            raise

    @staticmethod
    def args():
        return ['-display', 'dbus,audiodev=snd0', '-audiodev',
                'dbus,id=snd0,in.frequency=48000,in.channels=2,in.format=s16,'
                'out.frequency=48000,out.channels=2,out.format=s16',
                '-device', 'intel-hda', '-device', 'hda-micro,audiodev=snd0']

    def start(self):
        if self.wav:
            self.wav.write_bytes(b'')
        with self.log.open('w') as log:
            self.peer = subprocess.Popen([str(self.program), str(self.input), str(self.output) if self.wav else '-'],
                                         env=self.env, stdout=subprocess.PIPE, stderr=log, text=True)
        if not select.select([self.peer.stdout], [], [], 15)[0] or self.peer.stdout.readline().strip() != 'ready':
            raise RuntimeError(f'QEMU D-Bus audio peer did not register, see {self.log}')

    def close(self):
        stop(self.peer)
        stop(self.bus)
        if self.wav and self.peer and self.peer.returncode == 0 and self.output.is_file() and self.output.stat().st_size:
            with self.output.open('rb') as captured, wave.open(str(self.wav), 'wb') as wav:
                wav.setnchannels(2)
                wav.setsampwidth(2)
                wav.setframerate(48000)
                for chunk in iter(lambda: captured.read(1024 * 1024), b''):
                    wav.writeframesraw(chunk)
