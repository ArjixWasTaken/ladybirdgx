/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <LibGfx/Bitmap.h>
#include <LibMain/Main.h>
#include <LibTest/TestSuite.h>
#include <LibURL/InternalURLs.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWebView/SidebarItems.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BookmarkStore.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/ExtensionWindow.h>
#include <UI/Qt/GXCursors.h>
#include <UI/Qt/GXModState.h>
#include <UI/Qt/GXSidebar.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/JavaScriptDialog.h>
#include <UI/Qt/NewTabPage.h>
#include <UI/Qt/PermissionPromptPopover.h>
#include <UI/Qt/Popover.h>
#include <UI/Qt/RemoteDownloads.h>
#include <UI/Qt/SharedNewTab.h>
#include <UI/Qt/SidebarPanel.h>
#include <UI/Qt/SplitScreen.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/SystemAppearance.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/WebContentView.h>

#include <AK/JsonObject.h>
#include <AK/ScopeGuard.h>
#include <QAbstractButton>
#include <QAction>
#include <QCheckBox>
#include <QCursor>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QtCore/qtestsupport_core.h>

using namespace Ladybird;

ErrorOr<int> ladybird_main(Main::Arguments arguments)
{
    QTemporaryDir directory;
    VERIFY(directory.isValid());
    qputenv("XDG_DATA_HOME", directory.path().toUtf8());
    qputenv("XDG_CACHE_HOME", directory.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);

    Array argument_strings { arguments.strings[0], "--test-mode"sv };
    Main::Arguments browser_arguments { 1, arguments.argv, argument_strings };
#if defined(LADYBIRD_BINARY_PATH)
    auto application = TRY(Application::create(browser_arguments, LADYBIRD_BINARY_PATH));
#else
    auto application = TRY(Application::create(browser_arguments));
#endif

    auto result = Test::TestSuite::the().main(arguments.argv[0], arguments.strings);
    Test::TestSuite::release();
    return result != 0;
}

TEST_CASE(new_tab_from_tab_menu_focuses_the_address_bar)
{
    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank() });
    window.activate_tab(1);

    auto* new_tab_action = window.tab_at(0)->context_menu()->actions().first();
    new_tab_action->trigger();

    EXPECT_EQ(window.tab_count(), 3);
    EXPECT_EQ(window.current_tab(), window.tab_at(1));
    EXPECT_EQ(window.focusWidget(), &window.current_tab()->location_edit());
    EXPECT(window.current_tab()->url_is_hidden());
}

static QAction* island_action_of(Tab& tab)
{
    auto* menu = tab.context_menu();
    emit menu->aboutToShow();
    for (auto* action : menu->actions()) {
        if (action->objectName() == "LadybirdTabIslandAction")
            return action;
    }
    return nullptr;
}

// A cursor of a GX mod for the type, of one colour for each of its frames, each frame showing for the time.
static WebView::GxCursor gx_cursor(StringView kind, Vector<Gfx::Color> colours, u32 duration_ms = 0)
{
    WebView::GxCursor cursor { .kind = MUST(String::from_utf8(kind)), .frames = {}, .steps = {} };
    for (size_t frame = 0; frame < colours.size(); ++frame) {
        auto bitmap = MUST(Gfx::Bitmap::create_shareable(Gfx::BitmapFormat::BGRA8888, Gfx::AlphaType::Premultiplied, { 32, 32 }));
        for (int y = 0; y < bitmap->height(); ++y) {
            for (int x = 0; x < bitmap->width(); ++x)
                bitmap->set_pixel(x, y, colours[frame]);
        }
        cursor.frames.append({ WebView::GxCursorImage { .bitmap = Gfx::ShareableBitmap { move(bitmap), Gfx::ShareableBitmap::ConstructWithKnownGoodBitmap }, .hotspot = { 4, 6 } } });
        cursor.steps.append({ .frame = static_cast<u32>(frame), .duration_ms = duration_ms });
    }
    return cursor;
}

// The colour that the cursor shows, if it is one of pixels.
static Optional<QColor> colour_of(QCursor const& cursor)
{
    if (cursor.shape() != Qt::BitmapCursor)
        return {};
    auto image = cursor.pixmap().toImage();
    return image.pixelColor(image.width() / 2, image.height() / 2);
}

static bool shows(QCursor const& cursor, Qt::GlobalColor colour)
{
    return colour_of(cursor) == QColor(colour);
}

TEST_CASE(gx_mod_cursors_take_the_place_of_the_browsers_own)
{
    auto& window = Application::the().new_window({ URL::about_blank() });
    auto* tab = window.current_tab();
    EXPECT(QTest::qWaitFor([&] { return window.isVisible() && tab->is_loaded(); }));
    auto* link = new QWidget(&window);
    link->setCursor(Qt::PointingHandCursor);
    auto* help = new QWidget(&window);
    help->setCursor(Qt::WhatsThisCursor);

    Vector<WebView::GxCursor> cursors;
    cursors.append(gx_cursor("POINTER"sv, { Gfx::Color::Red }));
    cursors.append(gx_cursor("HAND"sv, { Gfx::Color::Green }));
    cursors.append(gx_cursor("CELL"sv, { Gfx::Color::Blue }));
    cursors.append(gx_cursor("CROSS"sv, { Gfx::Color::Yellow }));
    cursors.append(gx_cursor("WAIT"sv, { Gfx::Color::Magenta, Gfx::Color::Cyan }, 30));
    GXCursors::the().set_cursors(move(cursors));

    // A widget's own cursor shows as the mod has it, and a window that sets none shows the mod's arrow, as its widgets
    // that set none do. A cursor that the mod lacks stays the system's.
    EXPECT(shows(link->cursor(), Qt::green));
    EXPECT(shows(window.cursor(), Qt::red));
    EXPECT_EQ(help->cursor().shape(), Qt::WhatsThisCursor);
    // NB: The hotspot is where the image has it, at the size that the cursor shows.
    EXPECT_EQ(link->cursor().hotSpot(), QPoint(4, 6));

    // A cursor that a widget sets later shows as the mod has it too.
    help->setCursor(Qt::CrossCursor);
    EXPECT(shows(help->cursor(), Qt::yellow));

    // A page asks for cursors that Qt does not tell apart, each of which shows as the mod has it.
    auto& view = tab->view();
    view.on_cursor_change(Gfx::StandardCursor::Cell);
    EXPECT(shows(view.cursor(), Qt::blue));
    view.on_cursor_change(Gfx::StandardCursor::Crosshair);
    EXPECT(shows(view.cursor(), Qt::yellow));
    // NB: A page cursor that the mod lacks shows as the system's that it is like, which the mod may have.
    view.on_cursor_change(Gfx::StandardCursor::ResizeNorth);
    EXPECT_EQ(view.cursor().shape(), Qt::SizeVerCursor);

    // An animated cursor steps through its frames.
    view.on_cursor_change(Gfx::StandardCursor::Wait);
    auto first = colour_of(view.cursor());
    EXPECT(shows(view.cursor(), Qt::magenta) || shows(view.cursor(), Qt::cyan));
    EXPECT(QTest::qWaitFor([&] { return colour_of(view.cursor()) != first; }, 1000));

    // Without the mod's cursors, the system's come back, as the widgets and the page set them.
    view.on_cursor_change(Gfx::StandardCursor::Cell);
    GXCursors::the().set_cursors({});
    EXPECT_EQ(link->cursor().shape(), Qt::PointingHandCursor);
    EXPECT_EQ(help->cursor().shape(), Qt::CrossCursor);
    EXPECT(window.cursor().shape() != Qt::BitmapCursor);
    EXPECT_EQ(view.cursor().shape(), Qt::CrossCursor);
}

TEST_CASE(tabs_gather_into_islands_with_a_handle_that_collapses_them)
{
    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank(), URL::about_blank(), URL::about_blank() });
    window.resize(1000, 600);
    auto* tab_bar = window.tab_widget().tab_bar();
    auto* first = window.tab_at(1);
    auto* second = window.tab_at(3);

    // NB: A new island takes the tab alone, and so is gone until another tab joins it.
    auto island_id = window.create_island({ first, second });
    EXPECT(island_id != 0);
    EXPECT_EQ(window.tab_index(first), 1);
    EXPECT_EQ(window.tab_index(second), 2);
    EXPECT_EQ(first->island_id(), island_id);
    EXPECT(!window.tab_at(0)->island_id().has_value());

    // The handle stands before the island's first tab, where a click doesn't select the tab.
    EXPECT(QTest::qWaitFor([&] { return window.isVisible() && tab_bar->island_handle_rect(island_id).has_value(); }));
    auto handle = *tab_bar->island_handle_rect(island_id);
    EXPECT(handle.right() <= tab_bar->tabRect(1).right());
    EXPECT_EQ(tab_bar->island_handle_at(handle.center()), island_id);
    if (auto path = qgetenv("LADYBIRD_TAB_ISLANDS_SCREENSHOT"); !path.isEmpty())
        window.grab().save(QString::fromUtf8(path) + "-expanded.png");

    // Clicking it collapses the island to its handle and the current tab, which stays in sight.
    window.activate_tab(1);
    auto click = [&](QEvent::Type type) {
        QMouseEvent event(type, QPointF(handle.center()), QPointF(tab_bar->mapToGlobal(handle.center())), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(tab_bar, &event);
    };
    click(QEvent::MouseButtonPress);
    click(QEvent::MouseButtonRelease);
    EXPECT(window.island(island_id)->collapsed);
    EXPECT_EQ(window.current_tab(), first);
    // NB: The island's other tabs slide under its handle, rather than vanish at once.
    if (!SystemAppearance::prefers_reduced_motion())
        EXPECT(tab_bar->is_layout_animating());
    if (auto path = qgetenv("LADYBIRD_TAB_ISLANDS_SCREENSHOT"); !path.isEmpty()) {
        QTest::qWait(60);
        window.grab().save(QString::fromUtf8(path) + "-collapsing.png");
    }
    EXPECT(!tab_bar->is_hidden_in_collapsed_island(1));
    EXPECT(tab_bar->is_hidden_in_collapsed_island(2));
    EXPECT(QTest::qWaitFor([&] { return tab_bar->tabRect(2).width() <= 8 && tab_bar->tabRect(1).width() > 40; }));
    EXPECT_EQ(tab_bar->island_handle_at(tab_bar->island_handle_rect(island_id)->center()), island_id);
    if (auto path = qgetenv("LADYBIRD_TAB_ISLANDS_SCREENSHOT"); !path.isEmpty()) {
        QTest::qWait(500);
        window.grab().save(QString::fromUtf8(path) + "-collapsed-current.png");
    }

    // Once a tab outside it is current, the island is its handle alone.
    window.activate_tab(0);
    EXPECT(tab_bar->is_hidden_in_collapsed_island(1));
    EXPECT(QTest::qWaitFor([&] { return tab_bar->tabRect(1).width() < 40 && tab_bar->tabRect(2).width() <= 8; }));
    if (auto path = qgetenv("LADYBIRD_TAB_ISLANDS_SCREENSHOT"); !path.isEmpty())
        window.grab().save(QString::fromUtf8(path) + "-collapsed.png");

    // NB: A tab selected inside it, as from the list of all tabs, shows alone after the handle.
    window.activate_tab(window.tab_index(second));
    EXPECT(window.island(island_id)->collapsed);
    EXPECT(!tab_bar->is_hidden_in_collapsed_island(2));
    EXPECT(tab_bar->is_hidden_in_collapsed_island(1));
    window.set_island_collapsed(island_id, false);

    // A tab moved between two of the island's tabs joins it, and one moved out leaves it.
    auto* outsider = window.tab_at(3);
    window.move_tab(3, 2);
    EXPECT_EQ(outsider->island_id(), island_id);
    window.move_tab(window.tab_index(outsider), 0);
    EXPECT(!outsider->island_id().has_value());

    // The tab's menu takes a tab out of its island, which goes away with one tab left.
    auto* action = island_action_of(*first);
    VERIFY(action);
    EXPECT_EQ(action->text(), "Remove from Is&land");
    action->trigger();
    EXPECT(!first->island_id().has_value());
    EXPECT(!second->island_id().has_value());
    EXPECT(!window.island(island_id));

    // A pinned tab is in no island.
    auto pinned_island = window.create_island({ window.tab_at(0), window.tab_at(1) });
    window.pin_tab(*window.tab_at(0));
    EXPECT(!window.island(pinned_island));
}

