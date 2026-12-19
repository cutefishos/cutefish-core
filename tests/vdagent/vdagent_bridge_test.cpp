// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include <chrono>
#include <cstring>
#include <gtest/gtest.h>

#include "base/event_loop.h"
#include "base/timer.h"

#include "selectionfilter.h"
#include "vdagentbridge.h"

using namespace vdagent;
using namespace std::chrono_literals;

namespace {

class FakeClipboard : public GuestClipboard
{
public:
    void read(const std::string &mime, Done done) override
    {
        reads.push_back(mime);
        if (deferReads) {
            deferred.push_back(std::move(done));
            return;
        }
        done(readOk, readData);
    }

    // Answers the oldest deferred read, or the index given.
    void finishRead(size_t index, bool ok, std::string data)
    {
        auto done = std::move(deferred.at(index));
        deferred.erase(deferred.begin() + index);
        done(ok, std::move(data));
    }

    void offer(std::vector<std::string> mimes, Fetch fetch) override
    {
        offered = std::move(mimes);
        pasteFrom = std::move(fetch);
        ++offers;
        owned = true;
    }

    void withdraw() override
    {
        ++withdraws;
        if (!owned)
            return;
        owned = false;
        // The real selection reports its clearing.
        selectionChanged.emit({});
    }

    void guestCopies(std::vector<std::string> mimes)
    {
        owned = false;
        // A selection change drops the reads under way, each still answered.
        auto dropped = std::move(deferred);
        deferred.clear();
        for (auto &done : dropped)
            done(false, std::string());
        selectionChanged.emit(std::move(mimes));
    }

    bool deferReads = false;
    std::vector<Done> deferred;
    bool readOk = true;
    std::string readData;
    std::vector<std::string> reads;
    std::vector<std::string> offered;
    Fetch pasteFrom;
    int offers = 0;
    int withdraws = 0;
    bool owned = false;
};

class BridgeTest : public testing::Test
{
protected:
    BridgeTest()
        : bridge(clipboard, [this](std::string bytes) { feed(bytes); }, 200ms)
    {
    }

    void feed(const std::string &bytes)
    {
        raw += bytes;
        std::vector<Message> messages;
        ASSERT_TRUE(outgoing.feed(bytes.data(), bytes.size(), messages));
        for (auto &message : messages)
            sent.push_back(std::move(message));
    }

    void fromHost(const std::string &bytes)
    {
        // In odd pieces, as the port delivers them.
        for (size_t offset = 0; offset < bytes.size(); offset += 700)
            ASSERT_TRUE(bridge.receive(bytes.data() + offset, std::min<size_t>(700, bytes.size() - offset)));
    }

    // The host answers the guest's capabilities.
    void hostAnnounces(bool request, bool selection = true, bool byDemand = true)
    {
        Capabilities capabilities;
        if (byDemand)
            capabilities.set(CapClipboardByDemand);
        if (selection)
            capabilities.set(CapClipboardSelection);
        fromHost(announceCapabilities(request, capabilities));
    }

    void connect(bool selection = true)
    {
        bridge.start();
        hostAnnounces(false, selection);
        sent.clear();
    }

    ClipboardMessage parsed(const Message &message, bool selection = true)
    {
        const auto result = parseClipboard(message.type, selection, message.data);
        EXPECT_TRUE(result.has_value());
        return result.value_or(ClipboardMessage {});
    }

    void runFor(std::chrono::milliseconds duration)
    {
        cutefish::base::Timer quit;
        quit.setSingleShot(true);
        quit.onTimeout = [this] { loop.quit(); };
        quit.start(duration);
        loop.run();
    }

    cutefish::base::EventLoop loop;
    FakeClipboard clipboard;
    VdAgentBridge bridge;
    ChunkReader outgoing;
    std::string raw;
    std::vector<Message> sent;
};

} // namespace

TEST_F(BridgeTest, StartAndAnnouncementsSendNothingItself)
{
    // The daemon negotiates with the host; the bridge only follows.
    bridge.start();
    hostAnnounces(true);
    hostAnnounces(false);
    EXPECT_TRUE(sent.empty());
}

