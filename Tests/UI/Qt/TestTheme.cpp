/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ScopeGuard.h>
#include <LibTest/TestCase.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/Theme.h>

#include <QColor>

namespace {

QColor hsl(int hue, int saturation, int lightness)
{
    return QColor::fromHslF(hue / 360.0f, saturation / 100.0f, lightness / 100.0f);
}

// The theme of the Anime mod of the GX store, whose light mode has no secondary base, which takes the accent.
Ladybird::Theme::ModTheme anime_theme()
{
    return {
        .light = { .accent = hsl(327, 80, 57), .secondary_base = hsl(327, 80, 57) },
        .dark = { .accent = hsl(4, 83, 72), .secondary_base = hsl(20, 27, 32) },
    };
}

float contrast_ratio(QColor const& a, QColor const& b)
{
    auto luminance = [](QColor const& color) {
        auto linear = [](float channel) { return channel <= 0.04045f ? channel / 12.92f : AK::pow((channel + 0.055f) / 1.055f, 2.4f); };
        return (0.2126f * linear(color.redF())) + (0.7152f * linear(color.greenF())) + (0.0722f * linear(color.blueF()));
    };
    auto lighter = max(luminance(a), luminance(b));
    auto darker = min(luminance(a), luminance(b));
    return (lighter + 0.05f) / (darker + 0.05f);
}

bool hue_is_near(QColor const& color, float hue)
{
    auto difference = AK::fabs(color.hslHueF() * 360 - hue);
    return min(difference, 360 - difference) < 4;
}

void restore()
{
    Ladybird::Theme::set_color_theme(WebView::ColorTheme::Neutral);
    Ladybird::Theme::set_interface_theme(WebView::ThemePreference::System);
}

}

TEST_CASE(a_mod_theme_tints_the_chrome_with_its_secondary_base_and_marks_with_its_accent)
{
    ScopeGuard restore_theme = restore;
    Ladybird::Theme::set_interface_theme(WebView::ThemePreference::Dark);
    Ladybird::Theme::set_color_theme(WebView::ColorTheme::Harbor, anime_theme());
    EXPECT(Ladybird::Theme::has_mod_theme());

    auto toolbar = Ladybird::Theme::chrome().toolbar;
    EXPECT(hue_is_near(toolbar, 20));
    EXPECT(toolbar.hslSaturationF() <= 0.22f + 0.01f);

    auto accent = Ladybird::Theme::accent();
    EXPECT(hue_is_near(accent, 4));
    EXPECT(contrast_ratio(accent, toolbar) >= 3.0f);
    EXPECT(contrast_ratio(Ladybird::Theme::accent_fill(), Qt::white) >= 4.5f);

    Ladybird::Theme::set_interface_theme(WebView::ThemePreference::Light);
    EXPECT(hue_is_near(Ladybird::Theme::chrome().toolbar, 327));
    EXPECT(hue_is_near(Ladybird::Theme::accent(), 327));
}

TEST_CASE(a_violet_mod_theme_stays_clear_of_private_windows)
{
    ScopeGuard restore_theme = restore;
    Ladybird::Theme::set_interface_theme(WebView::ThemePreference::Dark);
    auto violet = hsl(265, 90, 40);
    Ladybird::Theme::set_color_theme(WebView::ColorTheme::Neutral, Ladybird::Theme::ModTheme { .light = { violet, violet }, .dark = { violet, violet } });
    EXPECT(Ladybird::Theme::chrome().toolbar.hslSaturationF() <= 0.14f + 0.01f);
}

TEST_CASE(without_the_mod_theme_the_color_theme_comes_back)
{
    ScopeGuard restore_theme = restore;
    Ladybird::Theme::set_interface_theme(WebView::ThemePreference::Dark);
    Ladybird::Theme::set_color_theme(WebView::ColorTheme::Harbor);
    auto harbor_toolbar = Ladybird::Theme::chrome().toolbar;
    auto harbor_accent = Ladybird::Theme::accent();

    Ladybird::Theme::set_color_theme(WebView::ColorTheme::Harbor, anime_theme());
    EXPECT(Ladybird::Theme::chrome().toolbar != harbor_toolbar);

    Ladybird::Theme::set_color_theme(WebView::ColorTheme::Harbor);
    EXPECT(!Ladybird::Theme::has_mod_theme());
    EXPECT_EQ(Ladybird::Theme::chrome().toolbar, harbor_toolbar);
    EXPECT_EQ(Ladybird::Theme::accent(), harbor_accent);
}
