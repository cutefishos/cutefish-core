#include "gtksettings.h"

#include <algorithm>
#include <filesystem>
#include <vector>

#include "base/file.h"
#include "base/paths.h"
#include "base/settings.h"
#include "base/strings.h"
#include "base/url.h"
#include "common/gsettings_keyfile.h"
#include "log.h"

using namespace cutefish::base;
using namespace cutefish::base::strings;
namespace gsettings = cutefish::core::gsettings;
namespace fs = std::filesystem;

static std::string gtk3SettingsIniPath()
{
    return paths::configHome() + "/gtk-3.0/settings.ini";
}

static void writeGtkAccentCss(const std::string &gtkDir, const std::string &accentColor)
{
    const std::string path = paths::configHome() + '/' + gtkDir + "/cutefish-colors.css";
    const std::string contents = "@define-color cutefish_accent " + accentColor + ";\n";
    if (const auto current = file::read(path); current && *current == contents)
        return;

    std::error_code error;
    fs::create_directories(fs::path(path).parent_path(), error);
    if (error || !file::writeAtomically(path, contents))
        CF_WARNING(services::log()) << "Cannot write" << path;
}

void writeGtkSettings(const GtkSettings &gtk)
{
    const std::string fontName = gtk.fontFamily + ' ' + number(gtk.fontPointSize, 'g', -1);
    // No Cutefish GTK theme ships; Adwaita's dark variant is what gtk-theme can switch to.
    const std::string gtkTheme = gtk.darkMode ? "Adwaita-dark" : "Adwaita";
    const bool subpixel = gtk.fontAntialias && gtk.fontRgba != "none";

    writeGtkAccentCss("gtk-3.0", gtk.accentColor);
    writeGtkAccentCss("gtk-4.0", gtk.accentColor);

    // Only GTK clients on Xwayland still read this, for every key the compositor's XSETTINGS
    // leaves out. On Wayland the keyfile below overrides every key the schema covers.
    {
        Settings settings(gtk3SettingsIniPath());
        for (const std::string &key : settings.childKeys())
            settings.remove(key);
        for (const std::string &group : settings.childGroups())
            settings.remove(group);
        settings.setValue("Settings/gtk-font-name", fontName);
        settings.setValue("Settings/gtk-xft-antialias", gtk.fontAntialias ? 1 : 0);
        settings.setValue("Settings/gtk-xft-hinting", gtk.fontHintStyle != "hintnone" ? 1 : 0);
        settings.setValue("Settings/gtk-xft-hintstyle", gtk.fontHintStyle);
        settings.setValue("Settings/gtk-xft-rgba", subpixel ? gtk.fontRgba : std::string("none"));
        settings.setValue("Settings/gtk-application-prefer-dark-theme", gtk.darkMode);
        settings.setValue("Settings/gtk-icon-theme-name", gtk.iconTheme);
        settings.setValue("Settings/gtk-cursor-theme-name", gtk.cursorTheme);
        settings.setValue("Settings/gtk-cursor-theme-size", gtk.cursorSize);
        settings.setValue("Settings/gtk-enable-animations", gtk.animations);
        settings.setValue("Settings/gtk-theme-name", gtkTheme);
        settings.setValue("Settings/gtk-decoration-layout", "close,minimize,maximize:");
        settings.sync();
    }

    // GTK on Wayland ignores settings.ini for keys the schema covers and picks up keyfile
    // changes through GLib's file monitor.
    gsettings::writeGroup("org/gnome/desktop/interface", {
            {"font-name", fontName},
            {"font-antialiasing",
             std::string(!gtk.fontAntialias ? "none" : subpixel ? "rgba" : "grayscale")},
            // The schema's nicks are fontconfig's hintstyle constants without "hint".
            {"font-hinting", gtk.fontHintStyle.size() > 4 ? gtk.fontHintStyle.substr(4) : std::string()},
            {"font-rgba-order", subpixel ? gtk.fontRgba : std::string("rgb")},
            // "automatic" makes GTK 4 ignore the three keys above.
            {"font-rendering", std::string("manual")},
            {"gtk-theme", gtkTheme},
            {"color-scheme", std::string(gtk.darkMode ? "prefer-dark" : "default")},
            {"icon-theme", gtk.iconTheme},
            {"cursor-theme", gtk.cursorTheme},
            {"cursor-size", gtk.cursorSize},
            {"enable-animations", gtk.animations},
    });
    gsettings::writeGroup("org/gnome/desktop/wm/preferences", {
            {"button-layout", std::string("close,minimize,maximize:")},
    });
}

static void ensureGtkCssImports(const std::string &gtkDir)
{
    const std::string configDir = paths::configHome() + '/' + gtkDir;
    const std::vector<std::string> importLines = {
            "@import url(\"" + url::fromLocalFile(configDir + "/cutefish-colors.css") + "\");",
            "@import url(\"" + url::fromLocalFile(CUTEFISH_GTK_CSS_DIR "/" + gtkDir + ".css") + "\");",
    };

    std::string path = configDir + "/gtk.css";
    // Write through a symlinked gtk.css (dotfile managers) instead of replacing the link.
    std::error_code error;
    if (fs::is_symlink(path, error) && fs::exists(path, error)) {
        const fs::path target = fs::canonical(path, error);
        if (!error)
            path = target.string();
    }

    std::vector<std::string> lines;
    if (const auto contents = file::read(path))
        lines = split(*contents, '\n');
    while (!lines.empty() && lines.back().empty())
        lines.pop_back();

    // GTK drops an @import that follows any rule, so ours have to lead the file. Rewriting an
    // unchanged file would make every running GTK client reload its styles.
    if (lines.size() >= importLines.size()
        && std::equal(importLines.begin(), importLines.end(), lines.begin())
        && std::none_of(lines.begin() + importLines.size(), lines.end(), [&](const std::string& line) {
               return std::find(importLines.begin(), importLines.end(), line) != importLines.end();
           }))
        return;
    std::erase_if(lines, [&](const std::string& line) {
        return std::find(importLines.begin(), importLines.end(), line) != importLines.end();
    });
    lines.insert(lines.begin(), importLines.begin(), importLines.end());

    if (!file::writeAtomically(path, join(lines, "\n") + "\n"))
        CF_WARNING(services::log()) << "Cannot write" << path;
}

void ensureGtkCssImports()
{
    ensureGtkCssImports("gtk-3.0");
    ensureGtkCssImports("gtk-4.0");
}
