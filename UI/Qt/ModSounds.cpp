/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/ModSounds.h>

#include <QAbstractButton>
#include <QApplication>
#include <QEnterEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QPushButton>
#include <QWheelEvent>

namespace Ladybird {

// How much each thing that the user does adds to how active they are, which the music follows.
static constexpr float key_activity = 0.05f;
static constexpr float click_activity = 0.08f;
static constexpr float wheel_activity = 0.012f;
static constexpr float move_activity = 0.0012f;

// NB: Activity goes to the Hub at most this often, and the pointer's moves count at most this often.
static constexpr int activity_interval_ms = 100;
static constexpr auto move_interval = AK::Duration::from_milliseconds(16);

ModSounds& ModSounds::the()
{
    static ModSounds* s_the = new ModSounds();
    return *s_the;
}

ModSounds::ModSounds()
{
    m_activity_timer.setSingleShot(true);
    m_activity_timer.setInterval(activity_interval_ms);
    connect(&m_activity_timer, &QTimer::timeout, this, [this] { send_activity(); });
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](auto) { update_context(); });
    connect(qApp, &QGuiApplication::focusWindowChanged, this, [this](auto*) { update_context(); });
}

void ModSounds::set_active(bool music, bool browser_sounds, bool keyboard_sounds)
{
    m_music = music;
    m_browser_sounds = browser_sounds;
    m_keyboard_sounds = keyboard_sounds;

    // NB: Without any sounds, nothing that the user does is looked at.
    if (is_active() && !m_filters_events)
        qApp->installEventFilter(this);
    else if (!is_active() && m_filters_events)
        qApp->removeEventFilter(this);
    m_filters_events = is_active();

    if (is_active()) {
        m_context_known = false;
        update_context();
    }
}

void ModSounds::play(StringView event)
{
    if (m_private_focused)
        return;
    if (auto* hub = HubConnection::the_if_connected())
        hub->async_gx_mod_sound(MUST(String::from_utf8(event)));
}

void ModSounds::add_activity(float amount)
{
    if (!m_music || m_private_focused)
        return;
    m_pending_activity += amount;
    if (!m_activity_timer.isActive())
        m_activity_timer.start();
}

void ModSounds::send_activity()
{
    auto amount = exchange(m_pending_activity, 0.0f);
    if (amount <= 0 || m_private_focused)
        return;
    if (auto* hub = HubConnection::the_if_connected())
        hub->async_gx_mod_activity(amount);
}

void ModSounds::key_pressed(QKeyEvent const& event)
{
    if (!is_active() || event.isAutoRepeat())
        return;
    // NB: A shortcut is no typing.
    if (event.modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return;
    StringView sound;
    switch (event.key()) {
    case Qt::Key_Backspace:
    case Qt::Key_Delete:
        sound = "TYPING_BACKSPACE"sv;
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        sound = "TYPING_ENTER"sv;
        break;
    case Qt::Key_Space:
        sound = "TYPING_SPACE"sv;
        break;
    default:
        if (event.text().isEmpty() || !event.text().at(0).isPrint())
            return;
        sound = "TYPING_LETTER"sv;
        break;
    }
    if (m_keyboard_sounds)
        play(sound);
    add_activity(key_activity);
}

void ModSounds::tab_opened()
{
    if (m_browser_sounds)
        play("TAB_INSERT"sv);
}

void ModSounds::tab_closed()
{
    if (m_browser_sounds)
        play("TAB_CLOSE"sv);
}

bool ModSounds::eventFilter(QObject* object, QEvent* event)
{
    auto type = event->type();
    if (!object->isWidgetType() || !is_active())
        return false;
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease && type != QEvent::MouseMove && type != QEvent::Wheel && type != QEvent::Enter && type != QEvent::Leave)
        return false;

    if (event->isInputEvent()) {
        auto timestamp = static_cast<QInputEvent*>(event)->timestamp();
        if (type == m_last_event_type && timestamp == m_last_event_timestamp)
            return false;
        m_last_event_type = type;
        m_last_event_timestamp = timestamp;
    }

    auto* button = qobject_cast<QAbstractButton*>(object);
    auto is_live_button = button && button->isEnabled() && button->isVisible();
    switch (type) {
    case QEvent::MouseButtonPress:
        add_activity(click_activity);
        break;
    case QEvent::MouseButtonRelease:
        if (m_browser_sounds && is_live_button && button->rect().contains(static_cast<QMouseEvent*>(event)->position().toPoint())) {
            auto* push_button = qobject_cast<QPushButton*>(button);
            if (button->isCheckable())
                play("SWITCH_TOGGLE"sv);
            else if (push_button && push_button->isDefault())
                play("IMPORTANT_CLICK"sv);
            else
                play("CLICK"sv);
        }
        break;
    case QEvent::Wheel: {
        auto steps = AK::abs(static_cast<QWheelEvent*>(event)->angleDelta().y()) / 120.0f;
        add_activity(wheel_activity * max(1.0f, steps));
        break;
    }
    case QEvent::MouseMove: {
        auto now = MonotonicTime::now_coarse();
        if (now - m_last_move >= move_interval) {
            m_last_move = now;
            add_activity(move_activity);
        }
        break;
    }
    case QEvent::Enter:
        if (m_browser_sounds && is_live_button)
            play("HOVER"sv);
        break;
    case QEvent::Leave:
        if (m_browser_sounds && is_live_button)
            play("HOVER_UP"sv);
        break;
    default:
        break;
    }
    return false;
}

// NB: Whether a window is private is that of the browser window that last had the focus, so that a menu or a popover
//     of it counts as it does.
void ModSounds::update_context()
{
    if (!is_active())
        return;
    for (auto* widget = QApplication::activeWindow(); widget; widget = widget->parentWidget()) {
        if (auto* window = qobject_cast<BrowserWindow*>(widget)) {
            m_last_window = window;
            break;
        }
    }
    auto focused = QGuiApplication::applicationState() == Qt::ApplicationActive;
    m_private_focused = m_last_window && m_last_window->is_private() == WebView::IsPrivate::Yes;
    if (m_context_known && focused == m_sent_focused && m_private_focused == m_sent_private)
        return;
    m_context_known = true;
    m_sent_focused = focused;
    m_sent_private = m_private_focused;
    if (auto* hub = HubConnection::the_if_connected())
        hub->async_gx_mod_sound_context(focused, m_private_focused);
}

}
