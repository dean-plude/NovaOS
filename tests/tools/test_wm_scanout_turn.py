"""Run the scanout arbiter worker against native scheduler and driver stubs."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmScanoutTurnTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_gl_scene_software_first(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_gl_software_first'
            subprocess.run(['cc', '-O2', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            '-I', str(ROOT / 'include'), '-DNOVA_WM_SCENE_TEST', '-DNOVA_WM_GL_SCANOUT_DIAG',
                            '-DNOVA_WM_GL_SCENE_DIAG', '-DNOVA_WM_GL_SOFTWARE_FIRST',
                            str(ROOT / 'kernel/um/um_scanout_turn.c'),
                            str(ROOT / 'tests/host/wm_scanout_turn.c'), '-o', str(exe)], check=True)
            for scenario in ('no-cap', 'bad-context', 'protected-context', 'ready'):
                with self.subTest(scenario=scenario):
                    subprocess.run([str(exe), scenario], check=True)

    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_gl_scene_waits_for_receipt_and_revokes_pending_frames(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_gl_scene'
            subprocess.run(['cc', '-O2', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            '-I', str(ROOT / 'include'),
                            '-DNOVA_WM_SCENE_TEST', '-DNOVA_WM_GL_SCANOUT_DIAG', '-DNOVA_WM_GL_SCENE_DIAG',
                            str(ROOT / 'kernel/um/um_scanout_turn.c'),
                            str(ROOT / 'tests/host/wm_scanout_turn.c'), '-o', str(exe)], check=True)
            for scenario in ('no-cap', 'failed-frontier', 'upload-error', 'queued', 'unstaged',
                             'bidirectional', 'second-protected'):
                with self.subTest(scenario=scenario):
                    subprocess.run([str(exe), scenario], check=True)

    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_worker_handoff_and_fresh_bitmap(self):
        with tempfile.TemporaryDirectory() as d:
            for profile in ('NOVA_WM_SCENE_TEST', 'NOVA_WM_SCANOUT_DIAG'):
                with self.subTest(profile=profile):
                    exe = Path(d) / 'wm_scanout_turn'
                    subprocess.run(['cc', '-O2', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                                    '-I', str(ROOT / 'include'), f'-D{profile}',
                                    str(ROOT / 'kernel/um/um_scanout_turn.c'),
                                    str(ROOT / 'tests/host/wm_scanout_turn.c'), '-o', str(exe)], check=True)
                    subprocess.run([str(exe)], check=True)
                    if profile == 'NOVA_WM_SCANOUT_DIAG':
                        subprocess.run([str(exe), 'reject'], check=True)
                    else:
                        for scenario in ('no-cap', 'bad-context', 'protected-context', 'ready',
                                         'native-recovery', 'resume', 'resume-legacy-write',
                                         'resume-rebound', 'resume-unverified', 'resume-owned',
                                         'resume-other-account', 'late-upload',
                                         'late-upload-unverified', 'late-upload-expired'):
                            with self.subTest(scenario=scenario):
                                subprocess.run([str(exe), scenario], check=True)


if __name__ == '__main__':
    unittest.main()
