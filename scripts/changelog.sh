#!/bin/sh
# Rebuilds CHANGELOG.md from docs/releases/v*.md, newest release first. Run from anywhere: sh scripts/changelog.sh
set -eu
cd "$(dirname "$0")/.."
{
    printf '# ClipItTo changelog\n\nEvery release, newest first. Each one is also on its [GitHub release page](https://github.com/NiMiZ/ClipItTo/releases).\nThis file is made from `docs/releases/` by `scripts/changelog.sh`: edit those files, not this one.\n'
    for f in $(ls docs/releases/v*.md | sed 's|.*/v||; s|\.md$||' | sort -t. -k1,1nr -k2,2nr -k3,3nr); do
        printf '\n'
        # Release notes link to ../usage.md and ../../CHANGELOG.md: from the top folder those are docs/ and ./
        sed -e 's|](\.\./\.\./|](|g' -e 's|](\.\./|](docs/|g' -e 's|](\(v[0-9][0-9.]*\.md\))|](docs/releases/\1)|g' "docs/releases/v$f.md" | tr -d '\r'
    done
} > CHANGELOG.md
