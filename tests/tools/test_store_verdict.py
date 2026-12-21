"""The App Store's outcome line for a corpus test's install, read from the
serial log; no VM required."""
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
from selftest import store_verdict


class FakeNova:
    """A serial log that is all there at once, and a QEMU still running"""
    def __init__(self, text):
        self.sr = SimpleNamespace(read_new=lambda: '')
        self.q = SimpleNamespace(poll=lambda: None)
        self.text = text


def judge(text, name='Git Extensions', expect=()):
    t = SimpleNamespace(store=name, timeout=1, expect=list(expect))
    return store_verdict(FakeNova(text), t, text)[0]


class StoreVerdictTests(unittest.TestCase):
    def test_installed(self):
        self.assertIsNone(judge('[STORE] Git Extensions: Installed\r\n'))

    def test_failure_is_reported(self):
        self.assertEqual(judge('[STORE] Git Extensions: Failed: no network connection\r\n'),
                         'Failed: no network connection\r')

    def test_requirements_line_is_not_the_outcome(self):
        log = ('[STORE] Git Extensions: needs 3 more first\r\n'
               '[STORE] .NET Runtime 10: Installed\r\n'
               '[STORE] .NET Desktop Runtime 10: Installed\r\n'
               '[STORE] Git: Installed\r\n'
               '[STORE] Git Extensions: Installed\r\n')
        self.assertIsNone(judge(log))

    def test_requirements_line_alone_is_no_outcome_yet(self):
        self.assertIn('no outcome', judge('[STORE] Git Extensions: needs 3 more first\r\n'))


if __name__ == '__main__':
    unittest.main()