TEST_CASE(island_menu_names_colours_and_closes_the_island)
{
    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank(), URL::about_blank() });
    auto island_id = window.create_island({ window.tab_at(0), window.tab_at(1) });
    EXPECT(QTest::qWaitFor([&] { return window.isVisible() && window.tab_widget().tab_bar()->island_handle_rect(island_id).has_value(); }));
    window.show_island_menu(island_id);
    auto* popover = window.findChild<QWidget*>("LadybirdTabIslandPopover");
    VERIFY(popover);
    EXPECT(QTest::qWaitFor([&] { return popover->isVisible(); }));

    auto* name = popover->findChild<QLineEdit*>("LadybirdTabIslandName");
    VERIFY(name);
    for (auto character : QString("Work")) {
        QKeyEvent key(QEvent::KeyPress, 0, Qt::NoModifier, QString(character));
        QApplication::sendEvent(name, &key);
    }
    EXPECT_EQ(window.island(island_id)->name, "Work"sv);
    auto* swatch = popover->findChild<QAbstractButton*>("LadybirdTabIslandColour_6");
    VERIFY(swatch);
    swatch->click();
    EXPECT_EQ(window.island(island_id)->colour, 6);

    auto* new_tab = popover->findChild<QPushButton*>("LadybirdTabIslandNewTab");
    VERIFY(new_tab);
    new_tab->click();
    EXPECT_EQ(window.tabs_of_island(island_id).size(), 3u);
    EXPECT_EQ(window.current_tab()->island_id(), island_id);

    window.show_island_menu(island_id);
    EXPECT(QTest::qWaitFor([&] { return popover->isVisible(); }));
    auto* close = popover->findChild<QPushButton*>("LadybirdTabIslandClose");
    VERIFY(close);
    close->click();
    EXPECT(QTest::qWaitFor([&] { return window.tab_count() == 1; }));
    // NB: The island goes once the window mends its islands, after the tabs have gone.
    EXPECT(QTest::qWaitFor([&] { return !window.island(island_id); }));
}

TEST_CASE(resting_on_an_island_handle_opens_its_menu_with_its_tabs)
{
    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank(), URL::about_blank() });
    window.resize(1000, 600);
    auto* tab_bar = window.tab_widget().tab_bar();
    auto island_id = window.create_island({ window.tab_at(1), window.tab_at(2) });
    window.activate_tab(0);
    EXPECT(QTest::qWaitFor([&] { return window.isVisible() && tab_bar->island_handle_rect(island_id).has_value(); }));

    auto handle = *tab_bar->island_handle_rect(island_id);
    QCursor::setPos(tab_bar->mapToGlobal(handle.center()));
    QMouseEvent move(QEvent::MouseMove, QPointF(handle.center()), QPointF(tab_bar->mapToGlobal(handle.center())), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(tab_bar, &move);
    QWidget* popover = nullptr;
    EXPECT(QTest::qWaitFor([&] {
        popover = window.findChild<QWidget*>("LadybirdTabIslandPopover");
        return popover && popover->isVisible();
    }));
    VERIFY(popover);

    // It lists the island's tabs, of which a click selects one.
    auto rows = popover->findChildren<QPushButton*>("LadybirdTabIslandTab");
    EXPECT_EQ(rows.size(), 2);
    if (auto path = qgetenv("LADYBIRD_TAB_ISLANDS_SCREENSHOT"); !path.isEmpty()) {
        QTest::qWait(400);
        popover->grab().save(QString::fromUtf8(path) + "-menu.png");
    }
    VERIFY(rows.size() == 2);
    rows[1]->click();
    EXPECT_EQ(window.current_tab(), window.tab_at(2));
    EXPECT(QTest::qWaitFor([&] { return !popover->isVisible(); }));
}

TEST_CASE(a_reopened_tab_rejoins_its_island)
{
    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank(), URL::about_blank(), URL::about_blank() });
    for (int i = 0; i < window.tab_count(); ++i)
        EXPECT(QTest::qWaitFor([&] { return window.tab_at(i)->is_loaded(); }));
    auto island_id = window.create_island({ window.tab_at(1), window.tab_at(2), window.tab_at(3) });
    window.set_island_name(island_id, "Reading"_string);
    QTest::qWait(0);

    // NB: The session store keeps a tab for reopening once the tab reports a page in its history.
    auto* closing = window.tab_at(2);
    closing->navigate(URL::Parser::basic_parse("data:text/html,<title>Island</title>"sv).release_value());
    EXPECT(QTest::qWaitFor([&] {
        auto tab_id = closing->session_tab_id();
        auto history = tab_id.has_value() ? window.session().load_tab_history(*tab_id) : Optional<WebView::SessionHistorySnapshot> {};
        return history.has_value() && !history->entries.is_empty() && history->entries.last().url.scheme() == "data"sv;
    }));
    EXPECT(window.definitely_close_tab(2));
    EXPECT_EQ(window.tabs_of_island(island_id).size(), 2u);
    Application::the().reopen_recently_closed_tab(&window);

    EXPECT_EQ(window.tab_count(), 4);
    EXPECT_EQ(window.tab_at(2)->island_id(), Optional<u64> { island_id });
    EXPECT_EQ(window.tabs_of_island(island_id).size(), 3u);
    EXPECT_EQ(window.island(island_id)->name, "Reading"sv);
}

TEST_CASE(tabs_opened_from_a_page_join_the_island_of_their_opener)
{
    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank() });
    auto* opener = window.tab_at(0);
    auto* other = window.tab_at(1);
    EXPECT(QTest::qWaitFor([&] { return opener->is_loaded() && other->is_loaded(); }));
    auto open_from = [&](Tab& tab) {
        window.new_tab_from_url(URL::about_blank(), Web::HTML::ActivateTab::No, window.location_opened_from(tab.view().view_id()));
    };

    // The first tab opened from a page starts an island with the page's tab, right after it, and the next joins it.
    open_from(*opener);
    EXPECT_EQ(window.tab_count(), 3);
    auto island_id = opener->island_id();
    VERIFY(island_id.has_value());
    EXPECT_EQ(window.tab_at(1)->island_id(), island_id);
    open_from(*opener);
    EXPECT_EQ(window.tabs_of_island(*island_id).size(), 3u);
    EXPECT_EQ(window.tab_at(2)->island_id(), island_id);
    EXPECT(!other->island_id().has_value());

    // A new tab of the user's own is in no island.
    window.open_new_tab(BrowserWindow::TabLocation::end());
    EXPECT(!window.current_tab()->island_id().has_value());

    // NB: With the setting off, a page's tabs open as any other.
    auto tab_settings = Application::settings().tab_settings();
    auto changed_settings = tab_settings;
    changed_settings.auto_create_tab_islands = false;
    Application::settings().set_tab_settings(changed_settings);
    open_from(*other);
    EXPECT(!other->island_id().has_value());
    EXPECT(!window.tab_at(window.tab_index(other) + 1)->island_id().has_value());
    Application::settings().set_tab_settings(tab_settings);
}

TEST_CASE(web_content_does_not_override_tab_selection_shortcuts)
{
    BrowserWindow window({ URL::about_blank() });
    auto check_shortcuts = [&](Qt::KeyboardModifier modifier) {
        for (int key = Qt::Key_1; key <= Qt::Key_9; ++key) {
            QKeyEvent shortcut(QEvent::ShortcutOverride, key, modifier);
            QApplication::sendEvent(&window.view(), &shortcut);
            if (shortcut.isAccepted())
                FAIL(ByteString::formatted("Web content overrode {}", QKeySequence(shortcut.keyCombination()).toString()));
        }
    };
    check_shortcuts(Qt::ControlModifier);
#if !defined(AK_OS_MACOS) && !defined(AK_OS_WINDOWS)
    check_shortcuts(Qt::AltModifier);
#endif
}

