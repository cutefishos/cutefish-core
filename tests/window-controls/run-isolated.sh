#!/bin/bash
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
source_dir="$root"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/preload"

c++ -std=c++20 -fPIC -shared "$root/tests/window-controls/test_home.cpp" -o "$tmp/preload/test-home.so"
for harness in gtksettings_harness gtksettings_watch_harness; do
  c++ -std=c++20 -ffunction-sections -fdata-sections \
    -DCUTEFISH_GTK_CSS_DIR='"/usr/share/cutefish-services/gtk"' \
    -I"$source_dir" -I"$source_dir/cutefish-services" \
    -I/usr/include/cutefish-toolkit-base -I/usr/include/cutefish-toolkit -I/usr/include \
    "$root/tests/window-controls/$harness.cpp" \
    "$source_dir/cutefish-services/appearance/gtksettings.cpp" \
    "$source_dir/cutefish-services/log.cpp" \
    "$source_dir/common/gsettings_keyfile.cpp" \
    -Wl,--gc-sections -L/usr/lib/x86_64-linux-gnu -lcutefish-toolkit-base \
    -o "$tmp/$harness"
done

export CUTEFISH_TEST_HOME="$tmp/home"
export XDG_CONFIG_HOME="$tmp/home/.config"
export GSETTINGS_BACKEND=keyfile
mkdir -p "$XDG_CONFIG_HOME/cutefish" "$XDG_CONFIG_HOME/gtk-3.0" "$XDG_CONFIG_HOME/glib-2.0/settings"

for side in right left; do
  if [[ "$side" == right ]]; then expected=':minimize,maximize,close'; else expected='close,minimize,maximize:'; fi
  printf '%s\n' "$side" > "$XDG_CONFIG_HOME/cutefish/window-controls.conf"
  cat > "$XDG_CONFIG_HOME/gtk-3.0/settings.ini" <<'INI'
[Settings]
gtk-custom-key=preserve-me
gtk-decoration-layout=old-one
gtk-decoration-layout=old-two

[Other]
keep-this-group=preserve-me
INI
  CUTEFISH_TEST_HOME="$tmp/home" LD_PRELOAD="$tmp/preload/test-home.so" "$tmp/gtksettings_harness"
  python3 - "$XDG_CONFIG_HOME" "$expected" <<'PY'
import configparser, pathlib, sys
config = pathlib.Path(sys.argv[1])
expected = sys.argv[2]
gtk = configparser.ConfigParser(interpolation=None)
gtk.read(config / 'gtk-3.0/settings.ini')
assert gtk.get('Settings', 'gtk-decoration-layout') == expected
assert gtk.get('Settings', 'gtk-custom-key') == 'preserve-me'
assert gtk.get('Other', 'keep-this-group') == 'preserve-me'
assert sum(line.startswith('gtk-decoration-layout=') for line in (config / 'gtk-3.0/settings.ini').read_text().splitlines()) == 1
PY
  actual="$(gsettings get org.gnome.desktop.wm.preferences button-layout)"
  [[ "$actual" == "'$expected'" ]]
  printf 'PASS %s layout and user settings preservation\n' "$side"
done

for side in right left; do
  if [[ "$side" == right ]]; then previous=left; expected=':minimize,maximize,close'; else previous=right; expected='close,minimize,maximize:'; fi
  printf '%s\n' "$previous" > "$XDG_CONFIG_HOME/cutefish/window-controls.conf"
  CUTEFISH_TEST_HOME="$tmp/home" LD_PRELOAD="$tmp/preload/test-home.so" "$tmp/gtksettings_harness"
  ready="$tmp/ready-$side"
  CUTEFISH_TEST_HOME="$tmp/home" CUTEFISH_TEST_READY="$ready" LD_PRELOAD="$tmp/preload/test-home.so" \
    "$tmp/gtksettings_watch_harness" & watcher_pid=$!
  for attempt in {1..300}; do [[ -e "$ready" ]] && break; sleep 0.01; done
  [[ -e "$ready" ]]
  printf '%s\n' "$side" > "$XDG_CONFIG_HOME/cutefish/window-controls.conf"
  wait "$watcher_pid"
  actual="$(gsettings get org.gnome.desktop.wm.preferences button-layout)"
  [[ "$actual" == "'$expected'" ]]
  printf 'PASS file watcher %s layout\n' "$side"
done
