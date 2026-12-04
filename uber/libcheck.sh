#!/bin/sh
# libcheck.sh DIR: run in a plain ubuntu:24.04 container.  Install only the
# libraries of a base desktop, then list each library that a binary or a
# shared library of DIR needs and the container does not have.  Fail if
# libspeechd is in the list: Tk loads it at run time.
set -e
dir=$1
apt-get update -qq
DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
  libx11-6 libwayland-client0 libwayland-cursor0 libwayland-egl1 libegl1 \
  libxkbcommon0 libfontconfig1 file > /dev/null
find "$dir" -type f | while read -r f; do
  file -b "$f" | grep -q ELF || continue
  ldd "$f" 2>/dev/null | awk -v f="${f#$dir/}" '/not found/ {print $1 "\t" f}'
done | sort -u > /tmp/missing.txt
echo "Libraries outside the base desktop:"
cut -f1 /tmp/missing.txt | sort | uniq -c
echo "Files that need them:"
cat /tmp/missing.txt
if grep -q speechd /tmp/missing.txt; then
  echo "error: a file still needs libspeechd"
  exit 1
fi
