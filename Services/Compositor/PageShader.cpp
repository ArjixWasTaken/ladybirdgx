/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/Find.h>
#include <Compositor/PageShader.h>

#include <core/SkImage.h>
#include <core/SkM44.h>
#include <core/SkSamplingOptions.h>
#include <core/SkShader.h>
#include <core/SkTileMode.h>
#include <effects/SkRuntimeEffect.h>
#include <time.h>

namespace Compositor {

struct PageShaderUniform {
    StringView name;
    SkRuntimeEffect::Uniform::Type type;
};

static constexpr Array page_shader_uniforms {
    PageShaderUniform { "iChunkSize"sv, SkRuntimeEffect::Uniform::Type::kFloat2 },
    PageShaderUniform { "iChunkOffset"sv, SkRuntimeEffect::Uniform::Type::kFloat2 },
    PageShaderUniform { "iContentSize"sv, SkRuntimeEffect::Uniform::Type::kFloat2 },
    PageShaderUniform { "iMouse"sv, SkRuntimeEffect::Uniform::Type::kFloat2 },
    PageShaderUniform { "iFrame"sv, SkRuntimeEffect::Uniform::Type::kFloat },
    PageShaderUniform { "iTick"sv, SkRuntimeEffect::Uniform::Type::kFloat },
    PageShaderUniform { "iDate"sv, SkRuntimeEffect::Uniform::Type::kFloat4 },
    // NB: Newer shaders read where the page shows of iChunk, as x, y, width and height, and the colour behind it.
    PageShaderUniform { "iVisibleRect"sv, SkRuntimeEffect::Uniform::Type::kFloat4 },
    PageShaderUniform { "iRootViewColor"sv, SkRuntimeEffect::Uniform::Type::kFloat4 },
};

static constexpr auto page_child = "iChunk"sv;

static StringView view_of(std::string_view string)
{
    return { string.data(), string.size() };
}

PageShaderCompilation compile_page_shader(StringView source)
{
    auto result = SkRuntimeEffect::MakeForShader(SkString(source.characters_without_null_termination(), source.length()));
    if (!result.effect)
        return { nullptr, ByteString::formatted("It does not compile: {}", StringView { result.errorText.c_str(), result.errorText.size() }) };
    for (auto const& uniform : result.effect->uniforms()) {
        auto name = view_of(uniform.name);
        auto is_known = any_of(page_shader_uniforms, [&](auto const& known) {
            return known.name == name && known.type == uniform.type && uniform.count == 1;
        });
        if (!is_known)
            return { nullptr, ByteString::formatted("It reads the unknown uniform {}", name) };
    }
    for (auto const& child : result.effect->children()) {
        auto name = view_of(child.name);
        if (name != page_child || child.type != SkRuntimeEffect::ChildType::kShader)
            return { nullptr, ByteString::formatted("It reads the unknown child {}", name) };
    }
    return { move(result.effect), {} };
}

bool page_shader_reads_time(SkRuntimeEffect const& effect)
{
    return effect.findUniform("iTick") || effect.findUniform("iDate");
}

// NB: GX gives the date as the year, the month, the day, and the seconds since midnight, in local time.
static SkV4 local_date()
{
    timespec now {};
    clock_gettime(CLOCK_REALTIME, &now);
    tm local {};
    localtime_r(&now.tv_sec, &local);
    auto seconds = (local.tm_hour * 3600) + (local.tm_min * 60) + local.tm_sec + (now.tv_nsec / 1e9);
    return { static_cast<float>(local.tm_year + 1900), static_cast<float>(local.tm_mon + 1), static_cast<float>(local.tm_mday), static_cast<float>(seconds) };
}

sk_sp<SkShader> make_page_shader(SkRuntimeEffect& effect, sk_sp<SkImage> page, RustFFI::PageShaderUniforms const& uniforms)
{
    SkRuntimeEffectBuilder builder(sk_ref_sp(&effect));
    // NB: A shader can read past the edges of the page, as one that shakes it does, which then shows its edges.
    if (effect.findChild("iChunk"))
        builder.child("iChunk") = page->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions { SkFilterMode::kLinear });
    auto set_float2 = [&](char const* name, float x, float y) {
        if (effect.findUniform(name))
            builder.uniform(name) = SkV2 { x, y };
    };
    set_float2("iChunkSize", uniforms.chunk_width, uniforms.chunk_height);
    set_float2("iChunkOffset", uniforms.chunk_offset_x, uniforms.chunk_offset_y);
    set_float2("iContentSize", uniforms.content_width, uniforms.content_height);
    set_float2("iMouse", uniforms.mouse_x, uniforms.mouse_y);
    if (effect.findUniform("iFrame"))
        builder.uniform("iFrame") = uniforms.frame;
    if (effect.findUniform("iTick"))
        builder.uniform("iTick") = uniforms.tick;
    if (effect.findUniform("iDate"))
        builder.uniform("iDate") = local_date();
    // NB: iChunk holds just what the page shows, so it is all visible.
    if (effect.findUniform("iVisibleRect"))
        builder.uniform("iVisibleRect") = SkV4 { 0, 0, uniforms.chunk_width, uniforms.chunk_height };
    if (effect.findUniform("iRootViewColor")) {
        auto const& color = uniforms.root_view_color;
        builder.uniform("iRootViewColor") = SkV4 { color[0], color[1], color[2], color[3] };
    }
    return builder.makeShader();
}

}