TEST_F(BridgeTest, GuestCopyIsGrabbedWithItsTypes)
{
    connect();
    clipboard.guestCopies({"text/plain;charset=utf-8", "text/plain", "image/png", "text/html"});
    ASSERT_EQ(sent.size(), 1u);
    ASSERT_EQ(sent[0].type, uint32_t(ClipboardGrab));
    const auto grab = parsed(sent[0]);
    EXPECT_EQ(grab.selection, kSelectionClipboard);
    EXPECT_EQ(grab.types, (std::vector<uint32_t> {ClipboardUtf8Text, ClipboardImagePng}));
}

TEST_F(BridgeTest, NoSelectionFieldWhenTheHostLacksIt)
{
    connect(false);
    clipboard.guestCopies({"text/plain"});
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].data.size(), 4u);
    EXPECT_EQ(parsed(sent[0], false).types, (std::vector<uint32_t> {ClipboardUtf8Text}));
}

TEST_F(BridgeTest, CopyBeforeTheHostAnnouncesIsGrabbedAfterwards)
{
    bridge.start();
    clipboard.guestCopies({"text/plain;charset=utf-8"});
    sent.clear();
    hostAnnounces(false);
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].type, uint32_t(ClipboardGrab));
}

TEST_F(BridgeTest, HostWithoutOnDemandClipboardIsLeftAlone)
{
    bridge.start();
    sent.clear();
    hostAnnounces(false, true, false);
    clipboard.guestCopies({"text/plain"});
    EXPECT_TRUE(sent.empty());
}

TEST_F(BridgeTest, UnsupportedTypesAreNotGrabbed)
{
    connect();
    clipboard.guestCopies({"text/html", "application/x-foo"});
    EXPECT_TRUE(sent.empty());
}

TEST_F(BridgeTest, HostRequestIsAnsweredFromTheGuestSelection)
{
    connect();
    clipboard.guestCopies({"text/plain", "UTF8_STRING"});
    sent.clear();
    clipboard.readData = "guest text";
    fromHost(clipboardRequest(true, ClipboardUtf8Text));
    ASSERT_EQ(sent.size(), 1u);
    ASSERT_EQ(sent[0].type, uint32_t(Clipboard));
    const auto data = parsed(sent[0]);
    EXPECT_EQ(data.type, uint32_t(ClipboardUtf8Text));
    EXPECT_EQ(data.payload, "guest text");
    ASSERT_EQ(clipboard.reads.size(), 1u);
    EXPECT_EQ(clipboard.reads[0], "UTF8_STRING");
}

TEST_F(BridgeTest, LargeGuestImageGoesOutInChunksOfAtMost2048)
{
    connect();
    clipboard.guestCopies({"image/png"});
    sent.clear();
    raw.clear();
    clipboard.readData = std::string(100000, '\x89');
    fromHost(clipboardRequest(true, ClipboardImagePng));

    size_t offset = 0;
    size_t chunks = 0;
    while (offset < raw.size()) {
        uint32_t size;
        std::memcpy(&size, raw.data() + offset + 4, sizeof(size));
        EXPECT_LE(size, kMaxChunkData);
        offset += 8 + size;
        ++chunks;
    }
    EXPECT_EQ(offset, raw.size());
    EXPECT_GT(chunks, 48u);

    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(parsed(sent[0]).payload.size(), 100000u);
}

TEST_F(BridgeTest, OverlappingRequestsEachGetOneAnswer)
{
    connect();
    clipboard.guestCopies({"text/plain", "image/png"});
    sent.clear();
    clipboard.deferReads = true;
    fromHost(clipboardRequest(true, ClipboardUtf8Text));
    fromHost(clipboardRequest(true, ClipboardImagePng));
    ASSERT_EQ(clipboard.deferred.size(), 2u);
    EXPECT_TRUE(sent.empty());

    clipboard.finishRead(1, true, "png bytes");
    clipboard.finishRead(0, true, "text bytes");
    ASSERT_EQ(sent.size(), 2u);
    EXPECT_EQ(parsed(sent[0]).type, uint32_t(ClipboardImagePng));
    EXPECT_EQ(parsed(sent[0]).payload, "png bytes");
    EXPECT_EQ(parsed(sent[1]).type, uint32_t(ClipboardUtf8Text));
    EXPECT_EQ(parsed(sent[1]).payload, "text bytes");
}

