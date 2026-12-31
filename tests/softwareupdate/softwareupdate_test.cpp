// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/dbus.h"
#include "base/event_loop.h"
#include "base/settings.h"
#include "softwareupdate/softwareupdate.h"
#include "support/wait.h"

using namespace cutefish::base;
using namespace std::chrono_literals;

static const char kPackageKit[] = "org.freedesktop.PackageKit";
static const char kPackageKitPath[] = "/org/freedesktop/PackageKit";

namespace {

struct Notice {
    uint32_t replacesId;
    std::string summary;
    std::string body;
    std::vector<std::string> actions;
};

using PackageEntry = std::tuple<uint32_t, std::string, std::string>;

// PackageKit, the notification server and the session, on a connection of
// their own, so every call crosses the bus. PackageKit is on the system bus,
// which the session bus stands in for.
class Fakes
{
public:
    Fakes()
        : m_bus(dbus::Connection::open(dbus::Connection::Bus::Session))
    {
        m_daemon = std::make_unique<dbus::Object>(m_bus.get(), kPackageKitPath, kPackageKit);
        m_daemon->addMethod("CreateTransaction", [this] { return createTransaction(); });
        m_daemon->addMethod("GetTransactionList", [this] {
            std::vector<dbus::ObjectPath> paths;
            if (!m_held.empty())
                paths.push_back({m_held});
            return paths;
        });
        EXPECT_TRUE(m_daemon->publish());

        m_notifications = std::make_unique<dbus::Object>(m_bus.get(), "/org/freedesktop/Notifications",
                                                         "org.freedesktop.Notifications");
        m_notifications->addMethod("Notify", "susssasa{sv}i", "u", [this](dbus::MethodCall &call) {
            std::string appName;
            uint32_t replacesId = 0;
            std::string icon;
            std::string summary;
            std::string body;
            std::vector<std::string> actions;
            dbus::VariantMap hints;
            int32_t timeout = 0;
            ASSERT_TRUE(call.read(appName, replacesId, icon, summary, body, actions, hints, timeout));
            notices.push_back({replacesId, summary, body, actions});
            call.reply(replacesId ? replacesId : uint32_t(notices.size()));
        });
        m_notifications->addMethod("CloseNotification", [](uint32_t) {});
        m_notifications->addSignal("NotificationClosed", "uu");
        m_notifications->addSignal("ActionInvoked", "us");
        EXPECT_TRUE(m_notifications->publish());

        dbus::MatchRule badge;
        badge.interface = "com.canonical.Unity.LauncherEntry";
        badge.member = "Update";
        m_badge = m_bus->subscribe(badge, [this](const dbus::Message &message) {
            std::string uri;
            dbus::VariantMap properties;
            ASSERT_TRUE(message.read(uri, properties));
            EXPECT_EQ(uri, "application://cutefish-settings.desktop");
            count = properties.at("count-visible").value<bool>() ? properties.at("count").value<int64_t>() : 0;
        });

        m_session = std::make_unique<dbus::Object>(m_bus.get(), "/Session", "org.cutefish.Session");
        m_session->addMethod("reboot", [this] { calls.push_back("reboot"); });
        EXPECT_TRUE(m_session->publish());

        EXPECT_TRUE(m_bus->requestName("org.freedesktop.Notifications"));
        EXPECT_TRUE(m_bus->requestName("org.cutefish.Session"));
    }

    bool registerPackageKit() { return m_bus->requestName(kPackageKit); }

    void click(uint32_t id) { m_notifications->emitSignal("ActionInvoked", id, std::string("default")); }

    void package(uint32_t info, const std::string &id)
    {
        heldObject()->emitSignal("Package", info, id, std::string());
    }

    void packages(const std::vector<PackageEntry> &entries)
    {
        heldObject()->emitSignal("Packages", entries);
    }

