/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/RefCounted.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Weakable.h>
#include <LibCore/Forward.h>
#include <LibRequests/Forward.h>
#include <LibURL/URL.h>

namespace WebView {

// Gets a URL of the Opera GX store from the browser itself, with no cookies and nothing cached, and gives its body if it
// is no longer than the size, or an error. See GXStore.cpp and about:mods.
class GXStoreFetch final
    : public RefCounted<GXStoreFetch>
    , public Weakable<GXStoreFetch> {
public:
    using OnDone = Function<void(ErrorOr<ByteBuffer, String>)>;

    static NonnullRefPtr<GXStoreFetch> start(URL::URL const&, size_t maximum_size, AK::Duration timeout, OnDone);
    ~GXStoreFetch();

    // Stops the fetch, whose callback then never runs.
    void cancel();

private:
    GXStoreFetch(size_t maximum_size, OnDone);

    void begin(URL::URL const&, AK::Duration timeout);
    void receive(ReadonlyBytes);
    void stop(String error);
    void finish(ErrorOr<ByteBuffer, String>);

    size_t m_maximum_size { 0 };
    OnDone m_on_done;
    RefPtr<Requests::Request> m_request;
    RefPtr<Core::Timer> m_timeout;
    ByteBuffer m_payload;
};

}
