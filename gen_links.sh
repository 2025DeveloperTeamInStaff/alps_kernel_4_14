#!/bin/sh
# Recreate the in-repo header shim farm (allinc/) and the sibling shims that
# the MTK tree needs because several sources use bare "foo.h" includes.
set -e
cd "$(dirname "$0")"
mkdir -p allinc
while IFS="$(printf '\t')" read -r name target; do
    [ -n "$name" ] || continue
    mkdir -p "allinc/$(dirname "$name")"
    ln -sfn "$target" "allinc/$name"
done < allinc.manifest
while IFS="$(printf '\t')" read -r name target; do
    [ -n "$name" ] || continue
    ln -sfn "$target" "$name"
done < shims.manifest
# keep the generated root shims out of `git status` (they live in .git/info/exclude)
if [ -d .git ]; then
    sed -e 's#^#/#' shims.manifest | cut -f1 > /tmp/shims_ignore.$$
    sort -u /tmp/shims_ignore.$$ >> .git/info/exclude
    rm -f /tmp/shims_ignore.$$
fi
echo "links: $(find allinc -type l | wc -l) in allinc, $(wc -l < shims.manifest) at root"
