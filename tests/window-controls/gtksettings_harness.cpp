#include "cutefish-services/appearance/gtksettings.h"

int main()
{
    GtkSettings settings;
    settings.fontFamily = "Test Sans";
    settings.fontPointSize = 9;
    settings.iconTheme = "Test Icons";
    settings.cursorTheme = "Test Cursor";
    settings.cursorSize = 24;
    writeGtkSettings(settings);
}