TEST_CASE(middle_click_opens_a_bookmark_in_the_clicked_window)
{
    Application::settings().set_appearance({ .show_bookmarks_bar = WebView::ShowBookmarksBar::Always });
    Application::bookmark_store().add_bookmark(URL::about_blank(), "Example"_string, {});

    auto& window = Application::the().new_window({ URL::about_blank() });
    auto& other_window = Application::the().new_window({ URL::about_blank() });
    VERIFY(Application::the().active_window_if_any() == &other_window);

    auto& bar = window.bookmarks_bar();
    auto* button = bar.widgetForAction(bar.actions().last());
    VERIFY(button);

    auto center = button->rect().center();
    QMouseEvent press(QEvent::MouseButtonPress, center, button->mapToGlobal(center), Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
    QApplication::sendEvent(button, &press);
    EXPECT(QTest::qWaitFor([&] { return window.tab_count() + other_window.tab_count() == 3; }));
    EXPECT_EQ(window.tab_count(), 2);
    EXPECT_EQ(other_window.tab_count(), 1);
}

TEST_CASE(gx_sidebar_runs_beside_the_page_below_the_tab_strip)
{
    auto& window = Application::the().new_window({ URL::about_blank() });
    auto* sidebar = window.gx_sidebar();
    VERIFY(sidebar);
    EXPECT(QTest::qWaitFor([&] { return sidebar->isVisible(); }));
    auto top_left = sidebar->mapTo(&window, QPoint(0, 0));
    // NB: The window's frame, where it has one of its own, is outside the central widget.
    EXPECT_EQ(top_left.x(), window.centralWidget()->mapTo(&window, QPoint(0, 0)).x());
    // NB: The Ladybird button and the tabs are above it.
    EXPECT(top_left.y() > 0);
    // NB: The Ladybird button heads the rail's column, centered over it.
    auto* ladybird_button = window.findChild<QWidget*>("LadybirdButton");
    if (ladybird_button && ladybird_button->isVisible()) {
        auto logo_center = ladybird_button->mapTo(&window, ladybird_button->rect().center()).x();
        auto rail_center = sidebar->mapTo(&window, sidebar->rect().center()).x();
        EXPECT(abs(logo_center - rail_center) <= 1);
    }
    auto page_left = window.view().mapTo(&window, QPoint(0, 0)).x();
    EXPECT(page_left >= top_left.x() + GXSidebar::width);

    // NB: The buttons stand in the middle of the room above the music, as GX's do.
    auto* mods = sidebar->findChild<QWidget*>("LadybirdGXSidebarModsButton");
    auto* settings = sidebar->findChild<QWidget*>("LadybirdGXSidebarSettingsButton");
    VERIFY(mods && settings);
    auto room_above = mods->geometry().top();
    auto room_below = sidebar->music_meter().geometry().top() - settings->geometry().bottom();
    EXPECT(room_above > 20);
    EXPECT(abs(room_above - room_below) <= 6);

    // NB: A picture of the window, to look at, where a path is given.
    if (auto path = qgetenv("LADYBIRD_GX_SIDEBAR_SCREENSHOT"); !path.isEmpty())
        window.grab().save(QString::fromUtf8(path));

    window.enter_fullscreen();
    EXPECT(QTest::qWaitFor([&] { return !sidebar->isVisible(); }));
    window.exit_fullscreen();
    EXPECT(QTest::qWaitFor([&] { return sidebar->isVisible(); }));
}

TEST_CASE(gx_sidebar_opens_about_mods_once)
{
    auto& window = Application::the().new_window({ URL::about_blank() });
    auto* mods_button = window.gx_sidebar()->findChild<QAbstractButton*>("LadybirdGXSidebarModsButton");
    VERIFY(mods_button);
    auto is_at_mods = [&] { return window.current_tab() && window.current_tab()->url().serialize() == "about:mods"sv; };

    mods_button->click();
    EXPECT(QTest::qWaitFor(is_at_mods));
    auto tabs = window.tab_count();
    window.new_tab_from_url(URL::about_blank(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    mods_button->click();
    EXPECT(QTest::qWaitFor(is_at_mods));
    EXPECT_EQ(window.tab_count(), tabs + 1);
}

// Two sites on this machine, which refuse the connection at once, as the panels need no page to be tested.
static WebView::SidebarSettings sidebar_with_two_local_sites(String& first, String& second)
{
    auto sidebar = Application::settings().sidebar();
    first = sidebar.add_custom_site("First"_string, URL::Parser::basic_parse("http://127.0.0.1:9/first"sv).release_value());
    second = sidebar.add_custom_site("Second"_string, URL::Parser::basic_parse("http://127.0.0.1:9/second"sv).release_value());
    return sidebar;
}

TEST_CASE(gx_sidebar_shows_its_sites_in_a_panel_one_at_a_time)
{
    auto saved_sidebar = Application::settings().sidebar();
    ScopeGuard restore_sidebar = [&] { Application::settings().set_sidebar(saved_sidebar); };
    String first;
    String second;
    Application::settings().set_sidebar(sidebar_with_two_local_sites(first, second));

    auto& window = Application::the().new_window({ URL::about_blank() });
    window.resize(1200, 700);
    auto& sidebar = *window.gx_sidebar();
    auto& panel = *window.sidebar_panel();
    EXPECT(QTest::qWaitFor([&] { return window.isVisible() && window.current_tab()->is_loaded(); }));
    auto& page = window.current_tab()->view();
    auto page_x = [&] { return page.mapTo(&window, QPoint()).x(); };
    auto page_width_alone = page.width();
    auto page_x_alone = page_x();

    // Each site that the settings switch on has a button, and no page until its panel first opens.
    auto* first_button = sidebar.button_for_item(first);
    auto* second_button = sidebar.button_for_item(second);
    VERIFY(first_button && second_button);
    EXPECT(first_button->isVisible() && second_button->isVisible());
    EXPECT(!panel.view_of(first));
    EXPECT(!panel.view_of(second));

    // Its button opens the panel over the start of the page, beside the sidebar, which loads the site.
    first_button->click();
    EXPECT_EQ(panel.shown_item(), Optional<String> { first });
    EXPECT(panel.isVisible());
    auto* first_view = panel.view_of(first);
    VERIFY(first_view);
    EXPECT(first_view->isVisible());
    EXPECT(first_button->property("ladybirdSidebarItemShown").toBool());
    EXPECT_EQ(panel.mapTo(&window, QPoint()).x(), sidebar.mapTo(&window, QPoint()).x() + GXSidebar::width);
    EXPECT_EQ(page.width(), page_width_alone);
    EXPECT(panel.mapTo(&window, QPoint()).x() + panel.width() > page_x());
    if (auto path = qgetenv("LADYBIRD_SIDEBAR_PANEL_SCREENSHOT"); !path.isEmpty())
        window.grab().save(QString::fromUtf8(path) + "-over-page.png");

    // Only one panel shows at a time: the other site's takes its place, and the first site goes on running, hidden.
    second_button->click();
    EXPECT_EQ(panel.shown_item(), Optional<String> { second });
    auto* second_view = panel.view_of(second);
    VERIFY(second_view);
    EXPECT(second_view->isVisible());
    EXPECT_EQ(panel.view_of(first), first_view);
    EXPECT(!first_view->isVisible());
    EXPECT(!first_button->property("ladybirdSidebarItemShown").toBool());

    // Its button again closes the panel.
    second_button->click();
    EXPECT(!panel.shown_item().has_value());
    EXPECT(!panel.isVisible());
    EXPECT_EQ(panel.view_of(second), second_view);

    // Going back to the page closes a panel that lies over it.
    first_button->click();
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(page.width() - 20, 20), QPointF(page.mapToGlobal(QPoint(page.width() - 20, 20))), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&page, &press);
    EXPECT(!panel.shown_item().has_value());

    // A pinned panel sits beside the page, which makes room for it.
    first_button->click();
    auto* pin_button = panel.findChild<QToolButton*>("LadybirdSidebarPanelPinButton");
    VERIFY(pin_button);
    pin_button->click();
    EXPECT(Application::settings().sidebar().item(first)->pinned);
    EXPECT(QTest::qWaitFor([&] { return page_x() >= page_x_alone + panel.width(); }));
    EXPECT(page.width() < page_width_alone);
    // The pinned panel reaches the top of the window, beside horizontal tabs, which start after it, as in GX.
    auto* tab_bar = window.tab_widget().tab_bar();
    EXPECT(QTest::qWaitFor([&] { return tab_bar->mapTo(&window, QPoint()).x() >= panel.mapTo(&window, QPoint()).x() + panel.width(); }));
    EXPECT(panel.mapTo(&window, QPoint()).y() <= tab_bar->mapTo(&window, QPoint()).y());
    if (auto path = qgetenv("LADYBIRD_SIDEBAR_PANEL_SCREENSHOT"); !path.isEmpty())
        window.grab().save(QString::fromUtf8(path) + "-pinned.png");

    // Dragging the panel's edge resizes it, and the site keeps the width.
    auto* edge = panel.findChild<QWidget*>("LadybirdSidebarPanelResizeEdge");
    VERIFY(edge);
    auto width_before = panel.width();
    auto drag = [&](QEvent::Type type, int dx, Qt::MouseButtons buttons) {
        auto position = QPoint(2, 100);
        QMouseEvent event(type, QPointF(position + QPoint(dx, 0)), QPointF(edge->mapToGlobal(position) + QPoint(dx, 0)), Qt::LeftButton, buttons, Qt::NoModifier);
        QApplication::sendEvent(edge, &event);
    };
    drag(QEvent::MouseButtonPress, 0, Qt::LeftButton);
    drag(QEvent::MouseMove, 80, Qt::LeftButton);
    drag(QEvent::MouseButtonRelease, 80, Qt::NoButton);
    EXPECT(QTest::qWaitFor([&] { return panel.width() == width_before + 80; }));
    EXPECT_EQ(Application::settings().sidebar().item(first)->panel_width, Optional<u16> { static_cast<u16>(width_before + 80) });

    // A site that the user turns off leaves the sidebar, with its panel and its page.
    auto settings = Application::settings().sidebar();
    settings.item(first)->enabled = false;
    Application::settings().set_sidebar(settings);
    EXPECT(!panel.shown_item().has_value());
    EXPECT(!panel.view_of(first));
    EXPECT(!first_button->isVisible());
    EXPECT(QTest::qWaitFor([&] { return page_x() == page_x_alone; }));

    // A private window shows the browser's own items alone.
    auto& private_window = Application::the().new_window({ URL::about_blank() }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes);
    EXPECT(!private_window.gx_sidebar()->button_for_item(second) || !private_window.gx_sidebar()->button_for_item(second)->isVisibleTo(private_window.gx_sidebar()));
    EXPECT(private_window.gx_sidebar()->button_for_item("mods"sv)->isVisibleTo(private_window.gx_sidebar()));
    private_window.close();
}

TEST_CASE(gx_sidebar_setup_switches_items_and_adds_websites)
{
    auto saved_sidebar = Application::settings().sidebar();
    ScopeGuard restore_sidebar = [&] { Application::settings().set_sidebar(saved_sidebar); };
    Application::settings().set_sidebar(WebView::Settings::default_sidebar());

    auto& window = Application::the().new_window({ URL::about_blank() });
    window.resize(1200, 800);
    auto& sidebar = *window.gx_sidebar();
    auto& panel = *window.sidebar_panel();
    EXPECT(QTest::qWaitFor([&] { return window.isVisible(); }));

    // The three dots at the bottom of the sidebar open its setup in the panel, which stands out as GX's do.
    sidebar.setup_button().click();
    EXPECT_EQ(panel.shown_item(), Optional<String> { "setup"_string });
    auto* setup = panel.findChild<QWidget*>("LadybirdSidebarSetup");
    VERIFY(setup);
    EXPECT(setup->isVisible());
    EXPECT(sidebar.setup_button().property("ladybirdSidebarItemShown").toBool());
    if (auto path = qgetenv("LADYBIRD_SIDEBAR_PANEL_SCREENSHOT"); !path.isEmpty())
        window.grab().save(QString::fromUtf8(path) + "-setup.png");

    // A site's switch puts it in the sidebar, which doesn't load it yet.
    auto* discord_switch = setup->findChild<QCheckBox*>("LadybirdSidebarSetupSwitch_discord");
    VERIFY(discord_switch);
    EXPECT(!discord_switch->isChecked());
    EXPECT(!sidebar.button_for_item("discord"sv) || !sidebar.button_for_item("discord"sv)->isVisibleTo(&sidebar));
    discord_switch->click();
    EXPECT(Application::settings().sidebar().is_enabled("discord"sv));
    VERIFY(sidebar.button_for_item("discord"sv));
    EXPECT(sidebar.button_for_item("discord"sv)->isVisibleTo(&sidebar));
    EXPECT(!panel.view_of("discord"sv));
    // NB: The setup stays as it was, with its switch, as the user flips it.
    EXPECT(QTest::qWaitFor([&] { return setup->findChild<QCheckBox*>("LadybirdSidebarSetupSwitch_discord") == discord_switch; }));

    // The browser's own items can leave the sidebar too.
    auto* history_switch = setup->findChild<QCheckBox*>("LadybirdSidebarSetupSwitch_history");
    VERIFY(history_switch);
    history_switch->click();
    EXPECT(!sidebar.button_for_item("history"sv)->isVisibleTo(&sidebar));

    // The messengers past the first three show once the user asks for more.
    EXPECT(!setup->findChild<QCheckBox*>("LadybirdSidebarSetupSwitch_telegram"));
    auto* more = setup->findChild<QPushButton*>("LadybirdSidebarSetupShowMore");
    VERIFY(more);
    more->click();
    EXPECT(QTest::qWaitFor([&] { return setup->findChild<QCheckBox*>("LadybirdSidebarSetupSwitch_telegram"); }));

    // A website that the user adds joins the sidebar, switched on.
    auto* add_website = setup->findChild<QPushButton*>("LadybirdSidebarSetupAddWebsite");
    VERIFY(add_website);
    add_website->click();
    QLineEdit* url_field = nullptr;
    EXPECT(QTest::qWaitFor([&] { return (url_field = setup->findChild<QLineEdit*>("LadybirdSidebarSetupURL")); }));
    VERIFY(url_field);
    url_field->setText("example.org");
    setup->findChild<QPushButton*>("LadybirdSidebarSetupAdd")->click();
    auto const& custom_sites = Application::settings().sidebar().custom_sites;
    VERIFY(custom_sites.size() == 1);
    auto added = custom_sites.first().id;
    EXPECT_EQ(custom_sites.first().name, "example.org"sv);
    EXPECT_EQ(custom_sites.first().url.serialize(), "https://example.org/"sv);
    VERIFY(sidebar.button_for_item(added));
    EXPECT(sidebar.button_for_item(added)->isVisibleTo(&sidebar));
    QToolButton* remove = nullptr;
    EXPECT(QTest::qWaitFor([&] { return (remove = setup->findChild<QToolButton*>(QStringLiteral("LadybirdSidebarSetupRemove_%1").arg(qstring_from_ak_string(added)))); }));
    if (auto path = qgetenv("LADYBIRD_SIDEBAR_PANEL_SCREENSHOT"); !path.isEmpty())
        window.grab().save(QString::fromUtf8(path) + "-setup-added.png");
    // The setup shows what it lists anew.
    auto* site_name = setup->findChild<QWidget*>(QStringLiteral("LadybirdSidebarSetupSwitch_%1").arg(qstring_from_ak_string(added)));
    VERIFY(site_name);
    EXPECT(site_name->isVisible());

    // Removing it takes it out of the sidebar.
    VERIFY(remove);
    remove->click();
    EXPECT(Application::settings().sidebar().custom_sites.is_empty());
    EXPECT(QTest::qWaitFor([&] { return !sidebar.button_for_item(added); }));

    // The panel lies over the floating address field, which raises itself as it is placed.
    auto* field_panel = window.findChild<QWidget*>("LadybirdFieldPanel");
    VERIFY(field_panel);
    field_panel->raise();
    auto stacks_above_field = [&] {
        auto const& children = window.children();
        return children.indexOf(&panel) > children.indexOf(field_panel);
    };
    EXPECT(QTest::qWaitFor(stacks_above_field));

    // The setup is one of the panel's items, so a site's panel takes its place.
    auto settings = Application::settings().sidebar();
    auto local = settings.add_custom_site("Local"_string, URL::Parser::basic_parse("http://127.0.0.1:9/"sv).release_value());
    Application::settings().set_sidebar(settings);
    sidebar.button_for_item(local)->click();
    EXPECT_EQ(panel.shown_item(), Optional<String> { local });
    EXPECT(!setup->isVisible());
    EXPECT(!sidebar.setup_button().property("ladybirdSidebarItemShown").toBool());
}

TEST_CASE(gx_sidebar_player_asks_for_its_music_service)
{
    auto saved_sidebar = Application::settings().sidebar();
    ScopeGuard restore_sidebar = [&] { Application::settings().set_sidebar(saved_sidebar); };
    Application::settings().set_sidebar(WebView::Settings::default_sidebar());

    auto& window = Application::the().new_window({ URL::about_blank() });
    window.resize(1200, 800);
    auto& sidebar = *window.gx_sidebar();
    auto& panel = *window.sidebar_panel();
    EXPECT(QTest::qWaitFor([&] { return window.isVisible(); }));

    // One button stands for the player, between GX's own features and the browser's tools.
    auto* player = sidebar.button_for_item("player"sv);
    VERIFY(player);
    EXPECT(player->isVisibleTo(&sidebar));
    EXPECT(!sidebar.button_for_item("spotify"sv));
    auto y_of = [&](StringView id) { return sidebar.button_for_item(id)->mapTo(&sidebar, QPoint()).y(); };
    EXPECT(y_of("shaders"sv) < y_of("player"sv));
    EXPECT(y_of("player"sv) < y_of("downloads"sv));

    // Until the user chooses a service, its panel asks for one, and loads nothing.
    player->click();
    EXPECT_EQ(panel.shown_item(), Optional<String> { "player"_string });
    auto* chooser = panel.findChild<QWidget*>("LadybirdSidebarPlayerChooser");
    VERIFY(chooser);
    EXPECT(chooser->isVisible());
    EXPECT(!panel.view_of("player"sv));
    auto* service_button = panel.findChild<QToolButton*>("LadybirdSidebarPanelPlayerService");
    VERIFY(service_button);
    EXPECT(service_button->isVisible());
    EXPECT_EQ(service_button->menu()->actions().size(), static_cast<qsizetype>(WebView::sidebar_music_services().size()));
    // NB: The panel opens over most of the page, as GX's do.
    EXPECT(panel.width() > window.width() / 2);
    if (auto path = qgetenv("LADYBIRD_SIDEBAR_PANEL_SCREENSHOT"); !path.isEmpty())
        window.grab().save(QString::fromUtf8(path) + "-player.png");

    // NB: The panel closes first, so the service doesn't load in the test.
    player->click();
    auto* tidal = chooser->findChild<QPushButton*>("LadybirdSidebarPlayerChoice_tidal");
    VERIFY(tidal);
    tidal->click();
    EXPECT_EQ(Application::settings().sidebar().player_service, Optional<String> { "tidal"_string });
    EXPECT(!panel.view_of("player"sv));
    EXPECT_EQ(Application::settings().sidebar().panel_url("player"sv)->serialize(), "https://listen.tidal.com/"sv);

    // Other sites keep their buttons to themselves, and the setup lists the player alone among the music.
    sidebar.setup_button().click();
    auto* setup = panel.findChild<QWidget*>("LadybirdSidebarSetup");
    VERIFY(setup);
    EXPECT(setup->findChild<QCheckBox*>("LadybirdSidebarSetupSwitch_player"));
    EXPECT(!setup->findChild<QCheckBox*>("LadybirdSidebarSetupSwitch_spotify"));
}

TEST_CASE(gx_features_popover_has_a_switch_for_each_feature)
{
    auto features = MUST(JsonValue::from_string(R"([
        {"key":"wallpaper","name":"Wallpaper","category":"interface","enabled":true,"available":true,"active":true},
        {"key":"cursors","name":"Cursors","category":"interface","enabled":false,"available":false,"active":false},
        {"key":"background_music","name":"Background music","category":"sounds","enabled":false,"available":true,"active":false}
    ])"sv));
    GXModState::the().set_features(features);

    auto& window = Application::the().new_window({ URL::about_blank() });
    auto* sidebar = window.gx_sidebar();
    sidebar->show_features();
    auto* popover = sidebar->features_popover();
    VERIFY(popover);
    // NB: The card ends level with the bottom of the GX button, the size it is once shown.
    auto* gx_button = sidebar->findChild<QWidget*>("LadybirdGXSidebarGXButton");
    VERIFY(gx_button);
    EXPECT(QTest::qWaitFor([&] { return popover->isVisible(); }));
    auto card_bottom = popover->card().mapToGlobal(popover->card().rect().bottomLeft()).y();
    auto button_bottom = gx_button->mapToGlobal(gx_button->rect().bottomLeft()).y();
    EXPECT(abs(card_bottom - button_bottom) <= 1);
    // NB: Nor does the popover reach far below its card, which a compositor would slide up at the screen's edge.
    EXPECT(popover->geometry().bottom() - card_bottom <= 6);
    EXPECT(popover->geometry().bottom() <= window.mapToGlobal(window.rect().bottomLeft()).y());
    auto switches = popover->findChildren<QCheckBox*>();
    EXPECT_EQ(switches.size(), 3);
    auto* wallpaper = popover->findChild<QCheckBox*>("LadybirdGXFeatureSwitch_wallpaper");
    auto* cursors = popover->findChild<QCheckBox*>("LadybirdGXFeatureSwitch_cursors");
    VERIFY(wallpaper && cursors);
    EXPECT(wallpaper->isChecked() && wallpaper->isEnabled());
    EXPECT(!cursors->isEnabled());

    // NB: The music's button follows its feature, and is the music's switch while a mod has music.
    EXPECT(sidebar->music_meter().isEnabled());
    // NB: Pictures of the button, off and playing, to look at, where a directory is given.
    if (auto directory = qgetenv("LADYBIRD_GX_SIDEBAR_SCREENSHOT_DIRECTORY"); !directory.isEmpty()) {
        auto& meter = sidebar->music_meter();
        meter.grab().scaled(meter.size() * 8).save(QString::fromUtf8(directory) + "/music-off.png");
        GXModState::the().set_features(MUST(JsonValue::from_string(R"([{"key":"background_music","name":"Background music","category":"sounds","enabled":true,"available":true,"active":true}])"sv)));
        Vector<u8> ramp;
        for (u8 band = 0; band < 16; ++band)
            ramp.append(255 - band * 14);
        GXModState::the().set_music_levels(ramp);
        (void)QTest::qWaitFor([&] { return meter.shown_levels().first() > 0.98f; });
        meter.grab().scaled(meter.size() * 8).save(QString::fromUtf8(directory) + "/music-on.png");
        GXModState::the().set_music_levels({});
        GXModState::the().set_features(features);
    }

    // NB: Its bars rise with the levels of the music, and fall back once they stop.
    Vector<u8> levels;
    levels.resize(16);
    levels[0] = 255;
    levels[15] = 128;
    GXModState::the().set_music_levels(levels);
    auto const& bars = sidebar->music_meter().shown_levels();
    EXPECT(QTest::qWaitFor([&] { return bars.first() > 0.95f && bars.last() > 0.45f && bars[3] == 0.0f; }));
    GXModState::the().set_music_levels({});
    EXPECT(QTest::qWaitFor([&] { return bars.first() == 0.0f && bars.last() == 0.0f; }));
    GXModState::the().set_features(MUST(JsonValue::from_string(R"([])"sv)));
    EXPECT(!sidebar->music_meter().isEnabled());
    EXPECT(popover->findChildren<QCheckBox*>().isEmpty() || QTest::qWaitFor([&] { return popover->findChildren<QCheckBox*>().isEmpty(); }));
}

TEST_CASE(gx_shaders_button_picks_among_the_shaders_of_mods)
{
    auto& window = Application::the().new_window({ URL::about_blank() });
    auto* sidebar = window.gx_sidebar();
    auto* shaders_button = sidebar->findChild<QToolButton*>("LadybirdGXSidebarShadersButton");
    VERIFY(shaders_button);
    GXModState::the().set_features(MUST(JsonValue::from_string(R"([
        {"key":"shaders","name":"Shaders","category":"effects","enabled":false,"available":false,"active":false,"variants":[],"choice":null}
    ])"sv)));
    EXPECT(!shaders_button->isEnabled());

    GXModState::the().set_features(MUST(JsonValue::from_string(R"([
        {"key":"shaders","name":"Shaders","category":"effects","enabled":true,"available":true,"active":true,
         "variants":[
            {"mod":"a@crx","modName":"Glitchy","variant":"Color Glitch","name":"Color Glitch"},
            {"mod":"a@crx","modName":"Glitchy","variant":"Scanlines","name":"Scanlines"},
            {"mod":"b@crx","modName":"Weather","variant":"Rain","name":"Rain"},
            {"mod":"b@crx","modName":"Weather","variant":"Snow","name":"Snow","broken":"It reads the unknown uniform iSnow"}
         ],
         "choice":{"mod":"b@crx","variant":"Rain"}}
    ])"sv)));
    EXPECT(shaders_button->isEnabled());
    shaders_button->click();
    auto* popover = sidebar->shader_popover();
    VERIFY(popover);
    EXPECT(QTest::qWaitFor([&] { return popover->isVisible(); }));
    // NB: The card starts level with the top of the button.
    auto card_top = popover->card().mapToGlobal(popover->card().rect().topLeft()).y();
    EXPECT(abs(card_top - shaders_button->mapToGlobal(shaders_button->rect().topLeft()).y()) <= 1);

    auto choices = popover->findChildren<QRadioButton*>();
    EXPECT_EQ(choices.size(), 5);
    // NB: A shader that cannot be drawn stays listed, with a warning that says why, and cannot be picked.
    auto* snow = popover->findChild<QRadioButton*>("LadybirdGXShaderChoice_b@crx_Snow");
    VERIFY(snow);
    EXPECT(!snow->isEnabled());
    EXPECT(snow->toolTip().contains("iSnow"));
    auto warnings = popover->findChildren<QLabel*>("LadybirdGXShaderWarning");
    EXPECT_EQ(warnings.size(), 1);
    EXPECT(!warnings.first()->pixmap().isNull());
    auto* off = popover->findChild<QRadioButton*>("LadybirdGXShaderChoice_Off");
    auto* rain = popover->findChild<QRadioButton*>("LadybirdGXShaderChoice_b@crx_Rain");
    VERIFY(off && rain);
    EXPECT(rain->isChecked() && !off->isChecked());
    // NB: Shaders of several mods come under the names of their mods.
    EXPECT_EQ(popover->findChildren<QLabel*>("LadybirdGXShaderMod").size(), 2);

    // NB: A shader that is off leaves Off picked.
    GXModState::the().set_features(MUST(JsonValue::from_string(R"([
        {"key":"shaders","name":"Shaders","category":"effects","enabled":false,"available":true,"active":false,
         "variants":[{"mod":"b@crx","modName":"Weather","variant":"Rain","name":"Rain"}],"choice":null}
    ])"sv)));
    EXPECT(QTest::qWaitFor([&] {
        auto* off = popover->findChild<QRadioButton*>("LadybirdGXShaderChoice_Off");
        return off && off->isChecked() && popover->findChildren<QRadioButton*>().size() == 2;
    }));
    EXPECT(popover->findChildren<QLabel*>("LadybirdGXShaderMod").isEmpty());
    popover->close();
    GXModState::the().set_features(MUST(JsonValue::from_string(R"([])"sv)));
}

TEST_CASE(gx_feature_switches_go_through_the_hub_and_back)
{
    auto& state = GXModState::the();
    auto is_on = [&](bool on) {
        return [&state, on] {
            auto wallpaper = state.feature("wallpaper"sv);
            return wallpaper.has_value() && wallpaper->enabled == on;
        };
    };
    state.set_feature_enabled("wallpaper"sv, true);
    EXPECT(QTest::qWaitFor(is_on(true)));
    // NB: The Hub tells of every feature, though no mod is installed to provide them.
    EXPECT_EQ(state.features().size(), 13u);
    EXPECT(!state.feature("wallpaper"sv)->available);
    state.set_feature_enabled("wallpaper"sv, false);
    EXPECT(QTest::qWaitFor(is_on(false)));
}

static QAction* split_action_of(Tab& tab)
{
    auto* menu = tab.context_menu();
    emit menu->aboutToShow();
    for (auto* action : menu->actions()) {
        if (action->objectName() == "LadybirdSplitScreenAction")
            return action;
    }
    return nullptr;
}

static QPointer<MessagePopover> show_popover(BrowserWindow& window)
{
    QPointer popover = new MessagePopover(&window, 400, "Title", "Body", {}, { "Accept", {} });
    popover->show();
    return popover;
}

// Qt activates the window of a popup once the popup closes, so a popup has to be gone before another window is
// activated, or its window would come back in front of that one.
TEST_CASE(new_window_closes_the_popups_of_other_windows)
{
    auto& window = Application::the().new_window({ URL::about_blank() });

    auto open_popover = show_popover(window);
    EXPECT_EQ(QApplication::activePopupWidget(), open_popover.data());
    Application::the().new_window({ URL::about_blank() });
    EXPECT(!open_popover->isVisible());
    EXPECT_EQ(QApplication::activePopupWidget(), nullptr);

    auto closing_popover = show_popover(window);
    closing_popover->close();
    Application::the().new_window({ URL::about_blank() });
    EXPECT(!closing_popover->isVisible());
    EXPECT_EQ(QApplication::activePopupWidget(), nullptr);

    QMenu menu(&window);
    menu.addAction("Item");
    menu.popup({});
    EXPECT_EQ(QApplication::activePopupWidget(), &menu);
    Application::the().new_window({ URL::about_blank() });
    EXPECT(!menu.isVisible());
    EXPECT_EQ(QApplication::activePopupWidget(), nullptr);
}

TEST_CASE(window_brought_to_front_closes_only_the_popups_of_other_windows)
{
    auto& window = Application::the().new_window({ URL::about_blank() });
    auto& other_window = Application::the().new_window({ URL::about_blank() });

    auto popover = show_popover(window);
    window.bring_to_front();
    EXPECT(popover->isVisible());
    other_window.bring_to_front();
    EXPECT(!popover->isVisible());
}

TEST_CASE(passkey_prompt_waits_for_its_window_while_another_window_is_in_front)
{
    auto& other_window = Application::the().new_window({ URL::about_blank() });
    auto& window = Application::the().new_window({ URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return QApplication::activeWindow() == &window; }));

    auto is_answered = false;
    window.view().on_request_passkey_choice(WebView::PasskeyChoiceKind::Account, "example.com"_string, { "Passkey"_utf16 }, [&](auto) { is_answered = true; });
    QPointer prompt = QApplication::activePopupWidget();
    VERIFY(prompt);

    close_popups_of_other_windows(other_window);
    EXPECT(!prompt->isVisible());
    QTest::qWait(50);
    EXPECT(!is_answered);
    window.view().on_dismiss_passkey_prompt();
}

TEST_CASE(permission_prompt_waits_for_its_window_while_another_window_is_in_front)
{
    auto& other_window = Application::the().new_window({ URL::about_blank() });
    auto& window = Application::the().new_window({ URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return QApplication::activeWindow() == &window; }));

    WebView::PermissionPromptRequest request { Web::Permissions::PermissionName::Geolocation, URL::about_blank().origin() };
    auto is_answered = false;
    window.view().on_request_permission(request, [&](auto) { is_answered = true; });
    QPointer prompt = QApplication::activePopupWidget();
    VERIFY(prompt);

    // A window manager can take a while to activate the other window, and the prompt must not be dismissed until then.
    close_popups_of_other_windows(other_window);
    EXPECT(!prompt->isVisible());
    QTest::qWait(50);
    EXPECT(!is_answered);

    other_window.bring_to_front();
    EXPECT(QTest::qWaitFor([&] { return QApplication::activeWindow() == &other_window; }));
    QTest::qWait(50);
    EXPECT(!is_answered);
    window.view().on_cancel_permission_prompt(request);
}

static Optional<String> do_window_request(WebView::WindowRequest const& request, Optional<u64>* new_window_key = nullptr)
{
    Optional<String> error;
    auto is_done = false;
    Application::the().do_window_request(request, [&](Optional<String> request_error, Optional<u64> window_key) {
        error = move(request_error);
        if (new_window_key)
            *new_window_key = window_key;
        is_done = true;
    });
    VERIFY(QTest::qWaitFor([&] { return is_done; }));
    return error;
}

static WebView::WindowRequest request_for_popup_window(StringView url)
{
    WebView::WindowRequest request;
    request.kind = WebView::WindowRequest::Kind::OpenWindow;
    request.urls.append(URL::Parser::basic_parse(url).release_value());
    request.extension_name = "Extension"_string;
    request.is_popup = true;
    return request;
}

static HubWindow* open_popup_window(WebView::WindowRequest const& request)
{
    Optional<u64> key;
    EXPECT(!do_window_request(request, &key).has_value());
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* window = as_if<HubWindow>(widget); window && window->hub_window_key() == key)
            return window;
    }
    return nullptr;
}

static void click_at(QWidget& widget, QPoint position)
{
    for (auto type : { QEvent::MouseButtonPress, QEvent::MouseButtonRelease }) {
        QMouseEvent event(type, QPointF(position), QPointF(widget.mapToGlobal(position)), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&widget, &event);
    }
}

TEST_CASE(split_screen_shows_two_tabs_side_by_side)
{
    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank(), URL::about_blank(), URL::about_blank() });
    window.resize(1200, 700);
    auto& tab_widget = window.tab_widget();
    auto* tab_bar = tab_widget.tab_bar();
    auto* left = window.tab_at(0);
    auto* right = window.tab_at(2);
    auto* outsider = window.tab_at(3);
    window.activate_tab(0);
    EXPECT(QTest::qWaitFor([&] { return window.isVisible() && left->is_loaded(); }));

    // The menu of an inactive tab splits it with the current tab, beside it on its right, and selects it.
    auto* action = split_action_of(*right);
    VERIFY(action);
    EXPECT(action->isVisible());
    EXPECT_EQ(action->text(), "Create &Split Screen");
    EXPECT(!split_action_of(*left)->isVisible());
    action->trigger();
    EXPECT_EQ(window.current_tab(), right);
    EXPECT_EQ(window.tab_index(left), 0);
    EXPECT_EQ(window.tab_index(right), 1);
    VERIFY(left->split_id().has_value());
    auto split_id = *left->split_id();
    EXPECT_EQ(right->split_id(), split_id);

    // Both pages show, each by a host of its own, and each pane's toolbar holds the address field of its tab.
    auto const& shown = tab_widget.shown_split();
    VERIFY(shown.has_value());
    EXPECT_EQ(shown->left, left);
    EXPECT_EQ(shown->right, right);
    EXPECT(QTest::qWaitFor([&] { return right->is_loaded() && left->view().isVisible() && right->view().isVisible(); }));
    EXPECT(tab_widget.page_host().shows(left->view()));
    EXPECT(!tab_widget.page_host().shows(right->view()));
    VERIFY(tab_widget.split_toolbar());
    EXPECT_EQ(tab_widget.split_toolbar()->tab(), left);
    EXPECT_EQ(tab_widget.toolbar().tab(), right);
    EXPECT(tab_widget.split_toolbar()->isVisible());
    auto left_x = left->view().mapTo(&window, QPoint()).x();
    auto right_x = right->view().mapTo(&window, QPoint()).x();
    EXPECT(left_x < right_x);
    EXPECT(abs(left->view().width() - right->view().width()) <= 2);
    EXPECT(tab_widget.split_toolbar()->mapTo(&window, QPoint()).x() < tab_widget.toolbar().mapTo(&window, QPoint()).x());
    if (auto path = qgetenv("LADYBIRD_SPLIT_SCREEN_SCREENSHOT"); !path.isEmpty()) {
        QTest::qWait(300);
        window.grab().save(QString::fromUtf8(path) + "-split.png");
    }

    // The grip resizes the panes.
    window.set_split_fraction(split_id, 0.3f);
    EXPECT(left->view().width() < right->view().width());
    window.set_split_fraction(split_id, 0.5f);

    // So does dragging the bar between the pages, with the resize cursor: to the left, the left pane narrows.
    auto* gap_handle = window.findChild<QWidget*>("LadybirdSplitGapHandle");
    VERIFY(gap_handle);
    EXPECT(gap_handle->isVisible());
    EXPECT_EQ(gap_handle->cursor().shape(), Qt::SplitHCursor);
    EXPECT(gap_handle->mapTo(&window, QPoint()).x() > left->view().mapTo(&window, QPoint()).x() + left->view().width() - 2);
    auto drag_handle = [&](int dx) {
        auto start = gap_handle->rect().center();
        auto send = [&](QEvent::Type type, QPoint position, Qt::MouseButtons buttons) {
            QMouseEvent event(type, QPointF(position), QPointF(gap_handle->mapToGlobal(position)), Qt::LeftButton, buttons, Qt::NoModifier);
            QApplication::sendEvent(gap_handle, &event);
        };
        send(QEvent::MouseButtonPress, start, Qt::LeftButton);
        send(QEvent::MouseMove, start + QPoint(dx / 2, 0), Qt::LeftButton);
        send(QEvent::MouseMove, start + QPoint(dx, 0), Qt::LeftButton);
        send(QEvent::MouseButtonRelease, start + QPoint(dx, 0), Qt::NoButton);
    };
    drag_handle(-150);
    EXPECT(left->view().width() < right->view().width() - 200);
    drag_handle(300);
    EXPECT(left->view().width() > right->view().width() + 200);
    window.set_split_fraction(split_id, 0.5f);

    // Clicking in the other pane makes its tab current, and the split stays.
    click_at(left->view(), QPoint(20, 20));
    EXPECT_EQ(window.current_tab(), left);
    EXPECT(tab_widget.shown_split().has_value());
    EXPECT(right->view().isVisible());

    // A tab outside the split shows alone, and selecting a tab of the split brings it back.
    window.activate_tab(window.tab_index(outsider));
    EXPECT(!tab_widget.shown_split().has_value());
    EXPECT_EQ(right->view().parentWidget(), right);
    EXPECT(!tab_widget.split_toolbar()->isVisible());
    EXPECT(tab_widget.page_host().shows(outsider->view()));
    window.activate_tab(window.tab_index(right));
    EXPECT(tab_widget.shown_split().has_value());
    EXPECT(right->view().isVisible() && left->view().isVisible());

    // The divider between the two tabs in the strip ends the split.
    auto divider = tab_bar->split_divider_rect(split_id);
    VERIFY(divider.has_value());
    EXPECT_EQ(tab_bar->split_divider_at(divider->center()), split_id);
    if (auto path = qgetenv("LADYBIRD_SPLIT_SCREEN_SCREENSHOT"); !path.isEmpty()) {
        QMouseEvent hover(QEvent::MouseMove, QPointF(divider->center()), QPointF(tab_bar->mapToGlobal(divider->center())), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(tab_bar, &hover);
        window.grab().save(QString::fromUtf8(path) + "-divider.png");
    }
    click_at(*tab_bar, divider->center());
    EXPECT(!left->split_id().has_value());
    EXPECT(!right->split_id().has_value());
    EXPECT(!tab_widget.shown_split().has_value());
    EXPECT_EQ(right->view().parentWidget(), right);
    EXPECT(tab_widget.page_host().shows(right->view()));

    // The tab menu ends a split too, and so does closing one side.
    window.split_with_current_tab(*outsider);
    VERIFY(right->split_id().has_value());
    EXPECT_EQ(split_action_of(*outsider)->text(), "Close &Split Screen");
    split_action_of(*outsider)->trigger();
    EXPECT(!outsider->split_id().has_value());
    window.activate_tab(window.tab_index(right));
    window.split_with_current_tab(*outsider);
    EXPECT(tab_widget.shown_split().has_value());
    window.request_to_close_tab(window.tab_index(outsider));
    EXPECT(QTest::qWaitFor([&] { return !right->split_id().has_value(); }));
    EXPECT(!tab_widget.shown_split().has_value());
    EXPECT(tab_widget.page_host().shows(window.current_tab()->view()));

    // A pinned tab is in no split.
    window.activate_tab(window.tab_index(right));
    window.split_with_current_tab(*left);
    VERIFY(left->split_id().has_value());
    window.pin_tab(*left);
    EXPECT(!left->split_id().has_value());
    EXPECT(!right->split_id().has_value());
    EXPECT(!tab_widget.shown_split().has_value());
}

