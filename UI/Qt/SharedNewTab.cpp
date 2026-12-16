/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashTable.h>
#include <AK/NeverDestroyed.h>
#include <QBoxLayout>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/SharedNewTab.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird {

static HashTable<SharedNewTab*>& shared_pages()
{
    static NeverDestroyed<HashTable<SharedNewTab*>> s_pages;
    return *s_pages;
}

static constexpr auto NAME_PREFIX = "shared-"sv;

SharedNewTab::SharedNewTab(BrowserWindow& window)
    : m_window(window)
{
    static u64 s_next_id = 0;
    m_name = MUST(String::formatted("{}{}", NAME_PREFIX, ++s_next_id));
    shared_pages().set(this);
}

SharedNewTab::~SharedNewTab()
{
    shared_pages().remove(this);
    delete m_view.data();
}

bool SharedNewTab::is_shared_page_for(URL::URL const& url)
{
    return url.equals(URL::about_newtab(), URL::ExcludeFragment::Yes);
}

SharedNewTab* SharedNewTab::find(StringView name)
{
    if (!name.starts_with(NAME_PREFIX))
        return nullptr;
    for (auto* page : shared_pages()) {
        if (page->m_name == name)
            return page;
    }
    return nullptr;
}

void SharedNewTab::tab_will_be_destroyed(Tab& tab)
{
    for (auto* page : shared_pages()) {
        if (page->m_shown_in == &tab)
            page->withdraw(false);
    }
}

// The page names itself in its fragment, which it sends along with what the user opens from it.
URL::URL SharedNewTab::url() const
{
    auto url = URL::about_newtab();
    url.set_fragment(m_name.bytes_as_string_view());
    return url;
}

WebContentView& SharedNewTab::ensure_view()
{
    if (m_view)
        return *m_view;

    auto initial_state = WebContentViewInitialState {
        .is_private = m_window.is_private(),
        .maximum_frames_per_second = m_window.refresh_rate(),
        .display_id = m_window.display_id(),
        .high_dynamic_range_headroom = m_window.high_dynamic_range_headroom(),
        .owner_view_id = {},
        .id_of_page_host_in_hub = m_window.tab_widget().page_host().id_in_hub(),
        // NB: It is no tab of its own, so neither extensions nor the session store see it.
        .is_tab = false,
    };
    m_view = new WebContentView(&m_window, {}, AK::move(initial_state));
    m_view->hide();
    m_view->set_window_position({ m_window.x(), m_window.y() });
    m_view->set_window_size({ m_window.width(), m_window.height() });
    // NB: The window's tabs watch it as they do their own pages, so that a click in it closes a sidebar panel over it.
    m_view->installEventFilter(&m_window.tab_widget());

    // NB: What the user opens from the page goes to the tab that shows it (see open()). Anything else that would take the
    //     page elsewhere goes there too, and the page comes back.
    m_view->on_state_change = [this](auto const&) {
        auto url = m_view->url();
        if (url.scheme().is_empty() || url == URL::about_blank() || is_shared_page_for(url))
            return;
        m_view->load(this->url());
        if (m_shown_in)
            m_shown_in->navigate(url);
    };

    m_view->load(url());
    return *m_view;
}

WebView::IsPrivate SharedNewTab::is_private() const
{
    return m_window.is_private();
}

void SharedNewTab::show_in(Tab& tab)
{
    auto& view = ensure_view();
    if (m_shown_in != &tab) {
        withdraw();

        auto& own_view = tab.view();
        auto* layout = static_cast<QBoxLayout*>(tab.layout());
        view.setParent(&tab);
        layout->insertWidget(layout->indexOf(&own_view) + 1, &view);
        view.show();
        // NB: The page that takes the other's place takes its focus too. Qt would otherwise move the focus of a page
        //     that it hides on to the next widget that takes it, which is the address field, as the user goes back to
        //     the new tab page.
        if (m_window.focusWidget() == &own_view)
            view.setFocus(Qt::OtherFocusReason);
        own_view.hide();
        view.set_suggestions_over_page(tab.suggestions_are_over_page());
        m_shown_in = &tab;
    }
    m_window.tab_widget().show_view(view);
}

void SharedNewTab::withdraw()
{
    withdraw(true);
}

void SharedNewTab::withdraw(bool restore_own_view)
{
    if (!m_shown_in)
        return;
    auto* tab = m_shown_in.data();
    m_shown_in = nullptr;

    // NB: The tab's own page is shown before the shared one goes, and takes its focus, as when the user opens a site
    //     from the new tab page (see show_in()).
    // NB: A window that isn't active keeps the widget it would focus as it becomes active.
    auto had_focus = m_view && m_window.focusWidget() == m_view;
    if (restore_own_view && tab->is_loaded()) {
        tab->view().show();
        if (had_focus)
            tab->view().setFocus(Qt::OtherFocusReason);
    }

    if (m_view) {
        if (auto* layout = tab->layout())
            layout->removeWidget(m_view);
        m_view->hide();
        m_view->setParent(&m_window);
        m_view->hide();
        m_view->set_suggestions_over_page(false);
    }
}

void SharedNewTab::open(URL::URL const& url, bool in_new_tab)
{
    if (in_new_tab) {
        m_window.new_tab_from_url(url, Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::after_current_tab());
        return;
    }
    if (m_shown_in) {
        m_window.on_tab_navigated_by_user(*m_shown_in);
        m_shown_in->navigate(url);
    }
}

}
