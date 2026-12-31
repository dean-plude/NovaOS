# the firewall (kernel/net/wfp.c, kernel/net/firewall.c and the service,
# userland/programs/mpssvc.c): the question a new network waits with, as the
# tray's network icon opens it; firewalltest's
# filtering-platform and INetFwPolicy2 checks, with the inbound connections
# it asks for ("firewalltest: knock N") made from the host through QEMU's
# port forwarding (net4_boot: host 18190+N -> TCP 8190+N, 18290+N -> UDP
# 8290+N); then netsh advfirewall adding, showing and deleting a rule,
# with the service killed in between
import re
import socket
import threading
import time

DOC = '`firewalltest` (fwpuclnt: a dynamic session, sublayer, block and permit filters by weight, enumeration, an aborted transaction, application-id and UDP filters; hnetcfg INetFwPolicy2: inbound connections from the host dropped on a Public network until a rule allows them, rules switched off, per-profile rules, the network made Private, a profile switched off, block-all, an outbound block rule, the rules stored in FirewallRules), 64- and 32-bit; `netsh advfirewall`; the service killed and back with its rules; a new network\'s question'


def knock(n):
    """connect to the forwarded TCP port and send "knock N", and send the
    same as datagrams to the forwarded UDP port, for a few seconds (in a
    thread: the test reads on meanwhile)"""
    def tcp():
        try:
            s = socket.create_connection(('127.0.0.1', 18190 + n), timeout=3)
            s.sendall(b'knock %d\n' % n)
            time.sleep(5)
            s.close()
        except OSError:
            pass

    def udp():
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        for _ in range(15):
            try:
                u.sendto(b'knock %d\n' % n, ('127.0.0.1', 18290 + n))
            except OSError:
                pass
            time.sleep(0.4)
        u.close()

    def act(nova):
        threading.Thread(target=tcp, daemon=True).start()
        threading.Thread(target=udp, daemon=True).start()
    return act


state = {'why': 'the question was not asked for'}


def ask(nova):
    """what a click on the tray's network icon starts, on a network that is
    new (the static address before this left it and came back: the question
    still waits)"""
    def log():
        return open(nova.serial_path, 'rb').read().decode('latin-1')
    time.sleep(3)                                     # (the service looks at the network once a second)
    at = len(log())
    nova.run('start novasettings network /ask', 30)
    for _ in range(80):
        if re.search(r'\[FIREWALL\] asking whether this PC may be discoverable on "Network', log()[at:]):
            state['why'] = None
            break
        time.sleep(0.25)
    else:
        state['why'] = 'no question on the log'
    time.sleep(1)
    nova.qmp.key('alt', 'tab')                        # the keyboard back to the Terminal
    time.sleep(1)


KNOCKS = [(r'firewalltest: knock %d\b' % n, knock(n)) for n in range(1, 9)]

TESTS = [
    Test('firewall question', 'taskkill /f /im novasettings.exe', [r'SUCCESS: .*"novasettings\.exe"'], builtin=True,
         before=ask, check=lambda nova: state['why']),
    Test('firewalltest', 'firewalltest', [r'firewalltest: \d+ passed, 0 failed'], acts=KNOCKS, elevated=True,
         timeout=300, boot_expect=[r'\[FIREWALL\] \d+ rule\(s\); Domain on, Private on, Public on',
                                   r'\[FIREWALL\] new network "Network[^"]*" \S+: Public']),
    Test('firewalltest x86', r'C:\Programs\x86\firewalltest.exe', [r'firewalltest: \d+ passed, 0 failed'],
         acts=KNOCKS, elevated=True, timeout=300),
    Test('firewall netsh show currentprofile', 'netsh advfirewall show currentprofile',
         [r'Public Profile Settings:', r'State\s+ON', r'Firewall Policy\s+BlockInbound,AllowOutbound', r'Ok\.']),
    Test('firewall netsh add rule', 'netsh advfirewall firewall add rule name="Nova test" dir=in action=allow '
         'protocol=TCP localport=8080 profile=private,public', [r'Ok\.'], elevated=True),
    Test('firewall service killed', 'sudo taskkill /f /im mpssvc.exe', [r'SUCCESS: .*"mpssvc\.exe"'], builtin=True),
    Test('firewall netsh show rule', 'netsh advfirewall firewall show rule name="Nova test"',
         [r'Rule Name:\s+Nova test', r'Enabled:\s+Yes', r'Direction:\s+In', r'Profiles:\s+Private,Public',
          r'Protocol:\s+TCP', r'LocalPort:\s+8080', r'Action:\s+Allow']),
    Test('firewall netsh delete rule', 'netsh advfirewall firewall delete rule name="Nova test"',
         [r'Deleted 1 rule\(s\)\.'], elevated=True),
    Test('firewall netsh rule gone', 'netsh advfirewall firewall show rule name="Nova test"',
         [r'No rules match the specified criteria\.'], exit_code=1),
    Test('firewall netsh add rule refused', 'netsh advfirewall firewall add rule name="Nova refused" dir=in '
         'action=allow protocol=TCP localport=8081', [r'The requested operation requires elevation'],
         exit_code=1),
    Test('firewall netsh refused rule not there', 'netsh advfirewall firewall show rule name="Nova refused"',
         [r'No rules match the specified criteria\.'], exit_code=1),
]
