#!/bin/bash
# release.sh VERSION DIR: what goes with a release into DIR: the disk image, packed, the source of GRUB, which is on it
# (from DIR/source), and their checksums. The source of gem4x86 itself is the tag.
set -e
cd "$(dirname "$0")/.."
v=$1 d=$2
[ -z "$(git status --porcelain)" ] || { echo "there are changes that are not committed"; exit 1; }
[ -f "$d/source/README.txt" ] || { echo "no source of GRUB in $d/source"; exit 1; }
make -s image
cp build/gem4x86.img "$d/gem4x86-$v.img"
(cd "$d"; rm -f "gem4x86-$v.img.zip"; zip -q9 "gem4x86-$v.img.zip" "gem4x86-$v.img"; tar -cf "gem4x86-$v-grub-source.tar" source
 sha256sum "gem4x86-$v.img.zip" "gem4x86-$v-grub-source.tar" > "gem4x86-$v.sha256"; ls -la)
git log -1 --format="from %h"
