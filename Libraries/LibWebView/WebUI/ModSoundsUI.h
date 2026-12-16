/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/WebUI.h>

namespace WebView {

// about:mod-sounds, the hidden page that plays the sounds of GX mods. Only the browser's own view of it gets one. See
// GXModSounds.
class ModSoundsUI final : public WebUI {
    WEB_UI(ModSoundsUI);

public:
    virtual ~ModSoundsUI() override;

    void send(StringView name, JsonValue data);

private:
    virtual void register_interfaces() override;
};

}