    // The update held by holdUpdate.
    void finishUpdate()
    {
        const std::string path = std::exchange(m_held, std::string());
        updates.clear();
        for (uint32_t type : restartRequests)
            m_objects[path]->emitSignal("RequireRestart", type, requestedIds.front());
        m_objects[path]->emitSignal("Finished", uint32_t(1), uint32_t(10));
    }

    std::vector<uint32_t> restartRequests;
    std::vector<PackageEntry> updates = {
        {5, "tzdata;2026f-0+deb13u1;all;debian-stable-updates", "time zone and daylight-saving time data"},
        {8, "openssl;3.5.4-1~deb13u2;amd64;debian-security", "Secure Sockets Layer toolkit"},
    };
    std::vector<std::string> requestedIds;
    bool failRefresh = false;
    // Leaves an update running until finishUpdate() or Cancel.
    bool holdUpdate = false;

    // PackageKit's methods and the session's reboot, in order.
    std::vector<std::string> calls;
    std::vector<Notice> notices;
    // On the icon of Settings; -1 before the first signal.
    int64_t count = -1;

private:
    dbus::ObjectPath createTransaction()
    {
        const std::string path = "/" + std::to_string(++m_transactions) + "_test";
        auto object = std::make_unique<dbus::Object>(m_bus.get(), path, "org.freedesktop.PackageKit.Transaction");
        dbus::Object *transaction = object.get();
        object->addProperty("Role", [] { return uint32_t(22); });
        object->addProperty("TransactionFlags", [] { return uint64_t(1) << 1; });
        object->addProperty("Status", [] { return uint32_t(8); });
        object->addProperty("Percentage", [] { return uint32_t(30); });
        object->addProperty("AllowCancel", [] { return true; });
        object->addSignal("Package", "uss");
        object->addSignal("Packages", "a(uss)");
        object->addSignal("RequireRestart", "us");
        object->addSignal("ErrorCode", "us");
        object->addSignal("Finished", "uu");
        object->addMethod("SetHints", [](const std::vector<std::string> &) {});
        object->addMethod("Cancel", [this, transaction, path] {
            calls.push_back("Cancel");
            if (path == m_held) {
                m_held.clear();
                transaction->emitSignal("Finished", uint32_t(3), uint32_t(10));
            }
        });
        object->addMethod("RefreshCache", [this, transaction](bool) {
            calls.push_back("RefreshCache");
            if (failRefresh)
                transaction->emitSignal("ErrorCode", uint32_t(2), std::string("No network connection"));
            transaction->emitSignal("Finished", uint32_t(failRefresh ? 2 : 1), uint32_t(10));
        });
        object->addMethod("GetUpdates", [this, transaction](uint64_t) {
            calls.push_back("GetUpdates");
            transaction->emitSignal("Packages", updates);
            transaction->emitSignal("Finished", uint32_t(1), uint32_t(10));
        });
        object->addMethod("UpdatePackages", [this, path](uint64_t, const std::vector<std::string> &ids) {
            calls.push_back("UpdatePackages");
            requestedIds = ids;
            m_held = path;
            heldObject()->emitPropertiesChanged({"Status", "Percentage", "AllowCancel"});
            if (!holdUpdate)
                finishUpdate();
        });
        EXPECT_TRUE(object->publish());
        m_objects[path] = std::move(object);
        return {path};
    }

    dbus::Object *heldObject() { return m_objects[m_held].get(); }

    std::unique_ptr<dbus::Connection> m_bus;
    dbus::Match m_badge;
    std::unique_ptr<dbus::Object> m_daemon;
    std::unique_ptr<dbus::Object> m_notifications;
    std::unique_ptr<dbus::Object> m_session;
    std::map<std::string, std::unique_ptr<dbus::Object>> m_objects;
    int m_transactions = 0;
    std::string m_held;
};

class SoftwareUpdateTest : public testing::Test
{
protected:
    using Entries = std::vector<std::tuple<std::string, std::string, std::string>>;

