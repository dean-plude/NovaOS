# oledlgtest: oledlg's Insert Object dialog (OleUIInsertObjectW and A)
# and Paste Special dialog (OleUIPasteSpecialW and A).
# The object type list (classes with an Insertable key, and classes a
# ProgID marks insertable, less the caller's exclusions), Create New and
# Create from File with the chosen class or file handed back, a missing
# file keeping the dialog open, the Link check box, the hook seeing the
# caller's structure, IOF_CREATENEWOBJECT's E_NOTIMPL and the argument
# checks; Paste Special's lists for Paste and Paste Link and its choice
# handed back, over a data object of its own and the clipboard's.
# Elevated: the test classes go in HKEY_CLASSES_ROOT.  64- and 32-bit.
DOC = '`oledlgtest` (the Insert Object dialog: insertable classes, Create New, Create from File, the hook, the ANSI version, the argument checks; the Paste Special dialog: Paste and Paste Link lists, the clipboard; 64- and 32-bit)'
TESTS = [
    Test('oledlgtest x64', 'oledlgtest', [r'oledlgtest: \d+ passed, 0 failed \(64-bit\)'], timeout=120, elevated=True),
    Test('oledlgtest x86', r'C:\Programs\x86\oledlgtest.exe', [r'oledlgtest: \d+ passed, 0 failed \(32-bit\)'], timeout=120, elevated=True),
]
