# icmptest: iphlpapi's ICMP echo requests (IcmpSendEcho and its kin), which
# .NET's Ping and network tools send; and the network commands as programs
# that cmd and scripts run too (ping.exe's exit code, ipconfig.exe through a
# pipe).  ping.exe itself is in 010-virtio-net.py
DOC = '`icmptest` (IcmpSendEcho, IcmpSendEcho2 with an event and an APC, a request nobody answers, several at once), 64- and 32-bit; `ping` and `ipconfig` from cmd'
TESTS = [
    Test('icmptest', 'icmptest', [r'icmptest: \d+ passed, 0 failed']),
    Test('icmptest x86', r'C:\Programs\x86\icmptest.exe', [r'icmptest: \d+ passed, 0 failed']),
    Test('ping from cmd', 'cmd /c "ping -n 1 10.0.2.2 && echo answered"', [r'Pinging 10\.0\.2\.2 with 32 bytes of data',
                                                                          r'Sent = 1, Received = 1, Lost = 0 \(0% loss\)', r'(?m)^answered']),
    Test('ping nobody', 'ping -n 1 -w 500 10.0.2.77', [r'Request timed out\.', r'Received = 0, Lost = 1 \(100% loss\)'], exit_code=1),
    Test('ipconfig piped', 'cmd /c "ipconfig | findstr IPv4"', [r'IPv4 Address[ .]*: 10\.0\.2\.15']),
]