    void SetUp() override
    {
        char directory[] = "/tmp/softwareupdate-test-XXXXXX";
        ASSERT_TRUE(mkdtemp(directory));
        m_directory = directory;
        settings = std::make_unique<Settings>(m_directory + "/services.conf");
    }

    void TearDown() override
    {
        service.reset();
        settings.reset();
        std::filesystem::remove_all(m_directory);
    }

    void start(bool withPackageKit = true)
    {
        if (withPackageKit)
            ASSERT_TRUE(fakes.registerPackageKit());
        service.reset();
        m_properties.clear();
        service = std::make_unique<SoftwareUpdate>(dbus::Connection::session(), dbus::Connection::session(),
                                                   *settings);
        service->openSettings = [this] { ++settingsOpened; };
        service->bootId = [this] { return boot; };
        service->rebootRequired = [] { return false; };
        ASSERT_TRUE(service->publish());
        m_proxy = dbus::Proxy(dbus::Connection::session(), dbus::Connection::session()->uniqueName(),
                              "/org/cutefish/Services/SoftwareUpdate", "org.cutefish.Services.SoftwareUpdate");
        m_changed = m_proxy.onPropertiesChanged([this](const dbus::VariantMap &changed,
                                                       const std::vector<std::string> &) {
            for (const auto &[name, value] : changed)
                m_properties.insert_or_assign(name, value);
        });
    }

    size_t updateCount()
    {
        std::optional<dbus::Reply> reply;
        dbus::PendingCall pending = m_proxy.getPropertyAsync("updates", [&](const dbus::Reply &answer) {
            reply = answer;
        });
        testsupport::waitFor(loop, [&] { return reply.has_value(); });
        const std::optional<dbus::Variant> value = reply ? reply->value<dbus::Variant>() : std::nullopt;
        return value ? value->get<Entries>().value_or(Entries()).size() : 0;
    }

    // As the last PropertiesChanged had it.
    std::string state()
    {
        const auto it = m_properties.find("state");
        return it == m_properties.end() ? std::string() : it->second.value<std::string>();
    }

    Entries announcedUpdates()
    {
        return m_properties.at("updates").value<Entries>();
    }

    // Asks the service, which answers on this thread, so the call cannot block.
    std::string read(const std::string &name)
    {
        std::optional<dbus::Reply> reply;
        dbus::PendingCall pending = m_proxy.getPropertyAsync(name, [&](const dbus::Reply &answer) { reply = answer; });
        testsupport::waitFor(loop, [&] { return reply.has_value(); });
        const std::optional<dbus::Variant> value = reply ? reply->value<dbus::Variant>() : std::nullopt;
        return value ? value->get<std::string>().value_or(std::string()) : std::string();
    }

    // Calls the service as Settings does; the reply comes once the loop runs.
    std::optional<dbus::Reply> call(const std::string &method)
    {
        std::optional<dbus::Reply> reply;
        dbus::PendingCall pending = m_proxy.callAsync(method, [&](const dbus::Reply &answer) { reply = answer; });
        testsupport::waitFor(loop, [&] { return reply.has_value(); });
        return reply;
    }

    bool settlesIn(const std::string &expected)
    {
        return testsupport::waitFor(loop, [&] { return state() == expected; });
    }

    bool called(const std::string &method)
    {
        return testsupport::waitFor(loop, [&] {
            return std::find(fakes.calls.begin(), fakes.calls.end(), method) != fakes.calls.end();
        });
    }

    void settle() { testsupport::wait(loop, 150ms); }

    EventLoop loop;
    Fakes fakes;
    std::unique_ptr<Settings> settings;
    std::unique_ptr<SoftwareUpdate> service;
    std::string boot = "boot-a";
    int settingsOpened = 0;

private:
    std::string m_directory;
    dbus::Proxy m_proxy;
    dbus::Match m_changed;
    dbus::VariantMap m_properties;
};

} // namespace

