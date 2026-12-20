# httpapitest: the HTTP Server API (httpapi.dll), the way .NET's
# HttpListener drives it, against requests sent with Winsock over
# 127.0.0.1 (HandBrake's worker process and OAuth sign-ins that wait on
# a loopback address listen this way)
DOC = '`httpapitest` (httpapi.dll: a URL group bound to a request queue, a request given back for a bigger buffer, the raw and cooked URL, headers, addresses and body, responses in one and two parts, a request received through a completion port on a kept-alive connection, a chunked body read with `HttpReceiveRequestEntityBody`, a 404 for a path no prefix covers, closing the queue under a waiting receive), 64- and 32-bit'
TESTS = [
    Test('httpapitest', 'httpapitest', [r'httpapitest: \d+ passed, 0 failed']),
    Test('httpapitest x86', r'C:\Programs\x86\httpapitest.exe', [r'httpapitest: \d+ passed, 0 failed']),
]
