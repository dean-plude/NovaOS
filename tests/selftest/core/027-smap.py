# The processor guards supervisor accesses to user pages; system calls still
# reach them through the audited user-copy helpers.
DOC = '`smap` (SMEP and SMAP are enabled when the processor supports them)'
TESTS = [
    Test('smap', 'sectest', [r'sectest: \d+ passed, 0 failed'],
         boot_expect=[r'\[PAGING\] SMEP enabled', r'\[PAGING\] SMAP enabled']),
]
