## Thunderbird gets mail from a POP3 account

The app corpus had only opened a saved `.eml` file in Thunderbird. No
test had a mail account, because there was no mail server.

The corpus now runs a POP3 mailbox on the host, at 10.0.2.2 on QEMU's
user network, with one account and one message, the corpus's
`hello.eml`. A new test starts Thunderbird with a profile that holds a
POP3 account for it. Thunderbird asks for the account's password, which
the test types in, then downloads the message and lists it in the
Inbox, unread, with its sender, date and subject.

Thunderbird stays Bronze for now. By default it announces new mail with
a Windows notification, and with that on it crashes, at a breakpoint in
`xul.dll`, right after downloading the message. With its new-mail alert
in its own window instead, it doesn't. The test uses its own window
until the notification crash is fixed.