TEST_CASE(a_tab_dragged_onto_the_page_shows_where_it_would_split_the_screen)
{
    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank(), URL::about_blank() });
    window.resize(1200, 700);
    auto& tab_widget = window.tab_widget();
    auto* tab_bar = tab_widget.tab_bar();
    auto* shown = window.tab_at(0);
    auto* dragged = window.tab_at(2);
    window.activate_tab(0);
    EXPECT(QTest::qWaitFor([&] { return window.isVisible() && shown->is_loaded(); }));

    // Pressing the tab selects it, and moving the pointer a little along the strip drags it.
    auto press_at = tab_bar->tabRect(2).center();
    auto send_mouse = [&](QEvent::Type type, QPoint position, Qt::MouseButtons buttons) {
        QMouseEvent event(type, QPointF(position), QPointF(tab_bar->mapToGlobal(position)), Qt::LeftButton, buttons, Qt::NoModifier);
        QApplication::sendEvent(tab_bar, &event);
    };
    send_mouse(QEvent::MouseButtonPress, press_at, Qt::LeftButton);
    EXPECT_EQ(window.current_tab(), dragged);
    // NB: The drag follows where the pointer is, which stays in the strip.
    QCursor::setPos(tab_bar->mapToGlobal(press_at + QPoint(30, 0)));
    EXPECT(QTest::qWaitFor([&] { return QCursor::pos() == tab_bar->mapToGlobal(press_at + QPoint(30, 0)); }));
    send_mouse(QEvent::MouseMove, press_at + QPoint(30, 0), Qt::LeftButton);

    QMimeData mime_data;
    mime_data.setData("application/x-ladybird-tab", QByteArray {});
    auto page_point = [&](qreal x_fraction) {
        auto& view = shown->view();
        return tab_widget.mapFrom(&window, view.mapTo(&window, QPoint(qRound(view.width() * x_fraction), view.height() / 2)));
    };
    // NB: Qt passes on a drag's moves only to a widget that the drag has entered.
    auto entered = false;
    auto drag_to = [&](QPoint position) {
        if (!exchange(entered, true)) {
            QDragEnterEvent event(QPointF(position), Qt::MoveAction, &mime_data, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&tab_widget, &event);
            return event.isAccepted();
        }
        QDragMoveEvent event(QPointF(position), Qt::MoveAction, &mime_data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&tab_widget, &event);
        return event.isAccepted();
    };

    // Over the page, the half under the pointer shows the drop zone, beside the tab that was shown before the press.
    auto right_half = page_point(0.75);
    EXPECT(drag_to(right_half));
    EXPECT_EQ(window.current_tab(), shown);
    auto* zone = tab_widget.findChild<QWidget*>("LadybirdSplitDropZone");
    VERIFY(zone);
    EXPECT(zone->isVisible());
    EXPECT(zone->mapTo(&window, QPoint()).x() > shown->view().mapTo(&window, QPoint()).x());
    EXPECT(shown->view().width() < tab_widget.width() / 2 + 10);
    if (auto path = qgetenv("LADYBIRD_SPLIT_SCREEN_SCREENSHOT"); !path.isEmpty())
        window.grab().save(QString::fromUtf8(path) + "-drop-zone.png");

    // Moving to the other half moves the zone there.
    EXPECT(drag_to(page_point(0.1)));
    EXPECT(zone->isVisible());
    EXPECT(zone->mapTo(&window, QPoint()).x() < shown->view().mapTo(&window, QPoint()).x());

    // Leaving the page area puts the page back as it was.
    QDragLeaveEvent leave;
    QApplication::sendEvent(&tab_widget, &leave);
    EXPECT(!zone->isVisible());
    EXPECT(shown->view().width() > tab_widget.width() / 2);
    send_mouse(QEvent::MouseButtonRelease, press_at, Qt::NoButton);

    // A tab dropped on the left half takes that side, beside the tab shown there, and is current.
    window.split_with_dropped_tab(*dragged, *shown, SplitSide::Left);
    auto const& split = tab_widget.shown_split();
    VERIFY(split.has_value());
    EXPECT_EQ(split->left, dragged);
    EXPECT_EQ(split->right, shown);
    EXPECT_EQ(window.current_tab(), dragged);
    EXPECT_EQ(window.tab_index(dragged) + 1, window.tab_index(shown));
}

