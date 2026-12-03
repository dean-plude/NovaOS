# wrtxmltest: the Windows Runtime's XML DOM (Windows.Data.Xml.Dom in
# msxml6.dll, over its MSXML DOM), as Firefox, Chromium and Electron build
# their notifications' content with it.  XmlDocument activates, loads a
# toast's XML, answers the DOM, XPath and the collection interfaces, builds
# and serializes nodes, applies XmlLoadSettings and reports a parse error.
DOC = '`wrtxmltest` (Windows.Data.Xml.Dom: XmlDocument over MSXML, 64- and 32-bit)'

TESTS = [
    Test('wrtxml x64', 'wrtxmltest', [r'wrtxmltest: \d+ passed, 0 failed']),
    Test('wrtxml x86', r'C:\Programs\x86\wrtxmltest.exe', [r'wrtxmltest: \d+ passed, 0 failed']),
]
