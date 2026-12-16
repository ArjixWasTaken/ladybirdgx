/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Vector.h>
#include <QAbstractButton>
#include <QPointer>
#include <QTimer>
#include <QToolButton>
#include <QWidget>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Popover.h>

class QGridLayout;
class QVBoxLayout;

namespace Ladybird {

class GXFeaturesPopover;
class GXShaderPopover;

// How loud the music of GX mods is, as bars that move with it. A click turns the music on or off.
class MusicMeterButton final : public QAbstractButton {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit MusicMeterButton(QWidget* parent);

    virtual QSize sizeHint() const override { return { 32, 22 }; }

    // The height of each bar as drawn, from 0 to 1.
    Vector<float> const& shown_levels() const { return m_shown_levels; }

    static constexpr size_t bar_count = 16;

private:
    virtual void paintEvent(QPaintEvent*) override;
    void levels_changed();
    void step();
    void update_state();

    Vector<float> m_shown_levels;
    Vector<float> m_target_levels;
    QTimer m_animation_timer;
};

// The sidebar of a window, as in GX: the mods and their shaders, the browser's own pages, and at the bottom how loud the
// music of the mods is, and the switches of their features.
class GXSidebar final : public QWidget {
    Q_OBJECT

public:
    GXSidebar(QWidget* parent, bool is_private);
    virtual ~GXSidebar() override;

    // What each button opens. The window sets these, so that the sidebar knows nothing of tabs.
    Function<void()> on_mods;
    Function<void()> on_downloads;
    Function<void()> on_extensions;
    Function<void()> on_history;
    Function<void()> on_bookmarks;
    Function<void()> on_settings;

    MusicMeterButton& music_meter() { return *m_music_meter; }
    GXFeaturesPopover* features_popover() { return m_features_popover; }
    void show_features();
    GXShaderPopover* shader_popover() { return m_shader_popover; }
    void show_shaders();

    static constexpr int width = 44;

    // Whether the page reaches under the sidebar, as the new tab page does in GX, from the height given down, where the
    // sidebar then shows its buttons over the page. Where the page is a surface of its own, a picture of the sidebar
    // shows over it, which changes with every change of the sidebar.
    void set_floats_over_page(bool, int page_top = 0);
    bool floats_over_page() const { return m_floats_over_page; }
    QImage image_over_page();

signals:
    void appearance_over_page_changed();

protected:
    virtual void changeEvent(QEvent*) override;
    virtual void showEvent(QShowEvent*) override;
    virtual void hideEvent(QHideEvent*) override;
    virtual bool eventFilter(QObject*, QEvent*) override;
    virtual void paintEvent(QPaintEvent*) override;

private:
    struct IconButton {
        QToolButton* button { nullptr };
        ChromeIcon icon;
    };

    QToolButton* add_button(ChromeIcon, char const* object_name, QString const& tooltip, Function<void()>& on_click);
    void update_icons();
    void update_music_meter_wanted();
    void update_music_meter_state();
    void update_shaders_button();
    void appearance_may_have_changed();

    bool m_is_private { false };
    Function<void()> m_on_shaders;
    Vector<IconButton> m_icon_buttons;
    QToolButton* m_shaders_button { nullptr };
    MusicMeterButton* m_music_meter { nullptr };
    QToolButton* m_gx_button { nullptr };
    QPointer<GXFeaturesPopover> m_features_popover;
    QPointer<GXShaderPopover> m_shader_popover;
    QPointer<QWidget> m_watched_window;
    bool m_floats_over_page { false };
    int m_page_top { 0 };
    bool m_renders_image_over_page { false };
    QTimer m_appearance_timer;
};

// The switches of the features of GX mods, which the GX button of the sidebar opens.
class GXFeaturesPopover final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit GXFeaturesPopover(QWidget* parent);

    Function<void()> on_open_mods;

    // Places the popover beside the anchor, toward the page, with their bottoms aligned.
    void show_beside(QWidget& anchor);

private:
    void rebuild();

    QGridLayout* m_grid { nullptr };
};

// The shaders of GX mods, of which the shaders button of the sidebar picks one, or none.
class GXShaderPopover final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit GXShaderPopover(QWidget* parent);

    Function<void()> on_open_mods;

    // Places the popover beside the anchor, toward the page, with their tops aligned.
    void show_beside(QWidget& anchor);

private:
    void rebuild();

    QVBoxLayout* m_choices { nullptr };
};

}
