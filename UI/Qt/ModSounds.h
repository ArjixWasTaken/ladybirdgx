/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/StringView.h>
#include <AK/Time.h>
#include <QObject>
#include <QPointer>
#include <QTimer>

class QKeyEvent;

namespace Ladybird {

class BrowserWindow;

// What the sounds of GX mods follow in the UI: clicks of its controls, the pointer over them, tabs that open and close,
// typing, and how active the user is. It tells the Hub, which plays them, only the kind of each, never which key or
// where, and nothing while a private window has the focus. See WebView::GXModSounds.
class ModSounds final : public QObject {
    Q_OBJECT

public:
    static ModSounds& the();

    // Which sounds the active mods have, as the Hub tells.
    void set_active(bool music, bool browser_sounds, bool keyboard_sounds);

    // A key went to a field or a page.
    void key_pressed(QKeyEvent const&);
    void tab_opened();
    void tab_closed();

protected:
    virtual bool eventFilter(QObject*, QEvent*) override;

private:
    ModSounds();

    bool is_active() const { return m_music || m_browser_sounds || m_keyboard_sounds; }
    void play(StringView event);
    void add_activity(float amount);
    void send_activity();
    void update_context();

    bool m_music { false };
    bool m_browser_sounds { false };
    bool m_keyboard_sounds { false };
    bool m_filters_events { false };

    float m_pending_activity { 0 };
    QTimer m_activity_timer;
    MonotonicTime m_last_move { MonotonicTime::now_coarse() };

    // NB: An event reaches the filter again as it goes to each parent of the widget that ignores it.
    int m_last_event_type { 0 };
    u64 m_last_event_timestamp { 0 };

    QPointer<BrowserWindow> m_last_window;
    bool m_private_focused { false };
    bool m_context_known { false };
    bool m_sent_focused { false };
    bool m_sent_private { false };
};

}
