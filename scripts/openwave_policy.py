from pathlib import Path

VERSION_FILE = Path(__file__).resolve().parents[1] / 'userspace/security/selinux/policy-version'
MINIMUM = 15
MAXIMUM = 35


def policy_version():
    text = VERSION_FILE.read_text().strip()
    if not text.isdigit() or not MINIMUM <= int(text) <= MAXIMUM:
        raise SystemExit(f'Invalid SELinux policy version {text!r} in {VERSION_FILE}')
    return int(text)


def policy_name():
    return f'policy.{policy_version()}'


def policy_relative():
    return f'etc/selinux/openwave/policy/{policy_name()}'
