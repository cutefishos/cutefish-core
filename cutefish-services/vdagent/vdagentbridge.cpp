// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "vdagentbridge.h"

#include <algorithm>

#include "base/logging.h"

#include "log.h"

using namespace vdagent;

// Largest clipboard payload moved in either direction.
static constexpr size_t kMaxPayload = 32 * 1024 * 1024;

static const std::vector<std::string> kTextRead = {"text/plain;charset=utf-8", "UTF8_STRING", "text/plain",
                                                   "STRING"};
static const std::vector<std::string> kTextOffer = {"text/plain;charset=utf-8", "text/plain", "UTF8_STRING"};

static bool offers(const std::vector<std::string> &mimes, const std::string &mime)
{
    return std::find(mimes.begin(), mimes.end(), mime) != mimes.end();
}

static std::string textMime(const std::vector<std::string> &mimes)
{
    for (const auto &mime : kTextRead) {
        if (offers(mimes, mime))
            return mime;
    }
    return std::string();
}

static std::vector<uint32_t> typesOf(const std::vector<std::string> &mimes)
{
    std::vector<uint32_t> types;
    if (!textMime(mimes).empty())
        types.push_back(ClipboardUtf8Text);
    if (offers(mimes, "image/png"))
        types.push_back(ClipboardImagePng);
    return types;
}

static std::string readMime(const std::vector<std::string> &mimes, uint32_t type)
{
    if (type == ClipboardUtf8Text)
        return textMime(mimes);
    if (type == ClipboardImagePng && offers(mimes, "image/png"))
        return "image/png";
    return std::string();
}

static std::vector<std::string> offerMimes(const std::vector<uint32_t> &types)
{
    std::vector<std::string> mimes;
    for (const uint32_t type : types) {
        if (type == ClipboardUtf8Text)
            mimes.insert(mimes.end(), kTextOffer.begin(), kTextOffer.end());
        else if (type == ClipboardImagePng)
            mimes.push_back("image/png");
    }
    return mimes;
}

static uint32_t typeOfMime(const std::string &mime)
{
    if (mime == "image/png")
        return ClipboardImagePng;
    return offers(kTextOffer, mime) ? ClipboardUtf8Text : ClipboardNone;
}

VdAgentBridge::VdAgentBridge(GuestClipboard &clipboard, Send send, std::chrono::milliseconds fetchTimeout)
    : m_clipboard(clipboard)
    , m_send(std::move(send))
    , m_fetchTimeout(fetchTimeout)
{
    m_subscriptions.push_back(m_clipboard.selectionChanged.connect([this](std::vector<std::string> mimes) {
        guestSelectionChanged(mimes);
    }));
}

VdAgentBridge::~VdAgentBridge()
{
    releaseHost();
}

void VdAgentBridge::start()
{
    m_capabilities = clipboardCapabilities();
}

void VdAgentBridge::reset()
{
    m_reader.reset();
    m_hostAnnounced = false;
    m_hostByDemand = false;
    m_hostSelection = false;
    m_guestGrabbed = false;
    releaseHost();
}

bool VdAgentBridge::ready() const
{
    return m_hostAnnounced && m_hostByDemand;
}

bool VdAgentBridge::withSelection() const
{
    return m_hostSelection && m_capabilities.has(CapClipboardSelection);
}

bool VdAgentBridge::receive(const char *bytes, size_t size)
{
    std::vector<Message> messages;
    const bool ok = m_reader.feed(bytes, size, messages);
    for (const auto &message : messages)
        handle(message);
    return ok;
}

void VdAgentBridge::handle(const Message &message)
{
    CF_DEBUG(services::log()) << "vdagent: received message" << message.type << "of" << message.data.size()
                              << "bytes";
    switch (message.type) {
    case AnnounceCapabilities:
        announce(message.data);
        return;
    case ClientDisconnected:
        reset();
        return;
    case ClipboardGrab:
    case ClipboardRequest:
    case ClipboardRelease:
    case Clipboard: {
        if (!ready())
            return;
        const auto parsed = parseClipboard(message.type, withSelection(), message.data);
        if (!parsed || parsed->selection != kSelectionClipboard)
            return;
        if (message.type == ClipboardGrab)
            handleGrab(*parsed);
        else if (message.type == ClipboardRequest)
            handleRequest(*parsed);
        else if (message.type == ClipboardRelease)
            releaseHost();
        else
            handleData(*parsed);
        return;
    }
    default:
        return;
    }
}

