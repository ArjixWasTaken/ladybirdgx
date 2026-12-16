/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/StringView.h>

namespace WebView {

// The repository that this browser is built from. It takes the browser's bug reports and publishes its releases, so
// that what this fork's users report goes to the fork, rather than to Ladybird.
constexpr inline StringView REPOSITORY_URL = "https://github.com/ArjixWasTaken/ladybirdgx"sv;

}
