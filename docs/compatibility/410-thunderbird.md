program: **Thunderbird 158** (App Store; 64-bit, Mozilla's Gecko)
kind: program
rating: Bronze
works: Installs from the App Store (Mozilla's full installer, unpacked) and opens an e-mail message (`.eml`) in its own window: sender, recipient, date, subject and text ([history](history/2026-10-14-thunderbird.md)); with a POP3 account, asks for its password, downloads the mail and lists it in the Inbox ([history](history/2026-12-22-thunderbird-pop3.md))
problems: With its new-mail alert shown as a Windows notification (the default), it crashes right after downloading mail; the test shows the alert in Thunderbird's own window instead. IMAP, sending mail and an encrypted connection are not checked; its main window stays empty without an account
checked: nightly corpus ([`954-thunderbird.py`](../tests/appcorpus/954-thunderbird.py), [`955-thunderbird-mail.py`](../tests/appcorpus/955-thunderbird-mail.py))
