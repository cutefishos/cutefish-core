#ifndef CLIPBOARD_H
#define CLIPBOARD_H

#include <memory>
#include <vector>

#include "base/signal.h"
#include "base/timer.h"

class WaylandClipboard;

// Keeps the clipboard's contents once the application that copied them quits:
// every new selection is read and offered again from this process.
class Clipboard
{
public:
    Clipboard();
    ~Clipboard();

    Clipboard(const Clipboard &) = delete;
    Clipboard &operator=(const Clipboard &) = delete;

private:
    void onDataChanged();
    void publish();

    std::unique_ptr<WaylandClipboard> m_waylandClipboard;
    cutefish::base::Timer m_publishTimer;
    std::vector<cutefish::base::Subscription> m_subscriptions;
};

#endif // CLIPBOARD_H
