/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/NeverDestroyed.h>
#include <AK/TemporaryChange.h>
#include <LibGfx/Bitmap.h>
#include <UI/Qt/GXCursors.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/Icon.h>

#include <QApplication>
#include <QEvent>
#include <QPixmap>
#include <QTimer>
#include <QWidget>

namespace Ladybird {

// NB: As in Windows, which GX's cursor files are made for, a cursor is as large as 32 pixels of the screen at 100%.
static constexpr int cursor_size = 32;
static constexpr int animation_interval_ms = 16;

// The cursor that a widget set itself, which the mod's cursor shows in place of.
static constexpr char const* own_shape_property = "ladybirdGXCursorShape";
// A window that sets no cursor of its own, which the mod's arrow is given to, so that its widgets show it.
static constexpr char const* window_arrow_property = "ladybirdGXCursorWindowArrow";
// The cursor of the mod that a widget shows, by the cache key of its pixmap, as Qt tells a widget again of the cursor
// that it shows, as when the pointer enters its window.
static constexpr char const* shown_cursor_property = "ladybirdGXCursorShown";

static constexpr StringView pointer_kinds[] = { "POINTER"sv };

// The cursor types of GX mods for a cursor of Qt, the first that a mod has of them showing.
static ReadonlySpan<StringView> kinds_of_shape(Qt::CursorShape shape)
{
    static constexpr StringView arrow[] = { "POINTER"sv };
    static constexpr StringView pointing_hand[] = { "HAND"sv };
    static constexpr StringView i_beam[] = { "I_BEAM"sv };
    static constexpr StringView cross[] = { "CROSS"sv, "CELL"sv };
    static constexpr StringView wait[] = { "WAIT"sv, "PROGRESS"sv };
    static constexpr StringView busy[] = { "PROGRESS"sv, "WAIT"sv };
    static constexpr StringView forbidden[] = { "NOT_ALLOWED"sv, "NO_DROP"sv };
    static constexpr StringView whats_this[] = { "HELP"sv };
    static constexpr StringView open_hand[] = { "GRAB"sv };
    static constexpr StringView closed_hand[] = { "GRABBING"sv };
    static constexpr StringView drag_copy[] = { "COPY"sv };
    static constexpr StringView drag_link[] = { "ALIAS"sv };
    static constexpr StringView move[] = { "MOVE"sv, "MIDDLE_PANNING"sv };
    static constexpr StringView size_horizontal[] = { "EAST_WEST_RESIZE"sv, "COLUMN_RESIZE"sv, "EAST_RESIZE"sv, "WEST_RESIZE"sv };
    static constexpr StringView size_vertical[] = { "NORTH_SOUTH_RESIZE"sv, "ROW_RESIZE"sv, "NORTH_RESIZE"sv, "SOUTH_RESIZE"sv };
    static constexpr StringView size_forward_diagonal[] = { "NORTH_WEST_SOUTH_EAST_RESIZE"sv, "NORTH_WEST_RESIZE"sv, "SOUTH_EAST_RESIZE"sv };
    static constexpr StringView size_backward_diagonal[] = { "NORTH_EAST_SOUTH_WEST_RESIZE"sv, "NORTH_EAST_RESIZE"sv, "SOUTH_WEST_RESIZE"sv };
    static constexpr StringView split_horizontal[] = { "COLUMN_RESIZE"sv, "EAST_WEST_RESIZE"sv };
    static constexpr StringView split_vertical[] = { "ROW_RESIZE"sv, "NORTH_SOUTH_RESIZE"sv };

    switch (shape) {
    case Qt::ArrowCursor:
        return arrow;
    case Qt::PointingHandCursor:
        return pointing_hand;
    case Qt::IBeamCursor:
        return i_beam;
    case Qt::CrossCursor:
        return cross;
    case Qt::WaitCursor:
        return wait;
    case Qt::BusyCursor:
        return busy;
    case Qt::ForbiddenCursor:
        return forbidden;
    case Qt::WhatsThisCursor:
        return whats_this;
    case Qt::OpenHandCursor:
        return open_hand;
    case Qt::ClosedHandCursor:
        return closed_hand;
    case Qt::DragCopyCursor:
        return drag_copy;
    case Qt::DragLinkCursor:
        return drag_link;
    case Qt::SizeAllCursor:
    case Qt::DragMoveCursor:
        return move;
    case Qt::SizeHorCursor:
        return size_horizontal;
    case Qt::SizeVerCursor:
        return size_vertical;
    case Qt::SizeFDiagCursor:
        return size_forward_diagonal;
    case Qt::SizeBDiagCursor:
        return size_backward_diagonal;
    case Qt::SplitHCursor:
        return split_horizontal;
    case Qt::SplitVCursor:
        return split_vertical;
    default:
        return {};
    }
}

// The cursor type of GX mods for a cursor that a page asks for, which Qt may have no cursor of its own for.
static Optional<StringView> kind_of_page_cursor(Gfx::StandardCursor cursor)
{
    switch (cursor) {
    case Gfx::StandardCursor::Arrow:
        return "POINTER"sv;
    case Gfx::StandardCursor::Crosshair:
        return "CROSS"sv;
    case Gfx::StandardCursor::IBeam:
        return "I_BEAM"sv;
    case Gfx::StandardCursor::ResizeHorizontal:
        return "EAST_WEST_RESIZE"sv;
    case Gfx::StandardCursor::ResizeVertical:
        return "NORTH_SOUTH_RESIZE"sv;
    case Gfx::StandardCursor::ResizeDiagonalTLBR:
        return "NORTH_WEST_SOUTH_EAST_RESIZE"sv;
    case Gfx::StandardCursor::ResizeDiagonalBLTR:
        return "NORTH_EAST_SOUTH_WEST_RESIZE"sv;
    case Gfx::StandardCursor::ResizeColumn:
        return "COLUMN_RESIZE"sv;
    case Gfx::StandardCursor::ResizeRow:
        return "ROW_RESIZE"sv;
    case Gfx::StandardCursor::Hand:
        return "HAND"sv;
    case Gfx::StandardCursor::Help:
        return "HELP"sv;
    case Gfx::StandardCursor::OpenHand:
        return "GRAB"sv;
    case Gfx::StandardCursor::Drag:
        return "GRABBING"sv;
    case Gfx::StandardCursor::DragCopy:
        return "COPY"sv;
    case Gfx::StandardCursor::DragLink:
        return "ALIAS"sv;
    case Gfx::StandardCursor::Move:
    case Gfx::StandardCursor::AllScroll:
        return "MOVE"sv;
    case Gfx::StandardCursor::Wait:
        return "WAIT"sv;
    case Gfx::StandardCursor::Progress:
        return "PROGRESS"sv;
    case Gfx::StandardCursor::Disallowed:
        return "NOT_ALLOWED"sv;
    case Gfx::StandardCursor::ZoomIn:
        return "ZOOM_IN"sv;
    case Gfx::StandardCursor::ZoomOut:
        return "ZOOM_OUT"sv;
    case Gfx::StandardCursor::Cell:
        return "CELL"sv;
    case Gfx::StandardCursor::ContextMenu:
        return "CONTEXT_MENU"sv;
    case Gfx::StandardCursor::VerticalText:
        return "VERTICAL_TEXT"sv;
    case Gfx::StandardCursor::NoDrop:
        return "NO_DROP"sv;
    case Gfx::StandardCursor::ResizeNorth:
        return "NORTH_RESIZE"sv;
    case Gfx::StandardCursor::ResizeEast:
        return "EAST_RESIZE"sv;
    case Gfx::StandardCursor::ResizeSouth:
        return "SOUTH_RESIZE"sv;
    case Gfx::StandardCursor::ResizeWest:
        return "WEST_RESIZE"sv;
    case Gfx::StandardCursor::ResizeNorthEast:
        return "NORTH_EAST_RESIZE"sv;
    case Gfx::StandardCursor::ResizeNorthWest:
        return "NORTH_WEST_RESIZE"sv;
    case Gfx::StandardCursor::ResizeSouthEast:
        return "SOUTH_EAST_RESIZE"sv;
    case Gfx::StandardCursor::ResizeSouthWest:
        return "SOUTH_WEST_RESIZE"sv;
    case Gfx::StandardCursor::None:
    case Gfx::StandardCursor::Hidden:
    case Gfx::StandardCursor::Eyedropper:
        return {};
    }
    VERIFY_NOT_REACHED();
}

GXCursors& GXCursors::the()
{
    static NeverDestroyed<GXCursors*> cursors { new GXCursors };
    return **cursors;
}

GXCursors::GXCursors()
{
    m_animation_timer = new QTimer(this);
    m_animation_timer->setInterval(animation_interval_ms);
    QObject::connect(m_animation_timer, &QTimer::timeout, this, [this] { advance_animations(); });
    m_clock.start();
    qApp->installEventFilter(this);
}

void GXCursors::appearance_changed(JsonValue const& cursors)
{
    if (!cursors.is_object()) {
        m_active.clear();
        ++m_request;
        if (has_cursors())
            set_cursors({});
        return;
    }
    if (m_active.has_value() && m_active->serialized() == cursors.serialized())
        return;
    m_active = cursors;
    if (auto* hub = HubConnection::the_if_connected())
        hub->async_gx_mod_load_cursors(++m_request);
}

void GXCursors::cursors_loaded(u64 request_id, Vector<WebView::GxCursor> cursors)
{
    // NB: Cursors that were asked for before the last change are not the active ones.
    if (request_id != m_request || !m_active.has_value())
        return;
    set_cursors(move(cursors));
}

void GXCursors::set_cursors(Vector<WebView::GxCursor> cursors)
{
    m_cursors.clear();
    m_made_cursors.clear();
    for (auto& cursor : cursors) {
        Cursor made;
        for (auto const& images : cursor.frames) {
            Vector<Image> frame;
            for (auto const& image : images) {
                if (!image.bitmap.is_valid())
                    continue;
                auto qimage = image_borrowing_bitmap(*image.bitmap.bitmap());
                if (qimage.isNull() || qimage.width() <= 0 || qimage.height() <= 0)
                    continue;
                // NB: The image borrows the bitmap's pixels, which go with the cursor that the Hub sent.
                frame.append({ .image = qimage.copy(), .hotspot = { image.hotspot.x(), image.hotspot.y() } });
            }
            made.frames.append(move(frame));
        }
        if (made.frames.is_empty() || any_of(made.frames, [](auto const& frame) { return frame.is_empty(); }))
            continue;
        for (auto const& step : cursor.steps) {
            if (step.frame < made.frames.size()) {
                made.steps.append(step);
                made.duration_ms += step.duration_ms;
            }
        }
        if (made.steps.is_empty())
            continue;
        m_cursors.set(cursor.kind, move(made));
    }
    m_clock.restart();
    apply_to_every_widget();
}

size_t GXCursors::current_step(Cursor const& cursor) const
{
    if (cursor.steps.size() <= 1 || cursor.duration_ms == 0)
        return 0;
    auto time = static_cast<u64>(m_clock.elapsed()) % cursor.duration_ms;
    for (size_t step = 0; step < cursor.steps.size(); ++step) {
        if (time < cursor.steps[step].duration_ms)
            return step;
        time -= cursor.steps[step].duration_ms;
    }
    return cursor.steps.size() - 1;
}

GXCursors::Cursor const* GXCursors::first_cursor_of(ReadonlySpan<StringView> kinds, String& kind) const
{
    for (auto candidate : kinds) {
        auto it = m_cursors.find(candidate);
        if (it != m_cursors.end()) {
            kind = it->key;
            return &it->value;
        }
    }
    return nullptr;
}

Optional<QCursor> GXCursors::cursor_of(String const& kind, Cursor const& cursor, size_t frame, qreal device_pixel_ratio) const
{
    auto scale_key = qRound(device_pixel_ratio * 100);
    auto key = MUST(String::formatted("{}/{}/{}", kind, frame, scale_key));
    if (auto made = m_made_cursors.get(key); made.has_value())
        return *made;

    // NB: The images are largest first. The smallest that is at least as large as the screen needs is drawn, as it
    //     loses the least as it is scaled down, or else the largest.
    auto target = qMax(1, qRound(cursor_size * device_pixel_ratio));
    auto const& images = cursor.frames[frame];
    auto const* chosen = &images.first();
    for (auto const& image : images) {
        if (qMax(image.image.width(), image.image.height()) >= target)
            chosen = &image;
    }
    auto scale = static_cast<qreal>(target) / qMax(chosen->image.width(), chosen->image.height());
    auto image = chosen->image;
    if (scale != 1.0)
        image = image.scaled(qMax(1, qRound(image.width() * scale)), qMax(1, qRound(image.height() * scale)), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    auto pixmap = QPixmap::fromImage(image);
    pixmap.setDevicePixelRatio(device_pixel_ratio);
    // NB: The hotspot is in the screen-independent pixels of the cursor, as the pixmap is.
    QCursor made { pixmap, qRound(chosen->hotspot.x() * scale / device_pixel_ratio), qRound(chosen->hotspot.y() * scale / device_pixel_ratio) };
    m_made_cursors.set(key, made);
    return made;
}

Optional<QCursor> GXCursors::cursor_of_kind(StringView kind, QWidget const& widget) const
{
    auto it = m_cursors.find(kind);
    if (it == m_cursors.end())
        return {};
    return cursor_of(it->key, it->value, it->value.steps[current_step(it->value)].frame, widget.devicePixelRatioF());
}

QCursor GXCursors::cursor_for_shape(Qt::CursorShape shape, QWidget const& widget) const
{
    String kind;
    if (auto const* cursor = first_cursor_of(kinds_of_shape(shape), kind)) {
        if (auto made = cursor_of(kind, *cursor, cursor->steps[current_step(*cursor)].frame, widget.devicePixelRatioF()); made.has_value())
            return *made;
    }
    return QCursor { shape };
}

bool GXCursors::show(QWidget& widget, ReadonlySpan<StringView> kinds)
{
    String kind;
    auto const* cursor = first_cursor_of(kinds, kind);
    if (!cursor)
        return false;
    auto step = current_step(*cursor);
    auto made = cursor_of(kind, *cursor, cursor->steps[step].frame, widget.devicePixelRatioF());
    if (!made.has_value())
        return false;
    {
        TemporaryChange applying { m_is_applying, true };
        widget.setCursor(*made);
    }
    widget.setProperty(shown_cursor_property, made->pixmap().cacheKey());
    m_animated.remove_all_matching([&](auto const& animated) { return animated.widget == &widget || !animated.widget; });
    if (cursor->steps.size() > 1) {
        m_animated.append({ .widget = &widget, .kind = move(kind), .step = step });
        if (!m_animation_timer->isActive())
            m_animation_timer->start();
    }
    return true;
}

bool GXCursors::show_page_cursor(QWidget& widget, Gfx::StandardCursor cursor)
{
    // NB: The page's own cursor replaces any that the widget set before, of its own or of the page's.
    widget.setProperty(own_shape_property, {});
    auto kind = kind_of_page_cursor(cursor);
    if (!kind.has_value() || !has_cursors())
        return false;
    StringView kinds[] = { *kind };
    return show(widget, kinds);
}

void GXCursors::show_arrow_in_window(QWidget& window)
{
    if (!has_cursors() || window.testAttribute(Qt::WA_SetCursor))
        return;
    if (show(window, pointer_kinds))
        window.setProperty(window_arrow_property, true);
}

void GXCursors::widget_cursor_changed(QWidget& widget)
{
    // NB: The cursor that the widget shows is the mod's that it was given.
    if (widget.testAttribute(Qt::WA_SetCursor) && widget.cursor().shape() == Qt::BitmapCursor) {
        if (auto shown = widget.property(shown_cursor_property); shown.isValid() && shown.toLongLong() == widget.cursor().pixmap().cacheKey())
            return;
    }
    widget.setProperty(shown_cursor_property, {});
    m_animated.remove_all_matching([&](auto const& animated) { return animated.widget == &widget || !animated.widget; });
    widget.setProperty(window_arrow_property, {});
    if (!widget.testAttribute(Qt::WA_SetCursor)) {
        widget.setProperty(own_shape_property, {});
        if (widget.isWindow())
            show_arrow_in_window(widget);
        return;
    }
    // NB: A cursor of pixels is the page's or a tool's own, which stays as it is.
    auto shape = widget.cursor().shape();
    if (shape == Qt::BitmapCursor || shape == Qt::BlankCursor) {
        widget.setProperty(own_shape_property, {});
        return;
    }
    widget.setProperty(own_shape_property, static_cast<int>(shape));
    show(widget, kinds_of_shape(shape));
}

void GXCursors::apply_to_every_widget()
{
    m_animated.clear();
    m_animation_timer->stop();
    for (auto* widget : QApplication::allWidgets()) {
        if (auto shape = widget->property(own_shape_property); shape.isValid()) {
            auto own_shape = static_cast<Qt::CursorShape>(shape.toInt());
            if (has_cursors() && show(*widget, kinds_of_shape(own_shape)))
                continue;
            widget->setProperty(shown_cursor_property, {});
            TemporaryChange applying { m_is_applying, true };
            widget->setCursor(own_shape);
            continue;
        }
        if (widget->property(window_arrow_property).toBool()) {
            if (has_cursors() && show(*widget, pointer_kinds))
                continue;
            widget->setProperty(window_arrow_property, {});
            widget->setProperty(shown_cursor_property, {});
            TemporaryChange applying { m_is_applying, true };
            widget->unsetCursor();
            continue;
        }
        if (!has_cursors())
            continue;
        if (widget->testAttribute(Qt::WA_SetCursor))
            widget_cursor_changed(*widget);
        else if (widget->isWindow())
            show_arrow_in_window(*widget);
    }
    emit cursors_changed();
}

void GXCursors::advance_animations()
{
    m_animated.remove_all_matching([](auto const& animated) { return !animated.widget; });
    if (m_animated.is_empty()) {
        m_animation_timer->stop();
        return;
    }
    for (auto& animated : m_animated) {
        auto it = m_cursors.find(animated.kind);
        if (it == m_cursors.end())
            continue;
        auto step = current_step(it->value);
        if (step == animated.step)
            continue;
        animated.step = step;
        auto made = cursor_of(animated.kind, it->value, it->value.steps[step].frame, animated.widget->devicePixelRatioF());
        if (!made.has_value())
            continue;
        {
            TemporaryChange applying { m_is_applying, true };
            animated.widget->setCursor(*made);
        }
        animated.widget->setProperty(shown_cursor_property, made->pixmap().cacheKey());
    }
}

bool GXCursors::eventFilter(QObject* object, QEvent* event)
{
    auto type = event->type();
    if (type != QEvent::CursorChange && type != QEvent::Show)
        return false;
    if (m_is_applying || !has_cursors() || !object->isWidgetType())
        return false;
    auto& widget = static_cast<QWidget&>(*object);
    if (type == QEvent::CursorChange)
        widget_cursor_changed(widget);
    else if (widget.isWindow())
        show_arrow_in_window(widget);
    return false;
}

}
