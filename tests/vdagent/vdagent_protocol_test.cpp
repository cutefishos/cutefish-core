// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include <cstring>
#include <gtest/gtest.h>

#include "selectionfilter.h"
#include "vdagentprotocol.h"

using namespace vdagent;

static uint32_t word(const std::string &bytes, size_t offset)
{
    uint32_t value;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

TEST(VdAgentProtocol, SmallMessageIsOneChunk)
{
    const std::string bytes = encodeMessage(ClipboardRequest, std::string("abcd"));
    // chunk header, message header, data
    ASSERT_EQ(bytes.size(), 8u + 20u + 4u);
    EXPECT_EQ(word(bytes, 0), kClientPort);
    EXPECT_EQ(word(bytes, 4), 24u);
    EXPECT_EQ(word(bytes, 8), kProtocol);
    EXPECT_EQ(word(bytes, 12), uint32_t(ClipboardRequest));
    EXPECT_EQ(word(bytes, 24), 4u);
    EXPECT_EQ(bytes.substr(28), "abcd");
}

TEST(VdAgentProtocol, LargeMessageIsSplitIntoChunksOfAtMost2048)
{
    const std::string payload(5000, 'x');
    const std::string bytes = encodeMessage(Clipboard, payload);
    size_t offset = 0;
    size_t chunks = 0;
    size_t carried = 0;
    while (offset < bytes.size()) {
        EXPECT_EQ(word(bytes, offset), kClientPort);
        const uint32_t size = word(bytes, offset + 4);
        EXPECT_LE(size, kMaxChunkData);
        carried += size;
        offset += 8 + size;
        ++chunks;
    }
    EXPECT_EQ(offset, bytes.size());
    EXPECT_EQ(chunks, 3u);
    EXPECT_EQ(carried, 20u + payload.size());
}

TEST(VdAgentProtocol, ReaderReassemblesAMessageFedByteByByte)
{
    const std::string payload(4500, 'q');
    const std::string bytes = encodeMessage(Clipboard, payload);
    ChunkReader reader;
    std::vector<Message> messages;
    for (size_t i = 0; i < bytes.size(); ++i) {
        ASSERT_TRUE(reader.feed(bytes.data() + i, 1, messages));
        if (i + 1 < bytes.size())
            EXPECT_TRUE(messages.empty());
    }
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].type, uint32_t(Clipboard));
    EXPECT_EQ(messages[0].data, payload);
}

TEST(VdAgentProtocol, ReaderSplitsMessagesFedTogether)
{
    const std::string bytes = encodeMessage(ClipboardRelease, std::string())
            + encodeMessage(ClipboardRequest, std::string("wxyz")) + encodeMessage(Clipboard, std::string(3000, 'a'));
    ChunkReader reader;
    std::vector<Message> messages;
    ASSERT_TRUE(reader.feed(bytes.data(), bytes.size(), messages));
    ASSERT_EQ(messages.size(), 3u);
    EXPECT_EQ(messages[0].type, uint32_t(ClipboardRelease));
    EXPECT_EQ(messages[1].data, "wxyz");
    EXPECT_EQ(messages[2].data.size(), 3000u);
}

TEST(VdAgentProtocol, ReaderDropsAnOversizedMessageAndKeepsTheNext)
{
    const std::string bytes = encodeMessage(Clipboard, std::string(10000, 'b'))
            + encodeMessage(ClipboardRequest, std::string("okok"));
    ChunkReader reader(1000);
    std::vector<Message> messages;
    ASSERT_TRUE(reader.feed(bytes.data(), bytes.size(), messages));
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].type, uint32_t(ClipboardRequest));
    EXPECT_EQ(messages[0].data, "okok");
}

TEST(VdAgentProtocol, ReaderFailsOnAWrongProtocolVersion)
{
    std::string bytes = encodeMessage(ClipboardRelease, std::string());
    bytes[8] = 7;
    ChunkReader reader;
    std::vector<Message> messages;
    EXPECT_FALSE(reader.feed(bytes.data(), bytes.size(), messages));
    EXPECT_TRUE(messages.empty());
}

TEST(VdAgentProtocol, CapabilitiesRoundTrip)
{
    Capabilities capabilities;
    capabilities.set(CapClipboardByDemand);
    capabilities.set(CapClipboardSelection);
    const std::string bytes = announceCapabilities(true, capabilities);

    ChunkReader reader;
    std::vector<Message> messages;
    ASSERT_TRUE(reader.feed(bytes.data(), bytes.size(), messages));
    ASSERT_EQ(messages.size(), 1u);
    ASSERT_EQ(messages[0].type, uint32_t(AnnounceCapabilities));
    const auto parsed = parseAnnouncement(messages[0].data);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_TRUE(parsed->request);
    EXPECT_TRUE(parsed->capabilities.has(CapClipboardByDemand));
    EXPECT_TRUE(parsed->capabilities.has(CapClipboardSelection));
    EXPECT_FALSE(parsed->capabilities.has(CapGuestLineEndLf));
    EXPECT_FALSE(parsed->capabilities.has(200));
}

TEST(VdAgentProtocol, ClipboardMessagesCarrySelectionOnlyWhenNegotiated)
{
    const auto parse = [](const std::string &bytes) {
        ChunkReader reader;
        std::vector<Message> messages;
        reader.feed(bytes.data(), bytes.size(), messages);
        return messages.at(0);
    };

    const Message with = parse(clipboardGrab(true, {ClipboardUtf8Text, ClipboardImagePng}));
    EXPECT_EQ(with.data.size(), 12u);
    const auto grabWith = parseClipboard(ClipboardGrab, true, with.data);
    ASSERT_TRUE(grabWith.has_value());
    EXPECT_EQ(grabWith->selection, kSelectionClipboard);
    EXPECT_EQ(grabWith->types, (std::vector<uint32_t> {ClipboardUtf8Text, ClipboardImagePng}));

    const Message without = parse(clipboardGrab(false, {ClipboardUtf8Text}));
    EXPECT_EQ(without.data.size(), 4u);
    const auto grabWithout = parseClipboard(ClipboardGrab, false, without.data);
    ASSERT_TRUE(grabWithout.has_value());
    EXPECT_EQ(grabWithout->types, (std::vector<uint32_t> {ClipboardUtf8Text}));

    const auto data = parseClipboard(Clipboard, true, parse(clipboardData(true, ClipboardUtf8Text, "hello")).data);
    ASSERT_TRUE(data.has_value());
    EXPECT_EQ(data->type, uint32_t(ClipboardUtf8Text));
    EXPECT_EQ(data->payload, "hello");

    const auto request = parseClipboard(ClipboardRequest, false, parse(clipboardRequest(false, ClipboardImagePng)).data);
    ASSERT_TRUE(request.has_value());
    EXPECT_EQ(request->type, uint32_t(ClipboardImagePng));

    EXPECT_FALSE(parseClipboard(ClipboardRequest, true, std::string("ab")).has_value());
}

TEST(SelectionFilter, OwnSourceIsNotReported)
{
    EXPECT_FALSE(reportedFormats({"text/plain", kVdAgentMarker, kServicesMarker}).has_value());
}

TEST(SelectionFilter, ServicesMarkerAloneIsReported)
{
    const auto reported = reportedFormats({"text/plain", kServicesMarker});
    ASSERT_TRUE(reported.has_value());
    EXPECT_EQ(reported->size(), 2u);
}

TEST(SelectionFilter, PasswordHintReportsNothing)
{
    const auto reported = reportedFormats({"text/plain", kPasswordHint});
    ASSERT_TRUE(reported.has_value());
    EXPECT_TRUE(reported->empty());
}
