// SPDX-FileCopyrightText: 2026 Jordi Gomez <gnugomez@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "gtkwindowcontrols.h"

#include <cmath>
#include <filesystem>
#include <format>
#include <string_view>
#include <vector>

#include "base/file.h"
#include "base/paths.h"
#include "base/strings.h"
#include "ui/window_controls.h"

using namespace cutefish;
namespace fs = std::filesystem;

namespace {

constexpr int kButton = int(ui::window_controls::kButton);
// A control and the room the compositor leaves between two of them.
constexpr int kBox = int(ui::window_controls::kButton + ui::window_controls::kSpacing);
constexpr int kImage = int(ui::window_controls::kButton + 2 * ui::window_controls::kShadowMargin);

struct Kind
{
    std::string_view name; // GTK's style class.
    std::string_view artwork;
    bool maximized;
};

constexpr Kind kKinds[] = {
    {"close", "close", false},
    {"minimize", "minimize", false},
    {"maximize", "maximize", false},
    {"maximize", "restore", true},
};

struct ButtonState
{
    std::string_view name;
    std::string_view pseudo; // GTK's pseudo-classes for it.
    bool active;
    bool hovered;
    bool pressed;
};

constexpr ButtonState kStates[] = {
    {"normal", "", true, false, false},
    {"hover", ":hover", true, true, false},
    {"pressed", ":active", true, true, true},
    {"backdrop", ":backdrop", false, false, false},
    {"backdrop-hover", ":backdrop:hover", false, true, false},
    {"backdrop-pressed", ":backdrop:active", false, true, true},
};

std::string imageName(const Kind &kind, const ButtonState &state, int scale)
{
    return std::format("{}-{}{}.png", kind.artwork, state.name, scale > 1 ? "@2" : "");
}

std::vector<std::string> buttonSelectors(int gtk, const Kind &kind, std::string_view rowPseudo = {})
{
    const std::string name(kind.name);
    const std::string maximized = kind.maximized ? ".maximized " : "";
    if (gtk == 4)
        return {(kind.maximized ? "window.maximized " : "") + std::string("windowcontrols") + std::string(rowPseudo)
                + " > button." + name};
    return {maximized + "headerbar button.titlebutton." + name, maximized + ".titlebar button.titlebutton." + name};
}

std::string rule(const std::vector<std::string> &selectors, const std::string &body)
{
    return base::strings::join(selectors, ",\n") + " {\n" + body + "}\n";
}

bool writeIfChanged(const std::string &path, std::string_view contents)
{
    if (const auto current = base::file::read(path); current && *current == contents)
        return true;
    return base::file::writeAtomically(path, contents);
}

} // namespace

std::string gtkWindowControlsDirectory()
{
    return base::paths::dataHome() + "/cutefish/gtk-window-controls";
}

std::string gtkWindowControlsCssName(int gtk)
{
    return std::format("gtk-{}.0.css", gtk);
}

std::string gtkWindowControlsCss(int gtk, bool colored)
{
    std::vector<std::string> buttons;
    std::vector<std::string> images;
    for (const Kind &kind : kKinds) {
        if (kind.maximized)
            continue;
        for (const std::string &selector : buttonSelectors(gtk, kind)) {
            buttons.push_back(selector);
            images.push_back(selector + " image");
        }
    }

    std::string css = "/* Written by the appearance service: the compositor's window controls. */\n\n";
    // GTK 3's bar puts its own spacing between the buttons.
    css += rule(buttons, std::format("  min-width: {3}px;\n"
                                     "  min-height: {0}px;\n"
                                     "  padding: 0;\n"
                                     "  margin: {1};\n"
                                     "  border: none;\n"
                                     "  border-radius: 0;\n"
                                     "  outline: none;\n"
                                     "  box-shadow: none;\n"
                                     "  background-color: transparent;\n"
                                     "  background-position: center;\n"
                                     "  background-repeat: no-repeat;\n"
                                     "  background-size: {2}px {2}px;\n"
                                     "  transition: none;\n",
                                     // Centred in the shared stylesheet's 40px GTK 3 bar.
                                     kBox, gtk == 4 ? std::string("0") : std::format("{}px 0", (40 - kBox) / 2),
                                     kImage, gtk == 4 ? kBox : kButton));
    css += "\n" + rule(images, "  opacity: 0;\n");
    if (gtk == 4)
        css += "\n" + rule({"windowcontrols"}, "  border-spacing: 0;\n");

    for (const Kind &kind : kKinds) {
        for (const ButtonState &state : kStates) {
            std::vector<std::string> selectors;
            for (const std::string &selector : buttonSelectors(gtk, kind))
                selectors.push_back(selector + std::string(state.pseudo));
            // Colored controls all light up while the pointer is on the row; only GTK 4
            // gives the row a node to hover.
            if (gtk == 4 && colored && state.hovered && !state.pressed) {
                const std::string pseudo = state.active ? "" : ":backdrop";
                selectors.push_back(buttonSelectors(gtk, kind, ":hover").front() + pseudo);
            }
            const std::string body = std::format("  background-image: -gtk-scaled(url(\"{}\"), url(\"{}\"));\n",
                                                 imageName(kind, state, 1), imageName(kind, state, 2));
            css += "\n" + rule(selectors, body);
        }
    }
    return css;
}

bool writeGtkWindowControls(const std::string &directory, bool darkMode, bool colored)
{
    std::error_code error;
    fs::create_directories(directory, error);
    if (error)
        return false;

    bool written = true;
    for (const Kind &kind : kKinds) {
        for (const ButtonState &state : kStates) {
            ui::window_controls::State control;
            control.artwork = std::string(kind.artwork);
            control.colored = colored;
            control.dark = darkMode;
            control.active = state.active;
            control.hovered = state.hovered;
            control.pressed = state.pressed;
            for (const int scale : {1, 2}) {
                const auto png = ui::window_controls::render(control, scale).encodePng();
                written &= png && writeIfChanged(directory + "/" + imageName(kind, state, scale), *png);
            }
        }
    }
    for (const int gtk : {3, 4})
        written &= writeIfChanged(directory + "/" + gtkWindowControlsCssName(gtk), gtkWindowControlsCss(gtk, colored));
    return written;
}
