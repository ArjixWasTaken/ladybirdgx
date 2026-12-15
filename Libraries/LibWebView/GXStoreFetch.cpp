/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/EventLoop.h>
#include <LibCore/Timer.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/NetworkError.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebView/Application.h>
#include <LibWebView/GXStoreFetch.h>

namespace WebView {

NonnullRefPtr<GXStoreFetch> GXStoreFetch::start(URL::URL const& url, size_t maximum_size, AK::Duration timeout, OnDone on_done)
{
    auto fetch = adopt_ref(*new GXStoreFetch(maximum_size, move(on_done)));
    fetch->begin(url, timeout);
    return fetch;
}

GXStoreFetch::GXStoreFetch(size_t maximum_size, OnDone on_done)
    : m_maximum_size(maximum_size)
    , m_on_done(move(on_done))
{
}

GXStoreFetch::~GXStoreFetch() = default;

void GXStoreFetch::cancel()
{
    m_on_done = nullptr;
    if (auto request = move(m_request))
        request->stop();
    if (m_timeout)
        m_timeout->stop();
}

void GXStoreFetch::begin(URL::URL const& url, AK::Duration timeout)
{
    auto client = Application::request_server_client(IsPrivate::No);
    if (client.is_error()) {
        finish("The network is not available"_string);
        return;
    }
    auto headers = HTTP::HeaderList::create();
    headers->set({ "User-Agent"sv, Web::default_user_agent });
    // NB: The store learns nothing of the user from the browser's requests for mods.
    m_request = client.value()->start_request("GET"sv, url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!m_request) {
        finish("The download could not start"_string);
        return;
    }

    m_timeout = Core::Timer::create_single_shot(timeout, [weak_this = make_weak_ptr()] {
        if (weak_this && weak_this->m_request)
            weak_this->stop("The download timed out"_string);
    });
    m_timeout->start();

    m_request->set_unbuffered_request_callbacks(
        [weak_this = make_weak_ptr()](NonnullRefPtr<HTTP::HeaderList>, Optional<u32> response_code, Optional<String> const&, Requests::CacheState) {
            if (!weak_this || !weak_this->m_request)
                return;
            if (!response_code.has_value() || *response_code < 200 || *response_code >= 300)
                weak_this->stop(MUST(String::formatted("The store answered with HTTP status {}", response_code.value_or(0))));
        },
        [weak_this = make_weak_ptr()](Requests::ResponseData data) {
            if (weak_this)
                weak_this->receive(data.bytes());
        },
        [weak_this = make_weak_ptr()](Core::ImmutableBytes data) {
            if (weak_this)
                weak_this->receive(data.bytes());
        },
        [weak_this = make_weak_ptr()](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> network_error) {
            if (!weak_this || !weak_this->m_request)
                return;
            // NB: A request cannot be destroyed from inside its own callback.
            Core::deferred_invoke([request = move(weak_this->m_request)] { });
            if (network_error.has_value()) {
                weak_this->finish(MUST(String::formatted("The download failed: {}", Requests::network_error_to_string(*network_error))));
                return;
            }
            weak_this->finish(move(weak_this->m_payload));
        });
}

void GXStoreFetch::receive(ReadonlyBytes data)
{
    if (!m_request)
        return;
    if (data.size() > m_maximum_size - m_payload.size()) {
        stop("The download is too large"_string);
        return;
    }
    if (m_payload.try_append(data).is_error())
        stop("The download is too large"_string);
}

void GXStoreFetch::stop(String error)
{
    if (auto request = move(m_request))
        request->stop();
    finish(move(error));
}

void GXStoreFetch::finish(ErrorOr<ByteBuffer, String> result)
{
    if (m_timeout)
        m_timeout->stop();
    // NB: The callback may start another fetch, or drop this one, so it runs once this one is done.
    if (auto on_done = move(m_on_done))
        Core::deferred_invoke([on_done = move(on_done), result = move(result), protect = NonnullRefPtr { *this }]() mutable { on_done(move(result)); });
}

}
