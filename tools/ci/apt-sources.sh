#!/usr/bin/env bash
# Drop the runner image's third-party apt sources before `apt-get update`. NovaOS's CI installs only
# Ubuntu packages, but the image preconfigures packages.microsoft.com (and others), and when that
# server answers "403 Forbidden" the whole update fails and the job (a corpus shard, say) dies before
# any test runs (main nightly 924 and 929, 12-16). Ubuntu's own sources stay untouched.
set -u
shopt -s nullglob
for f in /etc/apt/sources.list.d/*; do
    case "$f" in *.list|*.sources) ;; *) continue ;; esac
    if grep -qiE 'packages\.microsoft\.com|microsoft' "$f" 2>/dev/null; then
        echo "apt-sources: removing $f" >&2
        sudo rm -f "$f"
    fi
done
