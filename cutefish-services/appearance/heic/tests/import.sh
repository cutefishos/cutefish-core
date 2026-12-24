#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Offline generated HEIC integration checks. No image fixtures or network needed.
set -eu
cli=$1; fixture=$2; jpeg=$3
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
home="$tmp/user data"; store="$home/backgrounds/cutefish/user/medusa-heic"
run(){ "$cli" --data-home "$home" "$1"; }
mustfail(){ if "$@" >"$tmp/out" 2>"$tmp/err"; then echo "unexpected success: $*" >&2; exit 1; fi; test ! -s "$tmp/out"; }
record(){ printf '%b\n' "$2" | grep -Fx -f - "$1" >/dev/null; }
for mode in h24 solar apr mixed xml static rotated; do
    file="$tmp/$mode.heic"; "$fixture" "$mode" "$file"
    c=$(run "$file"); test -s "$c" && test "$(basename "$c")" = cover.jpg
    d=$(dirname "$c"); asset="$d/asset.tsv"; hex=$(basename "$d"); test "$(dirname "$d")" = "$store"
    test "$(printf %s "$hex" | wc -c)" -eq 64 && test "$(cat "$d/.medusa-heic-v1")" = "$hex"
    test "$(stat -c %a "$d")" = 700 && test "$(stat -c %a "$store")" = 700
    record "$asset" 'MEDUSA_HEIC\t1';record "$asset" 'd\t1';record "$asset" 'v\t2\tstill-0002.jpg'
    record "$asset" "n\t$mode.heic"; cmp "$c" "$d/still-0001.jpg"
    case "$mode" in
        rotated) w=64;h=96 ;;
        *) w=96;h=64 ;;
    esac
    for i in 0 1 2; do "$jpeg" "$d/still-000$i.jpg" "$w" "$h" "$i";done
    case "$mode" in h24|mixed|xml) record "$asset" 't\t0\t2';record "$asset" 't\t0.25\t0';record "$asset" 't\t0.75\t1';; esac
    case "$mode" in solar|mixed) record "$asset" 's\t-15\t270\t2';record "$asset" 's\t45\t90\t1';; esac
    case "$mode" in apr|solar|mixed) record "$asset" 'a\tlight\t0';record "$asset" 'a\tdark\t2';; esac
    if [ "$mode" = static ];then test "$(wc -l <"$asset")" -eq 6;fi
done
# Original bytes determine identity; a renamed source does not rename a saved asset.
cp "$tmp/h24.heic" "$tmp/renamed.input"; first=$(run "$tmp/h24.heic")
test "$(run "$tmp/renamed.input")" = "$first"
rm "$first"; test "$(run "$tmp/renamed.input")" = "$first"; test -s "$first"
# Concurrent publication of the same input via separate processes is idempotent.
"$fixture" h24 "$tmp/race.heic"
racehome="$tmp/race"; "$cli" --data-home "$racehome" "$tmp/race.heic" >"$tmp/a" & p1=$!
"$cli" --data-home "$racehome" "$tmp/race.heic" >"$tmp/b" & p2=$!
wait "$p1"; wait "$p2";cmp "$tmp/a" "$tmp/b";test -s "$(cat "$tmp/a")"
# Reject corrupt, inappropriate and invalid metadata; previous installation survives.
before=$(find "$store" -name asset.tsv | wc -l)
for kind in bad-index bad-xmp bad-conflict; do "$fixture" "$kind" "$tmp/$kind.heic";mustfail run "$tmp/$kind.heic";done
head -c 40 "$tmp/h24.heic" >"$tmp/cut.heic";mustfail run "$tmp/cut.heic"
cp "$first" "$tmp/not-a-heic.heic";mustfail run "$tmp/not-a-heic.heic"
mkfifo "$tmp/fifo";mustfail run "$tmp/fifo"
ln -s "$tmp/h24.heic" "$tmp/link";mustfail run "$tmp/link"
test "$before" = "$(find "$store" -name asset.tsv | wc -l)"
test -z "$(find "$store" -name '.import-*' -print -quit)"
# Damaged marked directories with unrelated contents must not be removed for repair.
d=$(dirname "$first");rm "$first";printf retained >"$d/unowned";mustfail run "$tmp/h24.heic";test "$(cat "$d/unowned")" = retained
echo "OK: 7 real HEIC modes, logical RGB indices, orientation, primary, binary/XML Apple metadata, concurrent import, limits and atomic failure"