TEST_CASE(a_restored_window_comes_back_with_its_split_screens)
{
    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank(), URL::about_blank() });
    window.resize(1200, 700);
    Vector<Tab*> tabs { window.tab_at(0), window.tab_at(1), window.tab_at(2) };
    Vector<Optional<SessionTabSplit>> saved { SessionTabSplit { .id = 7, .fraction = 300 }, SessionTabSplit { .id = 7, .fraction = 300 }, {} };
    window.restore_splits(tabs, saved);

    VERIFY(tabs[0]->split_id().has_value());
    EXPECT_EQ(tabs[1]->split_id(), tabs[0]->split_id());
    EXPECT(!tabs[2]->split_id().has_value());
    window.activate_tab(1);
    auto const& split = window.tab_widget().shown_split();
    VERIFY(split.has_value());
    EXPECT_EQ(split->left, tabs[0]);
    EXPECT_EQ(split->right, tabs[1]);
    EXPECT(abs(split->fraction - 0.3f) < 0.001f);
}

static bool shows_shared_new_tab(BrowserWindow& window, Tab& tab)
{
    auto& shared = window.shared_new_tab();
    return shared.view() && shared.shown_in() == &tab && window.current_tab() == &tab
        && window.tab_widget().page_host().shows(*shared.view()) && shared.view()->isVisible() && !tab.view().isVisible();
}

