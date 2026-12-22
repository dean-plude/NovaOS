program: **Thunderbird 158** (App Store; 64-bit, Mozilla's Gecko)
kind: program
rating: Silver
works: Installs from the App Store (Mozilla's full installer, unpacked) and opens an e-mail message (`.eml`) in its own window: sender, recipient, date, subject and text ([history](history/2026-10-14-thunderbird.md)); with a POP3 account, asks for its password, downloads the mail and lists it in the Inbox, with its new-mail notification ([history](history/2026-12-22-thunderbird-pop3.md), [notification fix](history/2026-12-22-toast-sta-events.md))
problems: IMAP, sending mail and an encrypted connection are not checked; its main window stays empty without an account
checked: nightly corpus ([`954-thunderbird.py`](../tests/appcorpus/954-thunderbird.py), [`955-thunderbird-mail.py`](../tests/appcorpus/955-thunderbird-mail.py))
