/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/HashMap.h>
#include <AK/JsonValue.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibGfx/Cursor.h>
#include <LibWebView/GXCursors.h>
#include <QCursor>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QPointer>

class QTimer;
class QWidget;

namespace Ladybird {

// The cursors of GX mods, which the browser shows in place of the system's, in pages and in its own windows alike. Every
// cursor that a widget of the browser sets is swapped for the mod's cursor of its type, if the mod has one, and a
// window shows the mod's arrow where its widgets set no cursor of their own. See WebView::GxCursor.
class GXCursors final : public QObject {
    Q_OBJECT

public:
    static GXCursors& the();

    // The active cursors changed, as the appearance of GX mods tells: {"mod","variant","version"}, or null while they
    // are off. The cursors themselves come from the Hub, which reads them.
    void appearance_changed(JsonValue const& cursors);
    // The Hub read the cursors that the request asked for.
    void cursors_loaded(u64 request_id, Vector<WebView::GxCursor>);
    // Shows these cursors from now on, or the system's if there are none.
    void set_cursors(Vector<WebView::GxCursor>);
    bool has_cursors() const { return !m_cursors.is_empty(); }

    // Shows the mod's cursor that the page asked for in the widget, and returns whether the mod has one. A page that
    // asks for a cursor that the mod does not have gets the system's cursor that it is like, which the mod may have.
    bool show_page_cursor(QWidget&, Gfx::StandardCursor);

    // The cursor of the mod for the cursor type (such as "HAND"), as the widget's screen shows it, if the mod has one.
    Optional<QCursor> cursor_of_kind(StringView kind, QWidget const&) const;
    // The cursor to show for the cursor of Qt, the mod's if it has one, as the widget's screen shows it. For cursors
    // that the whole application shows for a while, as QApplication::setOverrideCursor() does, which no widget sets.
    QCursor cursor_for_shape(Qt::CursorShape, QWidget const&) const;

    virtual bool eventFilter(QObject*, QEvent*) override;

signals:
    // The cursors changed, so that a widget that shows a cursor of its own shows the new one.
    void cursors_changed();

private:
    GXCursors();

    struct Image {
        QImage image;
        QPoint hotspot;
    };
    struct Cursor {
        Vector<Vector<Image>> frames;
        Vector<WebView::GxCursorStep> steps;
        u64 duration_ms { 0 };
    };

    // The step of the cursor's animation that shows now.
    size_t current_step(Cursor const&) const;
    Optional<QCursor> cursor_of(String const& kind, Cursor const&, size_t frame, qreal device_pixel_ratio) const;
    Cursor const* first_cursor_of(ReadonlySpan<StringView> kinds, String& kind) const;

    // Shows the mod's cursor of the first of the types that it has in the widget, or returns false.
    bool show(QWidget&, ReadonlySpan<StringView> kinds);
    // A widget set a cursor of its own, or none, which the mod's cursor of its type takes the place of.
    void widget_cursor_changed(QWidget&);
    void show_arrow_in_window(QWidget&);
    void apply_to_every_widget();
    void advance_animations();

    HashMap<String, Cursor> m_cursors;
    Optional<JsonValue> m_active;
    u64 m_request { 0 };
    bool m_is_applying { false };

    // NB: The cursors of a scale are made once, by type, frame and the scale in hundredths.
    mutable HashMap<String, QCursor> m_made_cursors;

    // The widgets that show an animated cursor, and its type.
    struct Animated {
        QPointer<QWidget> widget;
        String kind;
        size_t step { 0 };
    };
    Vector<Animated> m_animated;
    QTimer* m_animation_timer { nullptr };
    QElapsedTimer m_clock;
};

}
