DOC = ('D3DKMT legacy Render reaches DxgkDdiRender, Patch and SubmitCommand, '
       'then QEMU EDU moves the physical command data in both directions '
       'and the scheduler retires a fence after real line interrupts')

TESTS = [
    Test('wddmphys test signing', r'reg add HKLM\SYSTEM\CurrentControlSet\Control\NovaOS /v TestSigning /t REG_DWORD /d 1 /f',
         [r'completed successfully'], settle=2, elevated=True),
    Test('wddmphys restart', 'shutdown /r /t 0', [r'\[NT\] Test signing on'], reboot=True),
    Test('wddmphys install', r'pnputil /add-driver C:\Tests\WddmPhys\wddmphys.inf /install',
         [r'Driver package installed on device: PCI\\VEN_1234&DEV_11E8',
          r'\[DXGK\] WddmPhys: scheduler running, 1 node\(s\), interrupt connected',
          r'\[DXGK\] WddmPhys: confined QEMU EDU physical render fixture available'],
         settle=3),
    Test('wddmphys render', 'kmttest physical',
         [r'\[DbgPrint\] wddmphys: patched 4 system DMA bytes for fence 1',
          r'\[DbgPrint\] wddmphys: EDU bus-master DMA round trip verified at fence 1',
          r'kmttest physical: \d+ passed, 0 failed']),
]
