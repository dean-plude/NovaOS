# curl.exe and wget.exe (userland/programs/curl.c, wget.c) against
# tools/h2server.js: a page printed, a redirect left alone and followed, a
# form sent, a file saved whole, and curl's exit codes for an HTTP error, a
# closed port and a certificate nobody trusts
DOC = '`curl` and `wget` (pages, redirects, POST, saving, exit codes)'
WEB, TLS = 'http://10.0.2.2:18080', 'https://10.0.2.2:18443'
TESTS = [
    Test('curl', f'curl {WEB}/hello', [r'Hello over HTTP/1\.1']),
    Test('curl redirect', f'curl -i {WEB}/redirect', [r'HTTP/1\.1 302', r'(?i)location: /hello']),
    Test('curl follows', f'curl -sL {WEB}/redirect', [r'Hello over HTTP/1\.1']),
    Test('curl posts', f'curl -d name=nova -d n=2 {WEB}/echo', [r'echo: name=nova&n=2']),
    Test('curl saves', rf'cmd /c "curl -fsS -o C:\Downloads\big.bin {WEB}/big && dir C:\Downloads\big.bin"', [r'300,000']),
    Test('curl fails on 404', f'curl -fsS {WEB}/nothing-here', [r'curl: \(22\) The requested URL returned error: 404'], exit_code=22),
    Test('curl refused', 'curl http://10.0.2.2:9/', [r'curl: \(7\) '], exit_code=7),
    Test('curl untrusted', f'curl {TLS}/hello', [r'curl: \(60\) '], exit_code=60),
    Test('curl -k HTTP/2', f'curl -k {TLS}/hello', [r'Hello over HTTP/2']),
    Test('wget', f'wget {WEB}/redirect', [r'awaiting response\.\.\. 200', r'Saved \d+ bytes to C:\\Downloads\\redirect']),
    Test('wget 404', f'wget {WEB}/nothing-here', [r'awaiting response\.\.\. 404'], exit_code=8),
]
