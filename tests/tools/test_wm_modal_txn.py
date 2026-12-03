#!/usr/bin/env python3
"""Compile and exercise the shared modal targeting policy on the host."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmModalTxnTests(unittest.TestCase):
    def test_modal_equivalence_and_single_apply(self):
        with tempfile.TemporaryDirectory() as temporary:
            executable = Path(temporary) / 'wm_modal_txn'
            sources = ('kernel/wm/modal_txn.c', 'kernel/wm/stack_policy.c',
                       'tests/host/wm_frame_metrics.c',
                       'kernel/wm/geometry_txn.c', 'kernel/wm/geometry.c',
                       'tests/host/wm_modal_txn.c')
            subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            *sources, '-o', str(executable)], cwd=ROOT, check=True)
            subprocess.run([str(executable)], check=True)


if __name__ == '__main__':
    unittest.main()
