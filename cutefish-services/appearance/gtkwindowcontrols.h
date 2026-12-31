// SPDX-FileCopyrightText: 2026 Jordi Gomez <gnugomez@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#ifndef GTKWINDOWCONTROLS_H
#define GTKWINDOWCONTROLS_H

#include <string>

// Where the window controls' stylesheet and images live.
std::string gtkWindowControlsDirectory();

// The stylesheet that puts the images on GTK's own title bar buttons, for `gtk` 3 or 4.
std::string gtkWindowControlsCss(int gtk, bool colored);
std::string gtkWindowControlsCssName(int gtk);

// Renders the compositor's window controls into `directory` with a stylesheet for each GTK.
// Files whose contents are unchanged are left alone, so running GTK clients don't reload them.
bool writeGtkWindowControls(const std::string &directory, bool darkMode, bool colored);

#endif