TEST_F(BridgeTest, SelectionChangeMidRequestStillAnswersEmpty)
{
    connect();
    clipboard.guestCopies({"text/plain"});
    sent.clear();
    clipboard.deferReads = true;
    fromHost(clipboardRequest(true, ClipboardUtf8Text));
    EXPECT_TRUE(sent.empty());

    clipboard.guestCopies({"text/plain"});
    ASSERT_EQ(sent.size(), 2u);
    EXPECT_EQ(sent[0].type, uint32_t(Clipboard));
    EXPECT_EQ(parsed(sent[0]).type, uint32_t(ClipboardNone));
    EXPECT_EQ(sent[1].type, uint32_t(ClipboardGrab));
}

TEST_F(BridgeTest, RestoredSelectionWithOnlyTheServicesMarkerIsGrabbed)
{
    connect();
    clipboard.guestCopies({"text/plain", "application/x-cutefish-clipboard"});
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].type, uint32_t(ClipboardGrab));
}

TEST_F(BridgeTest, PasswordSelectionReleasesThePreviousGrab)
{
    connect();
    clipboard.guestCopies({"text/plain"});
    sent.clear();
    // What the backend reports for a selection offering the password hint.
    clipboard.guestCopies(*reportedFormats({"text/plain", "x-kde-passwordManagerHint"}));
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].type, uint32_t(ClipboardRelease));
}

TEST_F(BridgeTest, RequestWithoutAGuestGrabGetsAnEmptyAnswer)
{
    connect();
    fromHost(clipboardRequest(true, ClipboardUtf8Text));
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(parsed(sent[0]).type, uint32_t(ClipboardNone));
    EXPECT_TRUE(clipboard.reads.empty());
}

TEST_F(BridgeTest, FailedReadGetsAnEmptyAnswer)
{
    connect();
    clipboard.guestCopies({"text/plain"});
    sent.clear();
    clipboard.readOk = false;
    fromHost(clipboardRequest(true, ClipboardUtf8Text));
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(parsed(sent[0]).type, uint32_t(ClipboardNone));
}

TEST_F(BridgeTest, ClearingTheGuestSelectionReleasesIt)
{
    connect();
    clipboard.guestCopies({"text/plain"});
    sent.clear();
    clipboard.guestCopies({});
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].type, uint32_t(ClipboardRelease));

    sent.clear();
    clipboard.guestCopies({});
    EXPECT_TRUE(sent.empty());
}

TEST_F(BridgeTest, HostGrabOffersTheMatchingMimeTypes)
{
    connect();
    fromHost(clipboardGrab(true, {ClipboardUtf8Text, ClipboardImagePng}));
    EXPECT_EQ(clipboard.offers, 1);
    EXPECT_EQ(clipboard.offered,
              (std::vector<std::string> {"text/plain;charset=utf-8", "text/plain", "UTF8_STRING", "image/png"}));
    EXPECT_TRUE(sent.empty());
}

TEST_F(BridgeTest, PasteRequestsFromTheHostAndAnswersWithItsData)
{
    connect();
    fromHost(clipboardGrab(true, {ClipboardUtf8Text}));

    bool ok = false;
    std::string text;
    clipboard.pasteFrom("text/plain;charset=utf-8", [&](bool done, std::string data) {
        ok = done;
        text = std::move(data);
    });
    ASSERT_EQ(sent.size(), 1u);
    ASSERT_EQ(sent[0].type, uint32_t(ClipboardRequest));
    EXPECT_EQ(parsed(sent[0]).type, uint32_t(ClipboardUtf8Text));

    // A second paste of the same type shares the request.
    bool secondOk = false;
    clipboard.pasteFrom("UTF8_STRING", [&](bool done, std::string) { secondOk = done; });
    EXPECT_EQ(sent.size(), 1u);

    fromHost(clipboardData(true, ClipboardUtf8Text, "from host"));
    EXPECT_TRUE(ok);
    EXPECT_TRUE(secondOk);
    EXPECT_EQ(text, "from host");
}