static bool shows_own_page(BrowserWindow& window, Tab& tab)
{
    return window.shared_new_tab().shown_in() != &tab && window.tab_widget().page_host().shows(tab.view()) && tab.view().isVisible();
}

TEST_CASE(going_back_to_the_new_tab_page_closes_a_sidebar_panel_over_it)
{
    auto saved_sidebar = Application::settings().sidebar();
    ScopeGuard restore_sidebar = [&] { Application::settings().set_sidebar(saved_sidebar); };
    String first;
    String second;
    Application::settings().set_sidebar(sidebar_with_two_local_sites(first, second));

    auto& window = Application::the().new_window({ URL::about_newtab() });
    window.resize(1200, 700);
    auto* tab = window.current_tab();
    EXPECT(QTest::qWaitFor([&] { return shows_shared_new_tab(window, *tab); }));
    auto& page = *window.shared_new_tab().view();
    auto& panel = *window.sidebar_panel();

    window.gx_sidebar()->button_for_item(first)->click();
    EXPECT(panel.shown_item().has_value());
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(page.width() - 20, 20), QPointF(page.mapToGlobal(QPoint(page.width() - 20, 20))), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&page, &press);
    EXPECT(!panel.shown_item().has_value());
}

TEST_CASE(new_tabs_of_a_window_show_one_new_tab_page)
{
    auto& window = Application::the().new_window({ URL::about_newtab() });
    auto* first = window.current_tab();
    EXPECT(QTest::qWaitFor([&] { return shows_shared_new_tab(window, *first); }));
    auto* shared_view = window.shared_new_tab().view();

    auto& second = window.new_tab_from_url(URL::about_newtab(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    EXPECT(QTest::qWaitFor([&] { return shows_shared_new_tab(window, second); }));
    EXPECT_EQ(window.shared_new_tab().view(), shared_view);
    // NB: Until its own page commits, a tab that navigates replaces it, and has no new tab page to go back to.
    EXPECT(QTest::qWaitFor([&] { return first->view().url() == URL::about_newtab() && second.view().url() == URL::about_newtab(); }));

    // The page names itself in its fragment, and only to its own window.
    EXPECT(QTest::qWaitFor([&] { return shared_view->url().fragment().has_value(); }));
    EXPECT_EQ(SharedNewTab::find(*shared_view->url().fragment()), &window.shared_new_tab());

    // A site opened from the speed dial in a new tab opens beside the tab, as the page asks its window by name. A page of
    // a private window cannot ask this one.
    auto open_from_speed_dial = [&](WebView::IsPrivate is_private) {
        JsonObject data;
        data.set("url"sv, "http://localhost:1/"_string);
        data.set("inNewTab"sv, true);
        data.set("sharedPage"sv, MUST(String::from_utf8(*shared_view->url().fragment())));
        NewTabPage(0, is_private).received_message("open"_string, data);
    };
    auto tabs = window.tab_count();
    open_from_speed_dial(WebView::IsPrivate::Yes);
    EXPECT_EQ(window.tab_count(), tabs);
    open_from_speed_dial(WebView::IsPrivate::No);
    EXPECT_EQ(window.tab_count(), tabs + 1);
    EXPECT(shows_shared_new_tab(window, second));
    EXPECT(window.definitely_close_tab(window.tab_count() - 1));

    // A tab that leaves the new tab page shows its own page, and one that goes back to it shows the shared page again.
    // The page that the user opens it from keeps the focus, as the tab's own page takes its place.
    auto page = URL::Parser::basic_parse("data:text/html,<title>Away</title>"sv).release_value();
    shared_view->setFocus(Qt::MouseFocusReason);
    EXPECT_EQ(window.focusWidget(), shared_view);
    window.shared_new_tab().open(page, false);
    EXPECT(QTest::qWaitFor([&] { return shows_own_page(window, second) && second.view().url() == page; }));
    EXPECT_EQ(window.focusWidget(), &second.view());
    EXPECT(SharedNewTab::is_shared_page_for(shared_view->url()));

    EXPECT(QTest::qWaitFor([&] { return second.view().can_navigate_back(); }));
    second.view().traverse_the_history_by_delta(-1);
    EXPECT(QTest::qWaitFor([&] { return shows_shared_new_tab(window, second); }));

    // Going to the new tab page from another page joins the shared page too.
    second.navigate(page);
    EXPECT(QTest::qWaitFor([&] { return shows_own_page(window, second) && second.view().url() == page; }));
    second.navigate(URL::about_newtab());
    EXPECT(QTest::qWaitFor([&] { return shows_shared_new_tab(window, second); }));

    window.activate_tab(0);
    EXPECT(QTest::qWaitFor([&] { return shows_shared_new_tab(window, *first); }));

    // The page outlives the tabs that show it.
    EXPECT(window.definitely_close_tab(0));
    EXPECT(QTest::qWaitFor([&] { return shows_shared_new_tab(window, second); }));
    EXPECT_EQ(window.shared_new_tab().view(), shared_view);

    // Another window has a page of its own.
    auto& other_window = Application::the().new_window({ URL::about_newtab() });
    EXPECT(QTest::qWaitFor([&] { return shows_shared_new_tab(other_window, *other_window.current_tab()); }));
    EXPECT(other_window.shared_new_tab().view() != shared_view);

    // A tab that moves to another window shows that window's page.
    other_window.new_tab_from_url(URL::about_newtab(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    auto* moved = other_window.tab_at(1);
    EXPECT(QTest::qWaitFor([&] { return shows_shared_new_tab(other_window, *moved); }));
    other_window.move_tab_to_window(1, window, 1);
    EXPECT(QTest::qWaitFor([&] { return shows_shared_new_tab(window, *moved); }));
    EXPECT_EQ(window.shared_new_tab().view(), shared_view);
    EXPECT(QTest::qWaitFor([&] { return shows_shared_new_tab(other_window, *other_window.current_tab()); }) || !other_window.isVisible());
}

static Vector<BrowserWindow*> visible_browser_windows()
{
    Vector<BrowserWindow*> windows;
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* window = qobject_cast<BrowserWindow*>(widget); window && window->isVisible())
            windows.append(window);
    }
    return windows;
}

TEST_CASE(closing_the_last_tab_of_the_only_window_reveals_a_new_tab)
{
    auto page = URL::Parser::basic_parse("data:text/html,<title>Last</title>"sv).release_value();
    auto& window = Application::the().new_window({ page });
    // NB: The window counts as the only one while the others are out of sight. They are hidden rather than closed, as a
    //     window whose page still loads may take a while to close.
    Vector<QPointer<BrowserWindow>> hidden_windows;
    for (auto* other_window : visible_browser_windows()) {
        if (other_window == &window)
            continue;
        other_window->hide();
        hidden_windows.append(other_window);
    }
    VERIFY(visible_browser_windows().size() == 1);
    EXPECT(QTest::qWaitFor([&] { return window.current_tab()->view().url() == page; }));
    // NB: The session store knows the page once the tab reports its history, which it can then reopen.
    EXPECT(QTest::qWaitFor([&] {
        auto tab_id = window.current_tab()->session_tab_id();
        auto history = tab_id.has_value() ? window.session().load_tab_history(*tab_id) : Optional<WebView::SessionHistorySnapshot> {};
        return history.has_value() && !history->entries.is_empty();
    }));

    // The last tab cannot close: it becomes another tab in its place, a new one with no history to go back to, and the
    // tab it was can be reopened.
    auto* closed_tab = window.current_tab();
    EXPECT(window.definitely_close_tab(0));
    EXPECT(window.isVisible());
    EXPECT_EQ(window.tab_count(), 1);
    auto* new_tab = window.current_tab();
    EXPECT(new_tab != closed_tab);
    EXPECT(QTest::qWaitFor([&] { return shows_shared_new_tab(window, *new_tab) && new_tab->view().url() == URL::about_newtab(); }));
    EXPECT(!new_tab->view().can_navigate_back());
    EXPECT_EQ(window.focusWidget(), &new_tab->location_edit());
    EXPECT(Application::the().reopen_recently_closed_tab_action()->isEnabled());

    // A new tab that went nowhere stays as it is.
    EXPECT(!window.definitely_close_tab(0));
    EXPECT_EQ(window.tab_count(), 1);
    EXPECT_EQ(window.current_tab(), new_tab);

    // A window among others closes with its last tab.
    auto& other_window = Application::the().new_window({ page });
    EXPECT(QTest::qWaitFor([&] { return visible_browser_windows().size() == 2; }));
    EXPECT(other_window.definitely_close_tab(0));
    EXPECT(QTest::qWaitFor([&] { return visible_browser_windows().size() == 1; }));
    EXPECT(window.isVisible());

    for (auto& hidden_window : hidden_windows) {
        if (hidden_window)
            hidden_window->show();
    }
}

static QPointer<ExtensionWindow> open_extension_window()
{
    return as_if<ExtensionWindow>(open_popup_window(request_for_popup_window("moz-extension://4b1d5a0e-5a3c-4a52-8e4c-1d1f0f3f8a11/page.html"sv)));
}

TEST_CASE(only_the_popup_of_an_extension_page_opens_without_a_browser_window)
{
    auto window = open_extension_window();
    VERIFY(window);
    EXPECT(window->isVisible());
    EXPECT(window->windowTitle().endsWith("Extension"));

    EXPECT(is<BrowserWindow>(open_popup_window(request_for_popup_window("about:blank"sv))));

    window->close();
    EXPECT(QTest::qWaitFor([&] { return !window; }));
}

TEST_CASE(popup_window_without_a_url_is_not_named_after_the_extension_that_opened_it)
{
    auto& settings = Application::settings();
    auto new_tab_page_url = settings.new_tab_page_url();
    settings.set_new_tab_page_url(URL::Parser::basic_parse("moz-extension://9c0f1e52-7f0b-4c55-a3f7-2f6f3d1b6c22/new-tab.html"sv).release_value());

    auto request = request_for_popup_window("about:blank"sv);
    request.urls.clear();
    EXPECT(is<BrowserWindow>(open_popup_window(request)));

    settings.set_new_tab_page_url(new_tab_page_url);
}

TEST_CASE(extensions_change_and_close_the_window_of_their_page)
{
    auto& browser_window = Application::the().new_window({ URL::about_blank() });
    auto window = open_extension_window();
    VERIFY(window);

    auto request_of_kind = [](WebView::WindowRequest::Kind kind) {
        WebView::WindowRequest request;
        request.kind = kind;
        return request;
    };
    auto activate = request_of_kind(WebView::WindowRequest::Kind::ActivateTab);
    activate.view_id = window->view().view_id();
    EXPECT(!do_window_request(activate).has_value());

    auto pin = request_of_kind(WebView::WindowRequest::Kind::SetTabPinned);
    pin.view_id = window->view().view_id();
    pin.pinned = true;
    EXPECT(do_window_request(pin).has_value());

    auto move_out = request_of_kind(WebView::WindowRequest::Kind::MoveTabs);
    move_out.moves.append({ window->view().view_id(), browser_window.hub_window_key(), 0 });
    EXPECT(do_window_request(move_out).has_value());

    auto move_in = request_of_kind(WebView::WindowRequest::Kind::MoveTabs);
    move_in.moves.append({ browser_window.view().view_id(), window->hub_window_key(), 0 });
    EXPECT(do_window_request(move_in).has_value());
    EXPECT_EQ(browser_window.tab_count(), 1);

    auto resize = request_of_kind(WebView::WindowRequest::Kind::ChangeWindow);
    resize.window_key = window->hub_window_key();
    resize.width = 432;
    resize.height = 321;
    EXPECT(!do_window_request(resize).has_value());
    EXPECT_EQ(window->frameGeometry().width(), 432);
    EXPECT_EQ(window->frameGeometry().height(), 321);

    auto remove = request_of_kind(WebView::WindowRequest::Kind::RemoveWindow);
    remove.window_key = window->hub_window_key();
    EXPECT(!do_window_request(remove).has_value());
    EXPECT(QTest::qWaitFor([&] { return !window; }));
    EXPECT(browser_window.isVisible());
}

TEST_CASE(extension_window_names_the_site_once_its_page_leaves_the_extension)
{
    auto window = open_extension_window();
    VERIFY(window);
    auto* site_label = window->findChild<QLabel*>({}, Qt::FindDirectChildrenOnly);
    VERIFY(site_label);
    EXPECT(!site_label->isVisible());

    window->view().load(URL::Parser::basic_parse("data:text/html,Site"sv).release_value());
    EXPECT(QTest::qWaitFor([&] { return site_label->isVisible(); }));
    EXPECT_EQ(site_label->text(), "data:");
    // The label names the page as soon as it starts to load, but a load that starts before the page commits can be lost.
    EXPECT(QTest::qWaitFor([&] { return window->view().url().scheme() == "data"sv; }));

    // A site can write into the about:blank that it goes on to, so that one is not the extension either.
    window->view().load(URL::about_blank());
    EXPECT(QTest::qWaitFor([&] { return site_label->text() == "about:"; }));
    EXPECT(site_label->isVisible());

    window->close();
    EXPECT(QTest::qWaitFor([&] { return !window; }));
}

TEST_CASE(extension_window_tells_what_its_page_uses)
{
    auto window = open_extension_window();
    VERIFY(window);
    auto shown_labels = [&] {
        auto labels = window->findChildren<QLabel*>({}, Qt::FindDirectChildrenOnly);
        labels.removeIf([](auto* label) { return !label->isVisible(); });
        return labels;
    };
    auto shown_texts = [&] {
        QStringList texts;
        for (auto* label : shown_labels())
            texts.append(label->text());
        return texts;
    };
    auto set_in_use = [&](bool microphone, bool camera) {
        auto state = HubConnection::the().view_description(window->view().view_id());
        state.uses_microphone_indicator_visible = microphone;
        state.uses_camera_indicator_visible = camera;
        window->view().set_state(move(state));
        window->view().on_tab_indicator_change(WebView::TabIndicator::UsingMicrophone, microphone);
        window->view().on_tab_indicator_change(WebView::TabIndicator::UsingCamera, camera);
    };
    EXPECT(shown_texts().isEmpty());

    set_in_use(false, true);
    EXPECT_EQ(shown_texts(), QStringList { "Using your camera" });
    set_in_use(true, true);
    EXPECT_EQ(shown_texts(), QStringList { QStringLiteral("Using your microphone \u00B7 Using your camera") });

    // A narrow window still tells all of it.
    auto& in_use_label = *shown_labels().first();
    window->resize(120, 400);
    EXPECT(QTest::qWaitFor([&] {
        auto needed = in_use_label.fontMetrics().boundingRect(QRect { 0, 0, in_use_label.width(), 1000 }, Qt::TextWordWrap, in_use_label.text());
        return window->width() < 200 && in_use_label.height() >= needed.height();
    }));

    set_in_use(false, false);
    EXPECT(shown_texts().isEmpty());

    window->close();
    EXPECT(QTest::qWaitFor([&] { return !window; }));
}

TEST_CASE(extension_window_shows_the_permission_prompts_of_its_page)
{
    auto window = open_extension_window();
    VERIFY(window);
    VERIFY(QTest::qWaitFor([&] { return QApplication::activeWindow() == window; }));

    auto is_showing_prompt = [&] {
        return any_of(window->findChildren<QWidget*>(), [](auto* widget) { return widget->isVisible() && is<PermissionPromptPopover>(widget); });
    };
    WebView::PermissionPromptRequest request { Web::Permissions::PermissionName::Geolocation, URL::about_blank().origin() };
    // The offscreen platform gives the focus to a popup, which makes its window inactive on macOS, and that holds the
    // prompt back. So the prompt has to be there before events are handled.
    window->view().on_request_permission(request, [](auto) { });
    EXPECT(is_showing_prompt());

    window->view().on_cancel_permission_prompt(request);
    EXPECT(QTest::qWaitFor([&] { return !is_showing_prompt(); }));

    window->close();
    EXPECT(QTest::qWaitFor([&] { return !window; }));
}

TEST_CASE(close_check_of_an_extension_window_approves_only_the_page_that_it_asked)
{
    auto window = open_extension_window();
    VERIFY(window);
    // A page counts as one that needs the check until it has told, so this waits for the script to have run.
    window->view().load_html("<script>addEventListener('beforeunload', () => {}); document.title = 'Ready';</script>"sv);
    EXPECT(QTest::qWaitFor([&] { return window->windowTitle() == "Ready - Extension"; }));
    EXPECT(QTest::qWaitFor([&] { return window->view().needs_beforeunload_check(); }));

    Optional<bool> approved;
    window->request_close_preflight([&](bool is_approved) { approved = is_approved; });
    EXPECT(!approved.has_value());
    window->cancel_window_close_preflight();
    EXPECT_EQ(approved, false);

    // The page answers in order, so its answer to the canceled check is here once it answered this one.
    auto is_answered = false;
    window->view().request_close_preflight([&](bool) { is_answered = true; });
    VERIFY(QTest::qWaitFor([&] { return is_answered; }));
    EXPECT(!window->is_window_close_approved());
    EXPECT_EQ(approved, false);

    window->request_close_preflight([&](bool is_approved) { approved = is_approved; });
    VERIFY(QTest::qWaitFor([&] { return approved == true; }));
    EXPECT(window->is_window_close_approved());
    window->view().load_html("Next page"sv);
    EXPECT(QTest::qWaitFor([&] { return !window->is_window_close_approved(); }));

    window->close();
    EXPECT(QTest::qWaitFor([&] { return !window; }));
}

static JavaScriptDialog& dialog_of_page(ExtensionWindow const& window)
{
    for (auto* widget : window.view().findChildren<QWidget*>()) {
        if (auto* dialog = as_if<JavaScriptDialog>(widget))
            return *dialog;
    }
    VERIFY_NOT_REACHED();
}

TEST_CASE(extension_window_shows_the_dialogs_of_its_page)
{
    auto window = open_extension_window();
    VERIFY(window);
    auto& dialog = dialog_of_page(*window);

    // The title changes only once the page goes on, after the user closed its dialog.
    window->view().load_html("<script>alert('Hello'); document.title = 'Done';</script>"sv);
    EXPECT(QTest::qWaitFor([&] { return dialog.type() == JavaScriptDialog::Type::Alert; }));
    dialog.accept();
    EXPECT(QTest::qWaitFor([&] { return window->windowTitle() == "Done - Extension"; }));

    window->close();
    EXPECT(QTest::qWaitFor([&] { return !window; }));
}

static void press_key_in_page(ExtensionWindow& window)
{
    QKeyEvent press(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, "a");
    QApplication::sendEvent(&window.view(), &press);
}

// Opens a window whose page asks the user before it goes, and adds each key press to its title.
static QPointer<ExtensionWindow> open_extension_window_that_asks_to_stay()
{
    auto window = open_extension_window();
    VERIFY(window);
    window->view().load_html(R"~~~(
        <title>Draft</title>
        <script>
            addEventListener('beforeunload', event => event.preventDefault());
            addEventListener('keydown', event => document.title += event.key);
        </script>
    )~~~"sv);
    VERIFY(QTest::qWaitFor([&] { return window->windowTitle() == "Draft - Extension"; }));

    // A page can only ask a user who has interacted with it.
    press_key_in_page(*window);
    VERIFY(QTest::qWaitFor([&] { return window->windowTitle() == "Drafta - Extension"; }));
    return window;
}

TEST_CASE(extension_window_waits_for_the_user_to_let_its_page_go)
{
    auto window = open_extension_window_that_asks_to_stay();
    auto& dialog = dialog_of_page(*window);
    auto is_asking = [&] { return dialog.type() == JavaScriptDialog::Type::BeforeUnload; };

    window->close();
    VERIFY(QTest::qWaitFor(is_asking));
    window->close();
    EXPECT(window->isVisible());
    VERIFY(is_asking());

    dialog.dismiss();
    EXPECT(!is_asking());
    EXPECT(window->isVisible());

    window->close();
    VERIFY(QTest::qWaitFor(is_asking));
    dialog.accept();
    EXPECT(QTest::qWaitFor([&] { return !window; }));
}

// Opens a window whose page keeps its process busy for a while before it lets the window close.
static QPointer<ExtensionWindow> open_extension_window_that_answers_late()
{
    auto window = open_extension_window();
    VERIFY(window);
    window->view().load_html(R"~~~(
        <script>
            addEventListener('beforeunload', () => {
                const end = performance.now() + 2000;
                while (performance.now() < end);
            });
            document.title = 'Busy';
        </script>
    )~~~"sv);
    VERIFY(QTest::qWaitFor([&] { return window->windowTitle() == "Busy - Extension"; }));
    return window;
}

TEST_CASE(extension_window_closes_without_a_page_that_does_not_respond)
{
    auto window = open_extension_window_that_answers_late();

    window->close();
    QTest::qWait(100);
    VERIFY(window);
    EXPECT(window->isVisible());
    window->close();
    EXPECT(QTest::qWaitFor([&] { return !window; }, 1000));
}

// Runs a download while the window is the only one, as only the last window asks about downloads, and answers each such
// question by keeping the window open.
class DownloadInLastWindow {
public:
    explicit DownloadInLastWindow(QWidget& window)
    {
        for (auto* widget : QApplication::topLevelWidgets()) {
            if (widget != &window && widget->isVisible() && is<HubWindow>(*widget)) {
                widget->hide();
                m_other_windows.append(widget);
            }
        }

        m_download.id = 1;
        m_download.url = URL::about_blank();
        m_download.status = WebView::FileDownloader::DownloadStatus::InProgress;
        RemoteDownloads::the().did_add(m_download);

        QObject::connect(&m_answer, &QTimer::timeout, [this] {
            if (auto* question = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                ++m_questions;
                question->reject();
            }
        });
        m_answer.start(10);
    }

    ~DownloadInLastWindow()
    {
        RemoteDownloads::the().did_remove(m_download.id, m_download.is_private);
        for (auto& window : m_other_windows) {
            if (window)
                window->show();
        }
    }

    int questions() const { return m_questions; }

private:
    Vector<QPointer<QWidget>> m_other_windows;
    Hub::DownloadState m_download {};
    QTimer m_answer;
    int m_questions { 0 };
};

TEST_CASE(extension_window_that_stays_open_for_a_download_keeps_its_page)
{
    auto window = open_extension_window_that_asks_to_stay();
    auto& dialog = dialog_of_page(*window);

    window->close();
    VERIFY(QTest::qWaitFor([&] { return dialog.type() == JavaScriptDialog::Type::BeforeUnload; }));
    {
        DownloadInLastWindow download { *window };
        dialog.accept();
        EXPECT(QTest::qWaitFor([&] { return download.questions() == 1; }));
        VERIFY(window);
        EXPECT(window->isVisible());
        press_key_in_page(*window);
        EXPECT(QTest::qWaitFor([&] { return window->windowTitle() == "Draftaa - Extension"; }));
        EXPECT_EQ(download.questions(), 1);
    }

    window->close();
    VERIFY(QTest::qWaitFor([&] { return dialog.type() == JavaScriptDialog::Type::BeforeUnload; }));
    dialog.accept();
    EXPECT(QTest::qWaitFor([&] { return !window; }));
}

TEST_CASE(extension_window_that_is_closed_twice_still_asks_about_a_download)
{
    auto window = open_extension_window();
    VERIFY(window);
    window->view().load_html("<title>Ready</title>"sv);
    VERIFY(QTest::qWaitFor([&] { return window->windowTitle() == "Ready - Extension" && !window->view().needs_beforeunload_check(); }));
    {
        DownloadInLastWindow download { *window };
        // The page agrees at once, so the second close comes before the user was asked about the download.
        window->close();
        window->close();
        EXPECT(window->isVisible());
        EXPECT(QTest::qWaitFor([&] { return download.questions() == 1; }));
        QTest::qWait(100);
        VERIFY(window);
        EXPECT(window->isVisible());
        EXPECT_EQ(download.questions(), 1);
    }

    window->close();
    EXPECT(QTest::qWaitFor([&] { return !window; }));
}

TEST_CASE(extension_window_asks_about_a_download_once_if_its_page_does_not_respond)
{
    auto window = open_extension_window_that_answers_late();
    {
        DownloadInLastWindow download { *window };
        window->close();
        QTest::qWait(100);
        window->close();
        VERIFY(window);
        EXPECT_EQ(download.questions(), 1);

        // The page answers in order, so its answer to the first close is here once it answered this one.
        auto is_answered = false;
        window->view().request_close_preflight([&](bool) { is_answered = true; });
        VERIFY(QTest::qWaitFor([&] { return is_answered; }, 10000));
        QTest::qWait(100);
        VERIFY(window);
        EXPECT(window->isVisible());
        EXPECT_EQ(download.questions(), 1);
    }

    window->close();
    EXPECT(QTest::qWaitFor([&] { return !window; }));
}

#if !defined(AK_OS_MACOS)
// On macOS, this would hold the cursor of the user, even on the offscreen platform.
TEST_CASE(extension_window_tells_who_locked_the_pointer)
{
    auto window = open_extension_window();
    VERIFY(window);
    VERIFY(QTest::qWaitFor([&] { return window->view().hasFocus(); }));
    auto* toast = window->findChild<ExclusiveAccessToast*>();
    VERIFY(toast);

    window->view().on_pointer_lock_change(true, "example.com"_string);
    EXPECT(toast->isVisible());
    window->view().on_pointer_lock_change(false, {});
    EXPECT(!toast->isVisible());

    window->close();
    EXPECT(QTest::qWaitFor([&] { return !window; }));
}
#endif

TEST_CASE(close_action_closes_the_active_extension_window)
{
    auto& browser_window = Application::the().new_window({ URL::about_blank() });
    auto window = open_extension_window();
    VERIFY(window);
    EXPECT(QTest::qWaitFor([&] { return QApplication::activeWindow() == window; }));

    for (auto* action : window->actions()) {
        if (action->shortcuts().contains(QKeySequence(Qt::CTRL | Qt::Key_W)))
            action->trigger();
    }
    EXPECT(QTest::qWaitFor([&] { return !window; }));
    EXPECT_EQ(browser_window.tab_count(), 1);
}

TEST_CASE(tabs_stay_along_the_top_of_the_window)
{
    auto saved_tab_settings = Application::settings().tab_settings();
    ScopeGuard restore_tab_settings = [&] { Application::settings().set_tab_settings(saved_tab_settings); };

    // Settings that ask for vertical tabs, as an imported file may, leave the tabs along the top, as in GX.
    auto tab_settings = saved_tab_settings;
    tab_settings.vertical_tabs_enabled = true;
    Application::settings().set_tab_settings(tab_settings);
    EXPECT(!Application::settings().tab_settings().vertical_tabs_enabled);
}
