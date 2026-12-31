# nova.iso as a disc (QEMU's SATA DVD drive), the only thing to start
# from: the same ISO must still start as a disc now that it is also a USB
# stick image (a GPT partition over the El Torito image)
DOC = 'nova.iso as a disc in a SATA DVD drive: NovaOS starts live from it, the installation disc'
TESTS = [
    Test('disc live boot', 'cmd /c echo cdboot-ok', [r'cdboot-ok'],
         boot_expect=[r'\[SETUP\] Running from the installation disc', r'novasetup: open, page 0']),
    # sound, Wi-Fi sign-in, the firewall and updates are services, which the live system has too
    Test('disc services', 'cmd /c "ping -n 6 127.0.0.1 >nul & sc query Audiosrv & sc query WlanSvc & sc query MpsSvc"',
         [r'(?s)Audiosrv.*?RUNNING.*?WlanSvc.*?RUNNING.*?MpsSvc.*?RUNNING'],
         boot_expect=[r'\[SVC\] Started 4 of 4 automatic services'], timeout=60),
]
