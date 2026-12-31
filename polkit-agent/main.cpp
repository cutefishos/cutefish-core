// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "polkitagentlistener.h"

#include "base/dbus.h"
#include "base/i18n.h"
#include "ui/application.h"

int main(int argc, char *argv[])
{
    cutefish::ui::Application::setDeferredGpu(true);
    cutefish::ui::Application app(argc, argv);
    app.setApplicationId("cutefish-polkit-agent");
    cutefish::i18n::setDomain("cutefish-core");

    PolKitAgentListener listener(cutefish::base::dbus::Connection::system());

    if (!listener.registerAgent("/org/cutefish/PolicyKit1/AuthenticationAgent"))
        return -1;

    return app.run();
}
