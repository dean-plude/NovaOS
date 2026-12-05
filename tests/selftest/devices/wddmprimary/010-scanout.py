DOC = ('a full WDDM 1.3 miniport on QEMU standard VGA, with a CPU-visible '
       'shared primary and a DISPI scanout based at a nonzero VRAM offset')

VGA_ID = '"PCI\\VEN_1234&DEV_1111"'
TESTS = [
    Test('wddmprimary test signing', r'reg add HKLM\SYSTEM\CurrentControlSet\Control\NovaOS /v TestSigning /t REG_DWORD /d 1 /f',
         [r'completed successfully'], settle=2, elevated=True),
    Test('wddmprimary restart', 'shutdown /r /t 0', [r'\[NT\] Test signing on'], reboot=True),
    Test('wddmprimary prepare firmware mode', 'disptest 800 600',
         [r'ChangeDisplaySettings: 0', r'current 800 x 600'], settle=3),
    Test('wddmprimary install', r'pnputil /add-driver C:\Tests\WddmPrimary\wddmprimary.inf /install',
         [r'Driver package installed on device: PCI\\VEN_1234&DEV_1111',
          r'\[DXGK\] WddmPrimary: started, 1 source\(s\), 1 output\(s\), WDDM 1\.3',
          r'\[DbgPrint\] wddmprimary: scanout \d+x\d+ pitch \d+ offset [1-9a-f][0-9a-f]*'],
         settle=3),
    Test('wddmprimary ownership', 'pnputil /enum-devices /deviceid ' + VGA_ID,
         [r'Status: +Started', r'Driver Name: +WddmPrimary'],
         boot_expect=[r'\[DISPLAY\] WddmPrimary \(a Windows display driver\) drives .*: \d+x\d+, \d+ mode\(s\)']),
    Test('wddmprimary switch modes', 'disptest 1024 768',
         [r'ChangeDisplaySettings: 0', r'current 1024 x 768',
          r'\[DbgPrint\] wddmprimary: scanout 1024x768 pitch 4096 offset [1-9a-f][0-9a-f]*'],
         settle=3),
    Test('wddmprimary disable', 'pnputil /disable-device /deviceid ' + VGA_ID,
         [r'Device disabled successfully',
          r'\[DbgPrint\] wddmprimary: desktop pixels reached primary offset [1-9a-f][0-9a-f]*',
          r'\[DISPLAY\] WddmPrimary gave the screen back: Bochs VBE at 1024x768'],
         settle=3),
]