void VdAgentBridge::announce(const std::string &data)
{
    const auto announcement = parseAnnouncement(data);
    if (!announcement)
        return;
    m_hostAnnounced = true;
    m_hostByDemand = announcement->capabilities.has(CapClipboardByDemand);
    m_hostSelection = announcement->capabilities.has(CapClipboardSelection);
    CF_DEBUG(services::log()) << "vdagent: host announced, clipboard on demand" << m_hostByDemand;
    if (ready() && !m_guestGrabbed && !typesOf(m_guestMimes).empty())
        grabForHost();
}

void VdAgentBridge::handleGrab(const ClipboardMessage &message)
{
    CF_DEBUG(services::log()) << "vdagent: host grabbed the clipboard," << message.types.size() << "types";
    m_guestGrabbed = false;
    failAllPending();
    const std::vector<std::string> mimes = offerMimes(message.types);
    if (mimes.empty()) {
        releaseHost();
        return;
    }
    m_hostOwns = true;
    m_clipboard.offer(mimes, [this](const std::string &mime, GuestClipboard::Done done) {
        const uint32_t type = typeOfMime(mime);
        if (type == ClipboardNone || !m_hostOwns) {
            done(false, std::string());
            return;
        }
        fetchFromHost(type, std::move(done));
    });
}

void VdAgentBridge::handleRequest(const ClipboardMessage &message)
{
    const uint32_t type = message.type;
    const bool selection = withSelection();
    const std::string mime = m_guestGrabbed ? readMime(m_guestMimes, type) : std::string();
    CF_DEBUG(services::log()) << "vdagent: host requested type" << type << "as" << mime;
    if (mime.empty()) {
        m_send(clipboardData(selection, ClipboardNone, std::string()));
        return;
    }
    m_clipboard.read(mime, [this, type, selection](bool ok, std::string data) {
        if (!ok || data.size() > kMaxPayload) {
            m_send(clipboardData(selection, ClipboardNone, std::string()));
            return;
        }
        m_send(clipboardData(selection, type, data));
    });
}

void VdAgentBridge::handleData(const ClipboardMessage &message)
{
    if (message.type == ClipboardNone) {
        failAllPending();
        return;
    }
    if (message.payload.size() > kMaxPayload) {
        finishPending(message.type, false, std::string());
        return;
    }
    finishPending(message.type, true, message.payload);
}

void VdAgentBridge::releaseHost()
{
    failAllPending();
    if (!m_hostOwns)
        return;
    m_hostOwns = false;
    m_clipboard.withdraw();
}

void VdAgentBridge::guestSelectionChanged(const std::vector<std::string> &mimes)
{
    m_guestMimes = mimes;
    // The selection no longer belongs to the host's source.
    m_hostOwns = false;
    failAllPending();
    if (!ready())
        return;
    if (typesOf(mimes).empty()) {
        if (m_guestGrabbed) {
            m_guestGrabbed = false;
            m_send(clipboardRelease(withSelection()));
        }
        return;
    }
    grabForHost();
}

void VdAgentBridge::grabForHost()
{
    m_guestGrabbed = true;
    m_send(clipboardGrab(withSelection(), typesOf(m_guestMimes)));
}

void VdAgentBridge::fetchFromHost(uint32_t type, GuestClipboard::Done done)
{
    auto [it, inserted] = m_pending.try_emplace(type);
    it->second.waiting.push_back(std::move(done));
    if (!inserted)
        return;
    it->second.timeout = std::make_unique<cutefish::base::Timer>();
    it->second.timeout->setSingleShot(true);
    it->second.timeout->onTimeout = [this, type] {
        finishPending(type, false, std::string());
    };
    it->second.timeout->start(m_fetchTimeout);
    m_send(clipboardRequest(withSelection(), type));
}

void VdAgentBridge::finishPending(uint32_t type, bool ok, const std::string &data)
{
    const auto it = m_pending.find(type);
    if (it == m_pending.end())
        return;
    auto waiting = std::move(it->second.waiting);
    // The timer may be the caller and may be destroyed in its own callback.
    auto timeout = std::move(it->second.timeout);
    m_pending.erase(it);
    for (auto &done : waiting)
        done(ok, data);
}

void VdAgentBridge::failAllPending()
{
    while (!m_pending.empty())
        finishPending(m_pending.begin()->first, false, std::string());
}