TEST_F(SoftwareUpdateTest, ASessionStartsFromTheKnownLists)
{
    start();
    ASSERT_TRUE(settlesIn("available"));
    EXPECT_EQ(fakes.calls, (std::vector<std::string> {"GetUpdates"}));
    settle();
    EXPECT_TRUE(fakes.notices.empty());
    EXPECT_FALSE(settings->contains("SoftwareUpdate/LastCheck"));
}

TEST_F(SoftwareUpdateTest, TheIconOfSettingsShowsTheCountUntilTheyAreInstalled)
{
    start();
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return fakes.count == 2; }));

    fakes.updates.pop_back();
    ASSERT_TRUE(call("check"));
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return fakes.count == 1; }));

    ASSERT_TRUE(call("update"));
    ASSERT_TRUE(called("UpdatePackages"));
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return fakes.count == 0; }));
    ASSERT_TRUE(settlesIn("up-to-date"));
    settle();
    EXPECT_EQ(fakes.count, 0);
}

TEST_F(SoftwareUpdateTest, ADueCheckAnnouncesTheUpdates)
{
    start();
    ASSERT_TRUE(settlesIn("available"));
    fakes.calls.clear();

    service->checkIfDue();
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return fakes.notices.size() == 1; }));
    EXPECT_EQ(fakes.calls, (std::vector<std::string> {"RefreshCache", "GetUpdates"}));
    EXPECT_EQ(fakes.notices[0].summary, "Software Updates Available");
    EXPECT_EQ(fakes.notices[0].body, "2 updates are available for this computer.");
    EXPECT_EQ(fakes.notices[0].actions, (std::vector<std::string> {"default", ""}));
    const int64_t lastCheck = settings->intValue("SoftwareUpdate/LastCheck", 0);
    EXPECT_LE(std::time(nullptr) - lastCheck, 5);

    // Not again on the same day.
    service->checkIfDue();
    settle();
    EXPECT_EQ(fakes.calls.size(), 2u);
    EXPECT_EQ(fakes.notices.size(), 1u);

    fakes.click(1);
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return settingsOpened == 1; }));
}

TEST_F(SoftwareUpdateTest, ABackgroundCheckPublishesNewVersionsWhileUpdatesStayAvailable)
{
    start();
    ASSERT_TRUE(settlesIn("available"));
    ASSERT_EQ(announcedUpdates().size(), 2u);
    fakes.updates = {{5, "tzdata;2026g-0+deb13u1;all;debian-stable-updates", "time zone data"}};
    service->checkIfDue();
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return announcedUpdates().size() == 1; }));
    EXPECT_EQ(state(), "available");
    const auto updates = announcedUpdates();
    EXPECT_EQ(std::get<1>(updates.front()), "2026g-0+deb13u1");
}

TEST_F(SoftwareUpdateTest, ADayAfterTheLastCheckItChecksAgain)
{
    settings->setValue("SoftwareUpdate/LastCheck", int64_t(std::time(nullptr) - 3600));
    start();
    ASSERT_TRUE(settlesIn("available"));
    service->checkIfDue();
    settle();
    EXPECT_EQ(fakes.calls, (std::vector<std::string> {"GetUpdates"}));

    settings->setValue("SoftwareUpdate/LastCheck", int64_t(std::time(nullptr) - 25 * 3600));
    service->checkIfDue();
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return fakes.notices.size() == 1; }));
    EXPECT_EQ(fakes.calls, (std::vector<std::string> {"GetUpdates", "RefreshCache", "GetUpdates"}));
}

