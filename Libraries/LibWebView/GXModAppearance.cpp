/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/JsonObject.h>
#include <AK/NeverDestroyed.h>
#include <LibCore/EventLoop.h>
#include <LibThreading/ThreadPool.h>
#include <LibWebView/GXModAppearance.h>

namespace WebView::GXModAppearance {

namespace {

struct Hsl {
    float hue { 0 };
    float saturation { 0 };
    float lightness { 0 };

    Gfx::Color color() const { return Gfx::Color::from_hsl(hue, saturation, lightness); }

    Hsl with_lightness(float lightness) const { return { hue, saturation, clamp(lightness, 0.0f, 1.0f) }; }
};

Optional<Hsl> hsl_of(JsonValue const& value)
{
    if (!value.is_object())
        return {};
    auto const& object = value.as_object();
    auto hue = object.get_double_with_precision_loss("h"sv);
    auto saturation = object.get_double_with_precision_loss("s"sv);
    auto lightness = object.get_double_with_precision_loss("l"sv);
    if (!hue.has_value() || !saturation.has_value() || !lightness.has_value())
        return {};
    return Hsl {
        static_cast<float>(fmod(fmod(*hue, 360.0) + 360.0, 360.0)),
        clamp(static_cast<float>(*saturation / 100.0), 0.0f, 1.0f),
        clamp(static_cast<float>(*lightness / 100.0), 0.0f, 1.0f),
    };
}

// The color with its lightness moved, darker or lighter, until it has the contrast with the other color, or as far as
// it goes.
Hsl with_contrast(Hsl color, Gfx::Color against, double ratio, bool darker)
{
    for (int step = 0; step < 100 && color.color().contrast_ratio(against) < ratio; ++step)
        color = color.with_lightness(color.lightness + (darker ? -0.01f : 0.01f));
    return color;
}

String hex(Hsl color)
{
    auto rgb = color.color();
    return MUST(String::formatted("#{:02x}{:02x}{:02x}", rgb.red(), rgb.green(), rgb.blue()));
}

String translucent(Hsl color, float alpha)
{
    auto rgb = color.color();
    return MUST(String::formatted("rgba({}, {}, {}, {})", rgb.red(), rgb.green(), rgb.blue(), alpha));
}

// NB: These are the page colors of ladybird.css, which the colors of a theme must stand out on.
constexpr Gfx::Color light_page { 0xff, 0xff, 0xff };
constexpr Gfx::Color dark_page { 0x1c, 0x1c, 0x1e };

JsonObject page_colors(Hsl accent, bool dark)
{
    auto page = dark ? dark_page : light_page;
    // NB: The accent marks focus, selection and switches that are on, which need 3:1 against the page. The primary
    //     action and a link are text, or carry white text, which need 4.5:1.
    auto marker = with_contrast(accent, page, 3.0, !dark);
    auto primary = with_contrast(accent, Gfx::Color::White, 4.5, true);
    auto link = with_contrast(accent, page, 4.5, !dark);

    JsonObject colors;
    colors.set("--accent"sv, hex(marker));
    colors.set("--brand"sv, hex(marker));
    colors.set("--choice"sv, hex(marker));
    colors.set("--choice-fill"sv, translucent(marker, 0.16f));
    colors.set("--primary"sv, hex(primary));
    colors.set("--primary-hover"sv, hex(primary.with_lightness(primary.lightness - 0.06f)));
    colors.set("--primary-pressed"sv, hex(primary.with_lightness(primary.lightness - 0.12f)));
    colors.set("--link"sv, hex(link));
    colors.set("--focus-edge"sv, dark ? translucent(marker, 0.75f) : hex(marker));
    colors.set("--focus-ring"sv, translucent(marker, 0.16f));
    return colors;
}

// The files of wallpapers that were read, by their keys, and the callbacks that wait for those being read.
struct WallpaperFiles {
    HashMap<String, ByteBuffer> files;
    u64 size { 0 };
    HashMap<String, Vector<OnWallpaperFile>> waiting;
    // NB: A read that the wallpaper changed under is not kept.
    u64 generation { 0 };
};

WallpaperFiles& wallpaper_files()
{
    static NeverDestroyed<WallpaperFiles> files;
    return *files;
}

// NB: A wallpaper has a video and a poster for each appearance, which are kept while it stays.
constexpr size_t maximum_kept_files = 4;
constexpr u64 maximum_kept_size = 128 * MiB;

}

Optional<Gfx::Color> color_of_hsl(JsonValue const& value)
{
    auto hsl = hsl_of(value);
    if (!hsl.has_value())
        return {};
    return hsl->color();
}

JsonValue page_theme(JsonValue const& theme)
{
    if (!theme.is_object())
        return JsonObject {};
    auto const& object = theme.as_object();
    auto accent_of = [&](StringView mode) -> Optional<Hsl> {
        auto colors = object.get(mode);
        if (!colors.has_value() || !colors->is_object())
            return {};
        auto accent = colors->as_object().get("accent"sv);
        return accent.has_value() ? hsl_of(*accent) : Optional<Hsl> {};
    };
    auto dark = accent_of("dark"sv);
    auto light = accent_of("light"sv);
    if (!dark.has_value() || !light.has_value())
        return JsonObject {};

    JsonObject message;
    message.set("modName"sv, object.get_string("modName"sv).value_or({}));
    message.set("light"sv, page_colors(*light, false));
    message.set("dark"sv, page_colors(*dark, true));
    return message;
}

void read_wallpaper_file(ExtensionRegistry::GxWallpaperFile const& file, OnWallpaperFile on_file)
{
    auto& files = wallpaper_files();
    if (auto kept = files.files.get(file.key); kept.has_value()) {
        // NB: A copy, so that the kept bytes stay for the next page.
        auto bytes = ByteBuffer::copy(*kept);
        on_file(bytes.is_error() ? Optional<ByteBuffer> {} : bytes.release_value());
        return;
    }
    auto& waiting = files.waiting.ensure(file.key);
    waiting.append(move(on_file));
    if (waiting.size() > 1)
        return;

    Threading::ThreadPool::the().submit([file, generation = files.generation, event_loop = Core::EventLoop::current_weak()] mutable {
        auto read = ExtensionRegistry::read_package_files(file.package, { file.path }, maximum_wallpaper_file_size);
        Optional<ByteBuffer> bytes = read.is_empty() ? Optional<ByteBuffer> {} : move(read.first());
        event_loop->deferred_invoke([key = file.key, generation, bytes = move(bytes)] mutable {
            auto& files = wallpaper_files();
            auto callbacks = files.waiting.take(key).value_or({});
            if (bytes.has_value() && generation == files.generation) {
                if (files.files.size() >= maximum_kept_files || files.size + bytes->size() > maximum_kept_size) {
                    files.files.clear();
                    files.size = 0;
                }
                if (auto copy = ByteBuffer::copy(*bytes); !copy.is_error()) {
                    files.size += bytes->size();
                    files.files.set(key, copy.release_value());
                }
            }
            for (size_t index = 0; index < callbacks.size(); ++index) {
                if (!bytes.has_value()) {
                    callbacks[index]({});
                    continue;
                }
                // NB: The last one takes the bytes, the others a copy.
                if (index + 1 == callbacks.size()) {
                    callbacks[index](move(bytes));
                    break;
                }
                auto copy = ByteBuffer::copy(*bytes);
                callbacks[index](copy.is_error() ? Optional<ByteBuffer> {} : copy.release_value());
            }
        });
    });
}

void forget_wallpaper_files()
{
    auto& files = wallpaper_files();
    files.files.clear();
    files.size = 0;
    ++files.generation;
}

}
