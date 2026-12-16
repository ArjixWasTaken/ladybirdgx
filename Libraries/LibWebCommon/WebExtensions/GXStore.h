/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibURL/Origin.h>

namespace Web::WebExtensions {

// Whether the origin is that of the Opera GX store, whose top-level pages get the API that it expects of Opera GX, so
// that it installs GX mods. See LibWeb/WebExtensions/GXStoreAPI.js. The browser process checks the origin of each
// request again, by the origin that it knows the document to have.
inline bool is_gx_store_origin(URL::Origin const& origin)
{
    if (origin.is_opaque())
        return false;
    return origin.scheme() == "https"sv && !origin.port().has_value() && origin.host().serialize() == "store.gx.me"sv;
}

}
