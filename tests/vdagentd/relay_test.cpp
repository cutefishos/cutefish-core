// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include <cstring>
#include <gtest/gtest.h>

#include "relay.h"

using namespace vdagent;

namespace {

class RelayTest : public testing::Test
{
protected:
    RelayTest()
        : relay(makeOutput())
    {
        relay.refreshDisplay(preferred);
    }

    VdAgentRelay::Output makeOutput()
    {
        VdAgentRelay::Output output;
        output.toHost = [this](std::string bytes) { collect(hostReader, bytes, toHost); };
        output.toAgent = [this](std::string bytes) { collect(agentReader, bytes, toAgent); };
        output.input = [this](const std::vector<InputEvent> &events) { input.push_back(events); };
        output.displayChanged = [this] { relay.refreshDisplay(preferred); };
        output.createPointer = [this](int width, int height) {
            devices.push_back({width, height});
            return true;
        };
        return output;
    }

    static void collect(ChunkReader &reader, const std::string &bytes, std::vector<Message> &into)
    {
        EXPECT_TRUE(reader.feed(bytes.data(), bytes.size(), into));
    }

    void host(const std::string &bytes)
    {
        ChunkReader reader;
        std::vector<Message> messages;
        ASSERT_TRUE(reader.feed(bytes.data(), bytes.size(), messages));
        for (const auto &message : messages)
            relay.hostMessage(message);
    }

    void agent(const std::string &bytes)
    {
        ChunkReader reader;
        std::vector<Message> messages;
        ASSERT_TRUE(reader.feed(bytes.data(), bytes.size(), messages));
        for (const auto &message : messages)
            relay.agentMessage(message);
    }

    void expectPosition(uint32_t x, uint32_t y, int expectedX, int expectedY)
    {
        std::string state(13, '\0');
        std::memcpy(state.data(), &x, 4);
        std::memcpy(state.data() + 4, &y, 4);
        const size_t previous = input.size();
        host(encodeMessage(MouseState, state));
        ASSERT_EQ(input.size(), previous + 1);
        ASSERT_GE(input.back().size(), 2u);
        EXPECT_EQ(input.back()[0].value, expectedX);
        EXPECT_EQ(input.back()[1].value, expectedY);
    }

    static Capabilities announced(const Message &message)
    {
        EXPECT_EQ(message.type, uint32_t(AnnounceCapabilities));
        return parseAnnouncement(message.data).value_or(Announcement {}).capabilities;
    }

    void hostAnnounces(bool request = false)
    {
        Capabilities capabilities;
        capabilities.set(CapClipboardByDemand);
        capabilities.set(CapClipboardSelection);
        host(announceCapabilities(request, capabilities));
    }

    VdAgentRelay relay;
    ChunkReader hostReader;
    ChunkReader agentReader;
    std::vector<Message> toHost;
    std::vector<Message> toAgent;
    std::vector<std::vector<InputEvent>> input;
    std::optional<DisplaySize> preferred = DisplaySize {1280, 800};
    std::vector<DisplaySize> devices;
};

} // namespace

TEST_F(RelayTest, StartAsksForCapabilitiesAndOffersOnlyThePointer)
{
    relay.start();
    ASSERT_EQ(toHost.size(), 1u);
    const auto announcement = parseAnnouncement(toHost[0].data);
    ASSERT_TRUE(announcement.has_value());
    EXPECT_TRUE(announcement->request);
    EXPECT_TRUE(announcement->capabilities.has(CapMouseState));
    EXPECT_FALSE(announcement->capabilities.has(CapClipboardByDemand));
    EXPECT_FALSE(announcement->capabilities.has(CapClipboardSelection));
}

TEST_F(RelayTest, AnswersTheHostsRequestWithoutClipboardCapabilities)
{
    hostAnnounces(true);
    ASSERT_EQ(toHost.size(), 1u);
    const auto announcement = parseAnnouncement(toHost[0].data);
    EXPECT_FALSE(announcement->request);
    EXPECT_TRUE(announcement->capabilities.has(CapMouseState));
    EXPECT_FALSE(announcement->capabilities.has(CapClipboardByDemand));
}

