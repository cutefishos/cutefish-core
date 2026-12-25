#include "base/event_loop.h"
#include "base/file.h"
#include "base/file_watcher.h"
#include "base/paths.h"

#include "cutefish-services/appearance/gtksettings.h"

#include <chrono>
#include <cstdlib>

int main()
{
    using namespace cutefish::base;

    EventLoop loop;
    const std::string controlsPath = paths::cutefishConfig("window-controls");
    FileWatch watch = FileWatch::file(controlsPath, [&] {
        GtkSettings settings;
        settings.fontFamily = "Test Sans";
        settings.iconTheme = "Test Icons";
        settings.cursorTheme = "Test Cursor";
        writeGtkSettings(settings);
        loop.quit(0);
    }, &loop);
    if (!watch.isActive())
        return 2;

    const char *readyPath = std::getenv("CUTEFISH_TEST_READY");
    if (!readyPath || !file::writeAtomically(readyPath, "ready\n"))
        return 3;

    loop.startTimer(std::chrono::seconds(3), false, [&] { loop.quit(1); });
    return loop.run();
}