TEST_F(SoftwareUpdateTest, AFailedBackgroundCheckStaysQuiet)
{
    fakes.failRefresh = true;
    start();
    ASSERT_TRUE(settlesIn("available"));
    service->checkIfDue();
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return fakes.calls.size() == 2; }));
    settle();
    EXPECT_EQ(read("state"), "available");
    EXPECT_EQ(read("error"), "");
    EXPECT_EQ(updateCount(), 2u);
    EXPECT_TRUE(fakes.notices.empty());
    // Tried again at the next hour.
    EXPECT_FALSE(settings->contains("SoftwareUpdate/LastCheck"));
}

TEST_F(SoftwareUpdateTest, ARegularApplicationUpdateWithoutASignalNeedsNoRestart)
{
    fakes.updates = {{5, "editor;1;amd64;stable", "text editor"}};
    start();
    ASSERT_TRUE(settlesIn("available"));
    ASSERT_TRUE(call("update"));
    ASSERT_TRUE(settlesIn("up-to-date"));
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return fakes.notices.size() == 1; }));
    EXPECT_TRUE(fakes.notices[0].body.empty());
    EXPECT_FALSE(settings->contains("SoftwareUpdate/RestartBoot"));
}

TEST_F(SoftwareUpdateTest, SessionAndApplicationRequestsDoNotSuggestRestartingTheComputer)
{
    fakes.restartRequests = {1, 2, 3, 5};
    fakes.updates.emplace_back(5, "linux-image-6.12-amd64-dbg;1;amd64;stable", "debug symbols");
    start();
    ASSERT_TRUE(settlesIn("available"));
    ASSERT_TRUE(call("update"));
    ASSERT_TRUE(settlesIn("up-to-date"));
    EXPECT_FALSE(settings->contains("SoftwareUpdate/RestartBoot"));
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return fakes.notices.size() == 1; }));
    EXPECT_EQ(fakes.notices[0].summary, "Updates Installed");
    EXPECT_TRUE(fakes.notices[0].body.empty());
}

TEST_F(SoftwareUpdateTest, ASystemRestartRequestSurvivesALaterApplicationRequest)
{
    fakes.restartRequests = {4, 2};
    start();
    ASSERT_TRUE(settlesIn("available"));
    const std::string current = "tzdata;2026g-0+deb13u1;all;debian-stable-updates";
    fakes.updates = {{5, current, "time zone and daylight-saving time data"}};
    ASSERT_TRUE(call("update"));
    ASSERT_TRUE(settlesIn("restart"));
    EXPECT_EQ(fakes.calls, (std::vector<std::string> {"GetUpdates", "RefreshCache", "GetUpdates",
                                                     "UpdatePackages", "GetUpdates"}));
    EXPECT_EQ(fakes.requestedIds, (std::vector<std::string> {current}));
    EXPECT_TRUE(settings->contains("SoftwareUpdate/LastCheck"));
    EXPECT_EQ(settings->stringValue("SoftwareUpdate/RestartBoot"), "boot-a");
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return fakes.notices.size() == 1; }));
    EXPECT_EQ(fakes.notices[0].summary, "Updates Installed");
    EXPECT_EQ(fakes.notices[0].body, "Restart the computer to finish installing them.");
    EXPECT_EQ(fakes.notices[0].actions, (std::vector<std::string> {"default", ""}));

    ASSERT_TRUE(call("restart"));
    ASSERT_TRUE(called("reboot"));
}

TEST_F(SoftwareUpdateTest, ARebootMarkerSuggestsARestart)
{
    start();
    service->rebootRequired = [] { return true; };
    ASSERT_TRUE(settlesIn("available"));
    ASSERT_TRUE(call("update"));
    ASSERT_TRUE(settlesIn("restart"));
    EXPECT_EQ(settings->stringValue("SoftwareUpdate/RestartBoot"), "boot-a");
}