TEST_F(RelayTest, ConnectingAnAgentAddsTheClipboardCapabilitiesAndPassesTheHostsOn)
{
    hostAnnounces();
    relay.agentConnected();
    ASSERT_EQ(toHost.size(), 1u);
    const Capabilities offered = announced(toHost[0]);
    EXPECT_TRUE(offered.has(CapMouseState));
    EXPECT_TRUE(offered.has(CapClipboardByDemand));
    EXPECT_TRUE(offered.has(CapClipboardSelection));
    EXPECT_TRUE(offered.has(CapGuestLineEndLf));

    ASSERT_EQ(toAgent.size(), 1u);
    const auto forwarded = parseAnnouncement(toAgent[0].data);
    EXPECT_FALSE(forwarded->request);
    EXPECT_TRUE(forwarded->capabilities.has(CapClipboardByDemand));
}

TEST_F(RelayTest, DisconnectingTheAgentWithdrawsTheCapabilities)
{
    hostAnnounces();
    relay.agentConnected();
    toHost.clear();
    relay.agentDisconnected();
    ASSERT_EQ(toHost.size(), 1u);
    const Capabilities offered = announced(toHost[0]);
    EXPECT_TRUE(offered.has(CapMouseState));
    EXPECT_FALSE(offered.has(CapClipboardByDemand));
}

TEST_F(RelayTest, DisconnectReleasesAGuestGrab)
{
    hostAnnounces();
    relay.agentConnected();
    agent(clipboardGrab(true, {ClipboardUtf8Text}));
    toHost.clear();
    relay.agentDisconnected();
    ASSERT_EQ(toHost.size(), 2u);
    EXPECT_EQ(toHost[0].type, uint32_t(ClipboardRelease));
    EXPECT_EQ(toHost[0].data.size(), 4u);
    EXPECT_EQ(toHost[1].type, uint32_t(AnnounceCapabilities));
}

TEST_F(RelayTest, DisconnectDoesNotReleaseAfterAReleaseOrAHostGrab)
{
    hostAnnounces();
    relay.agentConnected();
    agent(clipboardGrab(true, {ClipboardUtf8Text}));
    agent(clipboardRelease(true));
    toHost.clear();
    relay.agentDisconnected();
    ASSERT_EQ(toHost.size(), 1u);
    EXPECT_EQ(toHost[0].type, uint32_t(AnnounceCapabilities));

    relay.agentConnected();
    agent(clipboardGrab(true, {ClipboardUtf8Text}));
    host(clipboardGrab(true, {ClipboardUtf8Text}));
    toHost.clear();
    relay.agentDisconnected();
    ASSERT_EQ(toHost.size(), 1u);
    EXPECT_EQ(toHost[0].type, uint32_t(AnnounceCapabilities));
}

TEST_F(RelayTest, ClipboardMessagesAreRelayedBothWaysWhileAnAgentIsConnected)
{
    hostAnnounces();
    host(clipboardGrab(true, {ClipboardUtf8Text}));
    EXPECT_TRUE(toAgent.empty());

    relay.agentConnected();
    toAgent.clear();
    toHost.clear();
    host(clipboardGrab(true, {ClipboardUtf8Text}));
    host(clipboardData(true, ClipboardUtf8Text, "from host"));
    ASSERT_EQ(toAgent.size(), 2u);
    EXPECT_EQ(toAgent[0].type, uint32_t(ClipboardGrab));
    EXPECT_EQ(toAgent[1].type, uint32_t(Clipboard));

    agent(clipboardRequest(true, ClipboardUtf8Text));
    agent(clipboardData(true, ClipboardUtf8Text, "from guest"));
    ASSERT_EQ(toHost.size(), 2u);
    EXPECT_EQ(toHost[0].type, uint32_t(ClipboardRequest));
    EXPECT_EQ(toHost[1].type, uint32_t(Clipboard));
}

