# Window control layout checks

Run `tests/window-controls/run-isolated.sh` from any directory. It compiles
small harnesses against `gtksettings.cpp` and checks both saved positions,
GTK3 and GSettings output, preservation of unrelated GTK settings, and
immediate updates after the preference file changes.

The check uses a temporary home directory and removes it on exit. It needs the
Cutefish Toolkit base development files, a C++20 compiler, Python 3, and the
GNOME `org.gnome.desktop.wm.preferences` GSettings schema.
