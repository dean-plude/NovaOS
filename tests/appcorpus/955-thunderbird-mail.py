# Thunderbird 158 getting mail: installed from the App Store as in
# 954-thunderbird.py (with the same policies.json), then started with a
# profile in C:\Downloads\tb (-profile) whose prefs.js holds one POP3
# account, NovaOS mail: the corpus's mailbox on the host (tools/appcorpus.py's
# Pop3Server, 10.0.2.2 on QEMU's user network), signed in to as novaos in
# plain text, checked at start.  Thunderbird asks for the account's
# password, which is typed in, downloads the mailbox's one message
# (hello.eml), and lists it in the Inbox; the screenshot must match
# tests/reference/thunderbird (pop3).png.  Windowed; several processes of
# one executable.
import json, os, time

DOC = 'Thunderbird (gets mail from a POP3 account)'
CORE = r'C:\Programs\Mozilla Thunderbird\core'
PREFS = {
    'mail.accountmanager.accounts': 'account1,account2',
    'mail.accountmanager.defaultaccount': 'account1',
    'mail.accountmanager.localfoldersserver': 'server2',
    'mail.account.account1.identities': 'id1',
    'mail.account.account1.server': 'server1',
    'mail.account.account2.server': 'server2',
    'mail.identity.id1.fullName': 'Dean',
    'mail.identity.id1.useremail': 'dean@novaos.invalid',
    'mail.identity.id1.valid': True,
    'mail.server.server1.type': 'pop3',
    'mail.server.server1.name': 'NovaOS mail',
    'mail.server.server1.hostname': '10.0.2.2',
    'mail.server.server1.port': POP3_PORT,
    'mail.server.server1.userName': 'novaos',
    'mail.server.server1.socketType': 0,
    'mail.server.server1.authMethod': 3,             # (a password in plain text)
    'mail.server.server1.login_at_startup': True,
    'mail.server.server1.check_new_mail': True,
    'mail.server.server1.download_on_biff': True,
    'mail.server.server1.leave_on_server': True,
    'mail.server.server2.type': 'none',
    'mail.server.server2.name': 'Local Folders',
    'mail.server.server2.hostname': 'Local Folders',
    'mail.server.server2.userName': 'nobody',
    'offline.autoDetect': False,
    'mail.startup.enabledMailCheckOnce': True,
}


def settings(app, files, programs):
    """distribution\\policies.json beside thunderbird.exe (as in
    954-thunderbird.py), and the profile's prefs.js"""
    d = os.path.join(programs, 'Mozilla Thunderbird', 'core', 'distribution')
    os.makedirs(d, exist_ok=True)
    policies = {'policies': {
        'DisableAppUpdate': True, 'DisableTelemetry': True, 'DisableDefaultClientAgent': True,
        'Preferences': {
            'mail.provider.suppress_dialog_on_startup': {'Value': True, 'Status': 'locked'},
            'mail.shell.checkDefaultClient': {'Value': False, 'Status': 'locked'},
            'mail.rights.override': {'Value': True, 'Status': 'locked'},
            'mailnews.start_page.enabled': {'Value': False, 'Status': 'locked'},
            'datareporting.policy.dataSubmissionPolicyBypassNotification': {'Value': True, 'Status': 'locked'}}}}
    with open(os.path.join(d, 'policies.json'), 'w') as f:
        json.dump(policies, f, indent=2)
    profile = os.path.join(os.path.dirname(programs), 'Downloads', 'tb')
    os.makedirs(profile, exist_ok=True)
    with open(os.path.join(profile, 'prefs.js'), 'w', newline='\r\n') as f:
        for k, v in PREFS.items():
            f.write(f'user_pref({json.dumps(k)}, {json.dumps(v)});\n')


def get_mail(nova, echo):
    """The account's password, when Thunderbird asks for it; then the
    message comes down"""
    time.sleep(30)
    show_screen(nova, 'thunderbird (pop3)-password.png')     # (in the log: what asked for it)
    nova.qmp.type('novaos\n')
    for _ in range(60):
        if pop3_retrieved():
            break
        time.sleep(2)
    time.sleep(15)                      # (the message listed)
    return None if pop3_retrieved() else 'Thunderbird did not download the message'


APP = App('Thunderbird (POP3)', '158.0',
          'https://archive.mozilla.org/pub/thunderbird/releases/158.0/win64/en-US/Thunderbird%20Setup%20158.0.exe',
          'Thunderbird', [Test('install from the App Store', 'store install Thunderbird', store='Thunderbird',
                               timeout=1500),
                          # (its window is up well within the 60 s; the interaction waits for the prompt)
                          Test('get mail', rf'start "{CORE}\thunderbird.exe" -profile C:\Downloads\tb',
                               timeout=60)],
          unpack=settings, gui=True, store='Thunderbird', processes=True, interact=get_mail, pop3=True)
