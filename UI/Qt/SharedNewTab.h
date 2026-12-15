/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <LibURL/InternalURLs.h>
#include <LibURL/URL.h>
#include <LibWebView/Forward.h>
#include <QPointer>

namespace Ladybird {

class BrowserWindow;
class Tab;
class WebContentView;

// The new tab page of a window, as in Opera GX. Every tab of the window whose own page is the new tab page shows this one
// page in its place, so all of them show the same page, which plays the same wallpaper.
//
// A tab's own page stays behind this one, and it keeps the tab's history: a tab that leaves the new tab page shows its
// own page again, and one that goes back to it shows this one.
class SharedNewTab final {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit SharedNewTab(BrowserWindow&);
    ~SharedNewTab();

    // Whether a tab at this URL shows the shared page.
    static bool is_shared_page_for(URL::URL const&);
    // The shared page that the new tab page names in what it sends, if it is one.
    static SharedNewTab* find(StringView name);
    // So that the page does not go away with a tab that shows it.
    static void tab_will_be_destroyed(Tab&);

    void show_in(Tab&);
    void withdraw();
    void withdraw_from(Tab const& tab)
    {
        if (m_shown_in == &tab)
            withdraw();
    }

    Tab* shown_in() const { return m_shown_in; }
    WebView::IsPrivate is_private() const;
    WebContentView* view() const { return m_view; }

    // A page that the user opens from the shared page opens in the tab that shows it, or in a new tab.
    void open(URL::URL const&, bool in_new_tab);

    template<typename Callback>
    void for_each_view(Callback&& callback)
    {
        if (m_view)
            callback(*m_view);
    }

private:
    WebContentView& ensure_view();
    URL::URL url() const;
    void withdraw(bool restore_own_view);

    BrowserWindow& m_window;
    String m_name;
    QPointer<WebContentView> m_view;
    QPointer<Tab> m_shown_in;
};

}