TEST_F(SoftwareUpdateTest, CoreSystemUpdatesWithoutASignalStillSuggestARestart)
{
    for (const std::string name : {"linux-image-6.12-amd64", "systemd", "libc6"}) {
        SCOPED_TRACE(name);
        boot = "boot-" + name;
        fakes.updates = {{5, name + ";1;amd64;stable", name}};
        start();
        ASSERT_TRUE(settlesIn("available"));
        ASSERT_TRUE(call("update"));
        ASSERT_TRUE(settlesIn("restart"));
        EXPECT_EQ(settings->stringValue("SoftwareUpdate/RestartBoot"), boot);
    }
}

TEST_F(SoftwareUpdateTest, ASecondUpdateDoesNotClearAPendingRestart)
{
    settings->setValue("SoftwareUpdate/RestartBoot", std::string("boot-a"));
    start();
    ASSERT_TRUE(settlesIn("available"));
    ASSERT_TRUE(call("update"));
    ASSERT_TRUE(settlesIn("restart"));
    EXPECT_EQ(settings->stringValue("SoftwareUpdate/RestartBoot"), "boot-a");
}

TEST_F(SoftwareUpdateTest, NothingToInstallAfterRefreshing)
{
    start();
    ASSERT_TRUE(settlesIn("available"));
    fakes.updates.clear();
    ASSERT_TRUE(call("update"));
    ASSERT_TRUE(settlesIn("up-to-date"));
    EXPECT_EQ(fakes.calls, (std::vector<std::string> {"GetUpdates", "RefreshCache", "GetUpdates"}));
    EXPECT_FALSE(settings->contains("SoftwareUpdate/RestartBoot"));
    EXPECT_TRUE(fakes.notices.empty());
}

TEST_F(SoftwareUpdateTest, AFailedRefreshDoesNotInstallOrLeaveAnInstallPending)
{
    start();
    ASSERT_TRUE(settlesIn("available"));
    fakes.failRefresh = true;
    ASSERT_TRUE(call("update"));
    ASSERT_TRUE(settlesIn("error"));
    EXPECT_EQ(read("error"), "No network connection");
    EXPECT_EQ(fakes.calls, (std::vector<std::string> {"GetUpdates", "RefreshCache"}));
    EXPECT_FALSE(settings->contains("SoftwareUpdate/LastCheck"));

    fakes.failRefresh = false;
    ASSERT_TRUE(call("check"));
    ASSERT_TRUE(settlesIn("available"));
    settle();
    EXPECT_TRUE(fakes.requestedIds.empty());
    EXPECT_TRUE(fakes.notices.empty());
}

TEST_F(SoftwareUpdateTest, TheSuggestionLastsUntilTheNextBoot)
{
    fakes.updates.clear();
    settings->setValue("SoftwareUpdate/RestartBoot", std::string("boot-a"));
    start();
    ASSERT_TRUE(settlesIn("restart"));

    // Another start in the same boot still suggests it; the next boot does not.
    start();
    ASSERT_TRUE(settlesIn("restart"));
    boot = "boot-b";
    start();
    ASSERT_TRUE(settlesIn("up-to-date"));
}

TEST_F(SoftwareUpdateTest, SettingsStopsAnUpdate)
{
    fakes.holdUpdate = true;
    start();
    ASSERT_TRUE(settlesIn("available"));
    ASSERT_TRUE(call("update"));
    ASSERT_TRUE(settlesIn("updating"));
    ASSERT_TRUE(called("UpdatePackages"));
    ASSERT_TRUE(call("cancel"));
    ASSERT_TRUE(settlesIn("available"));
    EXPECT_EQ(fakes.calls, (std::vector<std::string> {"GetUpdates", "RefreshCache", "GetUpdates",
                                                     "UpdatePackages", "Cancel"}));
    EXPECT_EQ(read("error"), "");
    EXPECT_EQ(updateCount(), 2u);
    EXPECT_FALSE(settings->contains("SoftwareUpdate/RestartBoot"));
}

