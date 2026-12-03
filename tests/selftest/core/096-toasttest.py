# toasttest: Windows.UI.Notifications' toasts (twinapi.appcore.dll): the manager's templates and notifiers, a
# toast's content, Tag, Group and SuppressPopup; a click on a shown toast raises Activated with its launch
# arguments, one left alone Dismissed (TimedOut), Hide Dismissed (ApplicationHidden), one with no text Failed;
# 64- and 32-bit (tools/selftest.py's core suite)
import time


def _click(nova):
    """Press and release the left button where the program put the pointer (over the tray, on the toast)"""
    nova.hmp('mouse_button 1')
    time.sleep(0.3)
    nova.hmp('mouse_button 0')
    time.sleep(0.3)


DOC = ('`toasttest` (Windows.UI.Notifications\' toasts: ToastNotificationManager\'s templates and notifiers, a '
       'ToastNotification\'s content, Tag, Group and SuppressPopup; a click on a shown toast raises Activated with '
       'its launch arguments, one left alone Dismissed with TimedOut, Hide Dismissed with ApplicationHidden for a '
       'toast shown and one waiting, a toast with no text Failed; 64- and 32-bit)')
_ACTS = [(r'toasttest: click the toast', _click)]
TESTS = [
    Test('toasttest', 'toasttest', [r'toasttest: \d+ passed, 0 failed \(64-bit\)'], acts=_ACTS, timeout=120),
    Test('toasttest x86', r'C:\Programs\x86\toasttest.exe', [r'toasttest: \d+ passed, 0 failed \(32-bit\)'], acts=_ACTS,
         timeout=120),
]