TEST_F(BridgeTest, LargeHostImageArrivesInPieces)
{
    connect();
    fromHost(clipboardGrab(true, {ClipboardImagePng}));
    const std::string image(70000, '\x42');
    bool ok = false;
    std::string received;
    clipboard.pasteFrom("image/png", [&](bool done, std::string data) {
        ok = done;
        received = std::move(data);
    });
    fromHost(clipboardData(true, ClipboardImagePng, image));
    EXPECT_TRUE(ok);
    EXPECT_EQ(received, image);
}

TEST_F(BridgeTest, EmptyHostAnswerFailsThePaste)
{
    connect();
    fromHost(clipboardGrab(true, {ClipboardUtf8Text}));
    bool called = false;
    bool ok = true;
    clipboard.pasteFrom("text/plain", [&](bool done, std::string) {
        called = true;
        ok = done;
    });
    fromHost(clipboardData(true, ClipboardNone, std::string()));
    EXPECT_TRUE(called);
    EXPECT_FALSE(ok);
}

TEST_F(BridgeTest, PasteTimesOutWhenTheHostNeverAnswers)
{
    connect();
    fromHost(clipboardGrab(true, {ClipboardUtf8Text}));
    bool called = false;
    bool ok = true;
    clipboard.pasteFrom("text/plain", [&](bool done, std::string) {
        called = true;
        ok = done;
    });
    runFor(400ms);
    EXPECT_TRUE(called);
    EXPECT_FALSE(ok);
}

TEST_F(BridgeTest, HostReleaseWithdrawsOurSourceAndSendsNothing)
{
    connect();
    fromHost(clipboardGrab(true, {ClipboardUtf8Text}));
    fromHost(clipboardRelease(true));
    EXPECT_EQ(clipboard.withdraws, 1);
    EXPECT_FALSE(clipboard.owned);
    // Its clearing is reported as a guest change but there is nothing to release.
    EXPECT_TRUE(sent.empty());
}

TEST_F(BridgeTest, HostReleaseLeavesAGuestCopyAlone)
{
    connect();
    fromHost(clipboardGrab(true, {ClipboardUtf8Text}));
    clipboard.guestCopies({"text/plain"});
    sent.clear();
    fromHost(clipboardRelease(true));
    EXPECT_EQ(clipboard.withdraws, 0);
}

TEST_F(BridgeTest, SelectionsWeSetAreNeverAnnouncedBack)
{
    connect();
    fromHost(clipboardGrab(true, {ClipboardUtf8Text}));
    // The backend does not report our own source; the bridge sends nothing.
    EXPECT_TRUE(sent.empty());

    // A guest copy afterwards is announced, and ends the host's ownership.
    clipboard.guestCopies({"text/plain"});
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].type, uint32_t(ClipboardGrab));
    bool called = false;
    clipboard.pasteFrom("text/plain", [&](bool, std::string) { called = true; });
    EXPECT_TRUE(called);
    EXPECT_EQ(sent.size(), 1u);
}

TEST_F(BridgeTest, HostGrabEndsTheGuestGrab)
{
    connect();
    clipboard.guestCopies({"text/plain"});
    fromHost(clipboardGrab(true, {ClipboardUtf8Text}));
    sent.clear();
    fromHost(clipboardRequest(true, ClipboardUtf8Text));
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(parsed(sent[0]).type, uint32_t(ClipboardNone));
}

TEST_F(BridgeTest, OtherSelectionsAreIgnored)
{
    connect();
    std::string data(4, '\0');
    data[0] = 1;
    data += std::string("\x01\x00\x00\x00", 4);
    fromHost(encodeMessage(ClipboardGrab, data));
    EXPECT_EQ(clipboard.offers, 0);
}

TEST_F(BridgeTest, HostDisconnectStartsOver)
{
    connect();
    clipboard.guestCopies({"text/plain"});
    fromHost(encodeMessage(ClientDisconnected, std::string()));
    sent.clear();
    clipboard.guestCopies({"text/plain"});
    EXPECT_TRUE(sent.empty());
    hostAnnounces(false);
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].type, uint32_t(ClipboardGrab));
}
