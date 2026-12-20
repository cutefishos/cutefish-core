// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "vdagentprotocol.h"

#include <algorithm>
#include <cstring>

namespace vdagent {

// protocol, type, opaque, size
static constexpr size_t kMessageHeaderSize = 20;
static constexpr size_t kChunkHeaderSize = 8;
static constexpr uint32_t kMaxChunkSize = 64 * 1024;

static void append32(std::string &out, uint32_t value)
{
    out.append(reinterpret_cast<const char *>(&value), sizeof(value));
}

static uint32_t read32(const char *bytes)
{
    uint32_t value;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

ChunkReader::ChunkReader(size_t maxMessageData)
    : m_maxMessageData(maxMessageData)
{
}

void ChunkReader::reset()
{
    m_stream.clear();
    m_message.clear();
    m_chunkRemaining = 0;
    m_inChunk = false;
    m_skip = 0;
    m_failed = false;
}

bool ChunkReader::feed(const char *bytes, size_t size, std::vector<Message> &messages)
{
    if (m_failed)
        return false;
    m_stream.append(bytes, size);

    size_t offset = 0;
    while (offset < m_stream.size()) {
        if (!m_inChunk) {
            if (m_stream.size() - offset < kChunkHeaderSize)
                break;
            const uint32_t chunkSize = read32(m_stream.data() + offset + 4);
            if (chunkSize > kMaxChunkSize) {
                m_failed = true;
                return false;
            }
            offset += kChunkHeaderSize;
            m_chunkRemaining = chunkSize;
            m_inChunk = true;
        }

        const size_t take = std::min<size_t>(m_chunkRemaining, m_stream.size() - offset);
        if (m_skip > 0) {
            const size_t dropped = std::min(take, m_skip);
            m_skip -= dropped;
            // A dropped message's tail may be followed by the next message in the same chunk.
            m_message.append(m_stream, offset + dropped, take - dropped);
        } else {
            m_message.append(m_stream, offset, take);
        }
        offset += take;
        m_chunkRemaining -= uint32_t(take);
        if (m_chunkRemaining == 0)
            m_inChunk = false;
        extract(messages);
        if (m_failed)
            return false;
    }
    m_stream.erase(0, offset);
    return true;
}

void ChunkReader::extract(std::vector<Message> &messages)
{
    while (m_skip == 0 && m_message.size() >= kMessageHeaderSize) {
        const uint32_t protocol = read32(m_message.data());
        const uint32_t type = read32(m_message.data() + 4);
        const uint32_t size = read32(m_message.data() + 16);
        if (protocol != kProtocol) {
            m_failed = true;
            return;
        }
        if (size > m_maxMessageData) {
            const size_t available = m_message.size() - kMessageHeaderSize;
            m_message.clear();
            m_skip = size - available;
            continue;
        }
        if (m_message.size() < kMessageHeaderSize + size)
            return;
        Message message;
        message.type = type;
        message.data.assign(m_message, kMessageHeaderSize, size);
        messages.push_back(std::move(message));
        m_message.erase(0, kMessageHeaderSize + size);
    }
}

std::string encodeMessage(uint32_t type, std::string_view data)
{
    std::string message;
    message.reserve(kMessageHeaderSize + data.size());
    append32(message, kProtocol);
    append32(message, type);
    append32(message, 0);
    append32(message, 0);
    append32(message, uint32_t(data.size()));
    message.append(data);

    std::string out;
    out.reserve(message.size() + (message.size() / kMaxChunkData + 1) * kChunkHeaderSize);
    for (size_t offset = 0; offset < message.size(); offset += kMaxChunkData) {
        const size_t size = std::min(kMaxChunkData, message.size() - offset);
        append32(out, kClientPort);
        append32(out, uint32_t(size));
        out.append(message, offset, size);
    }
    return out;
}

std::string sessionDisplaySize(int width, int height)
{
    std::string data;
    append32(data, width);
    append32(data, height);
    return encodeMessage(kSessionDisplaySize, data);
}

std::optional<DisplaySize> parseSessionDisplaySize(std::string_view data)
{
    if (data.size() != 8)
        return std::nullopt;
    const uint32_t width = read32(data.data());
    const uint32_t height = read32(data.data() + 4);
    // Each absolute axis needs distinct endpoints.
    if (width < 2 || height < 2 || width > 65536 || height > 65536)
        return std::nullopt;
    return DisplaySize {int(width), int(height)};
}

void Capabilities::set(uint32_t capability)
{
    const size_t word = capability / 32;
    if (m_words.size() <= word)
        m_words.resize(word + 1, 0);
    m_words[word] |= uint32_t(1) << (capability % 32);
}

bool Capabilities::has(uint32_t capability) const
{
    const size_t word = capability / 32;
    return word < m_words.size() && (m_words[word] & (uint32_t(1) << (capability % 32)));
}

Capabilities Capabilities::fromWords(std::vector<uint32_t> words)
{
    Capabilities capabilities;
    capabilities.m_words = std::move(words);
    return capabilities;
}

Capabilities clipboardCapabilities()
{
    Capabilities capabilities;
    capabilities.set(CapClipboardByDemand);
    capabilities.set(CapClipboardSelection);
    capabilities.set(CapGuestLineEndLf);
    return capabilities;
}

std::string announceCapabilities(bool request, const Capabilities &capabilities)
{
    std::string data;
    append32(data, request ? 1 : 0);
    for (const uint32_t word : capabilities.words())
        append32(data, word);
    return encodeMessage(AnnounceCapabilities, data);
}

std::optional<Announcement> parseAnnouncement(std::string_view data)
{
    if (data.size() < sizeof(uint32_t) || data.size() % sizeof(uint32_t) != 0)
        return std::nullopt;
    Announcement announcement;
    announcement.request = read32(data.data()) != 0;
    std::vector<uint32_t> words;
    for (size_t offset = sizeof(uint32_t); offset < data.size(); offset += sizeof(uint32_t))
        words.push_back(read32(data.data() + offset));
    announcement.capabilities = Capabilities::fromWords(std::move(words));
    return announcement;
}

static void appendSelection(std::string &out, bool withSelection)
{
    if (withSelection)
        append32(out, kSelectionClipboard);
}

std::string clipboardGrab(bool withSelection, const std::vector<uint32_t> &types)
{
    std::string data;
    appendSelection(data, withSelection);
    for (const uint32_t type : types)
        append32(data, type);
    return encodeMessage(ClipboardGrab, data);
}

std::string clipboardRequest(bool withSelection, uint32_t type)
{
    std::string data;
    appendSelection(data, withSelection);
    append32(data, type);
    return encodeMessage(ClipboardRequest, data);
}

std::string clipboardRelease(bool withSelection)
{
    std::string data;
    appendSelection(data, withSelection);
    return encodeMessage(ClipboardRelease, data);
}

std::string clipboardData(bool withSelection, uint32_t type, std::string_view payload)
{
    std::string data;
    appendSelection(data, withSelection);
    append32(data, type);
    data.append(payload);
    return encodeMessage(Clipboard, data);
}

std::optional<ClipboardMessage> parseClipboard(uint32_t messageType, bool withSelection,
                                               std::string_view data)
{
    ClipboardMessage message;
    if (withSelection) {
        if (data.size() < sizeof(uint32_t))
            return std::nullopt;
        message.selection = uint8_t(data[0]);
        data.remove_prefix(sizeof(uint32_t));
    }

    switch (messageType) {
    case ClipboardGrab:
        if (data.size() % sizeof(uint32_t) != 0)
            return std::nullopt;
        for (size_t offset = 0; offset < data.size(); offset += sizeof(uint32_t))
            message.types.push_back(read32(data.data() + offset));
        return message;
    case ClipboardRequest:
        if (data.size() != sizeof(uint32_t))
            return std::nullopt;
        message.type = read32(data.data());
        return message;
    case ClipboardRelease:
        return message;
    case Clipboard:
        if (data.size() < sizeof(uint32_t))
            return std::nullopt;
        message.type = read32(data.data());
        message.payload.assign(data.substr(sizeof(uint32_t)));
        return message;
    default:
        return std::nullopt;
    }
}

} // namespace vdagent
