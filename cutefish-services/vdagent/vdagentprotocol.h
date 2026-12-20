// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The SPICE guest agent protocol (spice-protocol's vd_agent.h) as bytes in and
// messages out, with no I/O.
namespace vdagent {

constexpr uint32_t kProtocol = 1;
constexpr uint32_t kClientPort = 1;
// The most a chunk carries.
constexpr size_t kMaxChunkData = 2048;

enum MessageType : uint32_t {
    MouseState = 1,
    MonitorsConfig,
    Reply,
    Clipboard,
    DisplayConfig,
    AnnounceCapabilities,
    ClipboardGrab,
    ClipboardRequest,
    ClipboardRelease,
    FileXferStart,
    FileXferStatus,
    FileXferData,
    ClientDisconnected,
    MaxClipboard,
    AudioVolumeSync,
    GraphicsDeviceInfo,
};

enum ClipboardType : uint32_t {
    ClipboardNone = 0,
    ClipboardUtf8Text,
    ClipboardImagePng,
};

enum Capability : uint32_t {
    CapMouseState = 0,
    CapClipboardByDemand = 5,
    CapClipboardSelection = 6,
    CapGuestLineEndLf = 8,
};

constexpr uint8_t kSelectionClipboard = 0;

struct Message
{
    uint32_t type = 0;
    std::string data;
};

// Chunks off a byte stream, put back together as messages. A message larger
// than the limit is read and dropped.
class ChunkReader
{
public:
    explicit ChunkReader(size_t maxMessageData = 64 * 1024 * 1024);

    // False once the stream cannot be parsed any more.
    bool feed(const char *bytes, size_t size, std::vector<Message> &messages);
    void reset();

private:
    void extract(std::vector<Message> &messages);

    size_t m_maxMessageData;
    std::string m_stream;
    std::string m_message;
    uint32_t m_chunkRemaining = 0;
    bool m_inChunk = false;
    size_t m_skip = 0;
    bool m_failed = false;
};

// One message as the chunks that carry it.
std::string encodeMessage(uint32_t type, std::string_view data);

// Private to the session socket. The host never sends or receives this message.
constexpr uint32_t kSessionDisplaySize = 0x80000001;

struct DisplaySize
{
    int width = 0;
    int height = 0;

    bool operator==(const DisplaySize &) const = default;
};

std::string sessionDisplaySize(int width, int height);
std::optional<DisplaySize> parseSessionDisplaySize(std::string_view data);

class Capabilities
{
public:
    void set(uint32_t capability);
    bool has(uint32_t capability) const;
    const std::vector<uint32_t> &words() const { return m_words; }

    static Capabilities fromWords(std::vector<uint32_t> words);

private:
    std::vector<uint32_t> m_words;
};

// What the session agent offers the host: clipboard on demand, selections, LF line ends.
Capabilities clipboardCapabilities();

std::string announceCapabilities(bool request, const Capabilities &capabilities);

struct Announcement
{
    bool request = false;
    Capabilities capabilities;
};

std::optional<Announcement> parseAnnouncement(std::string_view data);

// The clipboard messages, with the selection field when both sides negotiated it.
struct ClipboardMessage
{
    uint8_t selection = kSelectionClipboard;
    uint32_t type = ClipboardNone;
    std::vector<uint32_t> types;
    std::string payload;
};

std::string clipboardGrab(bool withSelection, const std::vector<uint32_t> &types);
std::string clipboardRequest(bool withSelection, uint32_t type);
std::string clipboardRelease(bool withSelection);
std::string clipboardData(bool withSelection, uint32_t type, std::string_view payload);

std::optional<ClipboardMessage> parseClipboard(uint32_t messageType, bool withSelection,
                                               std::string_view data);

} // namespace vdagent