TEST_F(SoftwareUpdateTest, ARestartedServiceFollowsTheRunningUpdate)
{
    fakes.restartRequests = {6};
    fakes.holdUpdate = true;
    start();
    ASSERT_TRUE(settlesIn("available"));
    ASSERT_TRUE(call("update"));
    ASSERT_TRUE(called("UpdatePackages"));

    // The update goes on in PackageKit while the service is replaced.
    start();
    ASSERT_TRUE(settlesIn("updating"));
    EXPECT_EQ(read("phase"), "downloading");
    fakes.finishUpdate();
    ASSERT_TRUE(settlesIn("restart"));
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return fakes.notices.size() == 1; }));
    EXPECT_EQ(fakes.notices[0].summary, "Updates Installed");
}

TEST_F(SoftwareUpdateTest, ARestartedServiceSeesCorePackagesInstalledAfterItRejoins)
{
    for (const bool batch : {false, true}) {
        SCOPED_TRACE(batch);
        boot = batch ? "boot-batch" : "boot-single";
        fakes.calls.clear();
        fakes.holdUpdate = true;
        const std::string kernel = "linux-image-6.12-amd64;1;amd64;stable";
        fakes.updates = {{5, kernel, "kernel"}};
        start();
        ASSERT_TRUE(settlesIn("available"));
        ASSERT_TRUE(call("update"));
        ASSERT_TRUE(called("UpdatePackages"));
        start();
        ASSERT_TRUE(settlesIn("updating"));
        if (batch)
            fakes.packages({{12 | (8u << 16), kernel, "kernel"}});
        else
            fakes.package(11, kernel);
        fakes.finishUpdate();
        ASSERT_TRUE(settlesIn("restart"));
        EXPECT_EQ(settings->stringValue("SoftwareUpdate/RestartBoot"), boot);
    }
}

TEST_F(SoftwareUpdateTest, DownloadingACorePackageAloneDoesNotSuggestARestart)
{
    fakes.holdUpdate = true;
    start();
    ASSERT_TRUE(settlesIn("available"));
    ASSERT_TRUE(call("update"));
    ASSERT_TRUE(called("UpdatePackages"));
    start();
    ASSERT_TRUE(settlesIn("updating"));
    fakes.package(10, "systemd;1;amd64;stable");
    fakes.packages({{11, "editor;1;amd64;stable", "text editor"}});
    fakes.finishUpdate();
    ASSERT_TRUE(settlesIn("up-to-date"));
    EXPECT_FALSE(settings->contains("SoftwareUpdate/RestartBoot"));
}

TEST_F(SoftwareUpdateTest, ACheckFromSettingsDoesNotNotify)
{
    start();
    ASSERT_TRUE(settlesIn("available"));
    ASSERT_TRUE(call("check"));
    ASSERT_TRUE(testsupport::waitFor(loop, [&] { return fakes.calls.size() == 3; }));
    ASSERT_TRUE(settlesIn("available"));
    settle();
    EXPECT_TRUE(fakes.notices.empty());
    EXPECT_TRUE(settings->contains("SoftwareUpdate/LastCheck"));
}

TEST_F(SoftwareUpdateTest, WithoutPackageKitNothingHappens)
{
    start(false);
    settle();
    service->checkIfDue();
    settle();
    EXPECT_EQ(read("state"), "unknown");
    EXPECT_TRUE(fakes.calls.empty());
    EXPECT_TRUE(fakes.notices.empty());
    std::optional<dbus::Reply> reply = call("check");
    ASSERT_TRUE(reply);
    settle();
    EXPECT_TRUE(fakes.calls.empty());
}

TEST_F(SoftwareUpdateTest, PackageKitInstalledLaterIsFoundOnACheck)
{
    start(false);
    settle();
    EXPECT_EQ(read("state"), "unknown");
    ASSERT_TRUE(fakes.registerPackageKit());
    ASSERT_TRUE(call("check"));
    ASSERT_TRUE(settlesIn("available"));
    EXPECT_EQ(fakes.calls, (std::vector<std::string> {"GetUpdates"}));
}