TEST_F(RelayTest, OnlyClipboardMessagesReachTheHost)
{
    hostAnnounces();
    relay.agentConnected();
    toHost.clear();
    agent(encodeMessage(MouseState, std::string(13, '\0')));
    agent(encodeMessage(MonitorsConfig, std::string(16, '\0')));
    agent(encodeMessage(FileXferData, std::string(16, '\0')));
    agent(announceCapabilities(false, Capabilities()));
    agent(sessionDisplaySize(3000, 1920));
    EXPECT_TRUE(toHost.empty());
}

TEST_F(RelayTest, HostMessagesOtherThanPointerAndClipboardAreIgnored)
{
    hostAnnounces();
    relay.agentConnected();
    toAgent.clear();
    host(encodeMessage(MonitorsConfig, std::string(16, '\0')));
    host(encodeMessage(FileXferStart, std::string(16, '\0')));
    host(encodeMessage(DisplayConfig, std::string(16, '\0')));
    EXPECT_TRUE(toAgent.empty());
    EXPECT_TRUE(input.empty());
}

TEST_F(RelayTest, PointerStatesBecomeInputEventsWithoutAnAgent)
{
    expectPosition(300, 400, 300, 400);
}

TEST_F(RelayTest, PointerDeviceAndTranslatorFollowTheSessionModeAndReturnToTheGreeter)
{
    expectPosition(1400, 900, 1279, 799);
    relay.agentConnected();
    agent(sessionDisplaySize(3000, 1920));
    expectPosition(1400, 900, 1400, 900);
    expectPosition(2600, 1600, 2600, 1600);
    expectPosition(3200, 2000, 2999, 1919);

    relay.refreshDisplay(preferred);
    relay.hostReset();
    agent(sessionDisplaySize(3000, 1920));
    expectPosition(2600, 1600, 2600, 1600);
    agent(sessionDisplaySize(1920, 1080));
    expectPosition(2600, 1600, 1919, 1079);

    relay.agentDisconnected();
    expectPosition(1400, 900, 1279, 799);
    const std::vector<DisplaySize> expected = {{1280, 800}, {3000, 1920}, {1920, 1080}, {1280, 800}};
    EXPECT_EQ(devices, expected);
}

TEST_F(RelayTest, PreferredModeChangesOnlyTakeEffectAfterDisconnect)
{
    relay.agentConnected();
    agent(sessionDisplaySize(1280, 800));
    preferred = DisplaySize {1920, 1080};
    relay.refreshDisplay(preferred);
    expectPosition(1400, 900, 1279, 799);
    preferred.reset();
    relay.agentDisconnected();
    expectPosition(1400, 900, 1400, 900);
    relay.agentConnected();
    agent(sessionDisplaySize(3000, 1920));
    expectPosition(2600, 1600, 2600, 1600);
}

TEST_F(RelayTest, OnlyValidSizesFromAConnectedSessionCanResizeThePointer)
{
    agent(sessionDisplaySize(3000, 1920));
    relay.agentConnected();
    host(sessionDisplaySize(3000, 1920));
    agent(encodeMessage(kSessionDisplaySize, std::string(7, 'a')));
    agent(encodeMessage(kSessionDisplaySize, std::string(9, 'a')));
    agent(sessionDisplaySize(1, 800));
    agent(sessionDisplaySize(3000, 0));
    agent(sessionDisplaySize(-1, 1920));
    agent(sessionDisplaySize(3000, 65537));
    EXPECT_TRUE(toAgent.empty());
    EXPECT_EQ(devices.size(), 1u);
    expectPosition(2600, 1600, 1279, 799);
}

TEST_F(RelayTest, HostDisconnectResetsTheAgent)
{
    hostAnnounces();
    relay.agentConnected();
    toAgent.clear();
    host(encodeMessage(ClientDisconnected, std::string()));
    ASSERT_EQ(toAgent.size(), 1u);
    EXPECT_EQ(toAgent[0].type, uint32_t(ClientDisconnected));
}
