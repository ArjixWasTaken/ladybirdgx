/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Compositor/PageShader.h>
#include <LibTest/TestCase.h>

#include <core/SkBitmap.h>
#include <core/SkCanvas.h>
#include <core/SkImage.h>
#include <core/SkPaint.h>
#include <core/SkShader.h>
#include <effects/SkRuntimeEffect.h>

// Draws a page of one colour through the shader, and answers the colour of a pixel of it.
static SkColor draw_page_through(StringView source, SkColor page_color, Compositor::RustFFI::PageShaderUniforms uniforms = {}, int x = 0, int y = 0)
{
    auto compilation = Compositor::compile_page_shader(source);
    VERIFY(compilation.effect);
    SkBitmap page;
    page.allocN32Pixels(4, 4);
    page.eraseColor(page_color);
    page.setImmutable();

    SkBitmap target;
    target.allocN32Pixels(4, 4);
    SkCanvas canvas(target);
    SkPaint paint;
    paint.setShader(Compositor::make_page_shader(*compilation.effect, page.asImage(), uniforms));
    paint.setBlendMode(SkBlendMode::kSrc);
    canvas.drawRect(SkRect::MakeIWH(4, 4), paint);
    return target.getColor(x, y);
}

TEST_CASE(a_page_shader_draws_the_page_through_it)
{
    auto invert = R"(
        uniform shader iChunk;
        half4 main(float2 xy) {
            half4 color = iChunk.eval(xy);
            return half4(1 - color.rgb, 1);
        }
    )"sv;
    EXPECT_EQ(draw_page_through(invert, SK_ColorWHITE), SK_ColorBLACK);
}

// NB: Mods write shaders with the GLSL names of the types as well.
TEST_CASE(a_page_shader_reads_the_uniforms_that_gx_gives)
{
    auto uniforms_to_color = R"(
        uniform shader iChunk;
        uniform float2 iChunkSize;
        uniform float2 iChunkOffset;
        uniform float2 iContentSize;
        uniform float2 iMouse;
        uniform float iFrame;
        vec4 main(vec2 xy) {
            return vec4(iChunkSize.x / 4, iChunkOffset.y / 100, iMouse.x / 10, iFrame / iContentSize.y);
        }
    )"sv;
    Compositor::RustFFI::PageShaderUniforms uniforms {
        .chunk_width = 4,
        .chunk_height = 4,
        .chunk_offset_x = 0,
        .chunk_offset_y = 100,
        .content_width = 4,
        .content_height = 2,
        .mouse_x = 0,
        .mouse_y = 0,
        .frame = 2,
        .tick = 0,
        .root_view_color = {},
    };
    auto color = draw_page_through(uniforms_to_color, SK_ColorWHITE, uniforms);
    EXPECT_EQ(SkColorGetR(color), 255u);
    EXPECT_EQ(SkColorGetG(color), 255u);
    EXPECT_EQ(SkColorGetB(color), 0u);
    EXPECT_EQ(SkColorGetA(color), 255u);
}

// NB: As LoFi Chill's does, a newer shader reads where the page shows of iChunk, and blends it over the colour behind it.
TEST_CASE(a_page_shader_reads_the_visible_rect_and_the_color_behind_the_page)
{
    auto blend_over_root = R"(
        uniform shader iChunk;
        uniform float4 iVisibleRect;
        uniform float4 iRootViewColor;
        half4 main(float2 xy) {
            half4 pixel = iChunk.eval(xy + iVisibleRect.xy);
            if (iVisibleRect.zw != float2(4, 4))
                return half4(0, 0, 1, 1);
            return half4(mix(iRootViewColor.rgb, pixel.rgb, pixel.a), 1);
        }
    )"sv;
    Compositor::RustFFI::PageShaderUniforms uniforms {};
    uniforms.chunk_width = 4;
    uniforms.chunk_height = 4;
    uniforms.root_view_color[0] = 1;
    uniforms.root_view_color[3] = 1;
    EXPECT_EQ(draw_page_through(blend_over_root, SK_ColorTRANSPARENT, uniforms), SK_ColorRED);
    EXPECT_EQ(draw_page_through(blend_over_root, SK_ColorGREEN, uniforms), SK_ColorGREEN);
}

TEST_CASE(a_page_shader_that_reads_the_time_is_known_to)
{
    auto clock = Compositor::compile_page_shader(R"(
        uniform shader iChunk;
        uniform float iTick;
        uniform float4 iDate;
        half4 main(float2 xy) { return half4(fract(iTick), iDate.y / 12, iDate.w / 86400, 1); }
    )"sv);
    VERIFY(clock.effect);
    EXPECT(Compositor::page_shader_reads_time(*clock.effect));
    auto still = Compositor::compile_page_shader("uniform shader iChunk; half4 main(float2 xy) { return iChunk.eval(xy); }"sv);
    VERIFY(still.effect);
    EXPECT(!Compositor::page_shader_reads_time(*still.effect));
}

TEST_CASE(a_page_shader_that_does_not_compile_is_refused)
{
    auto compilation = Compositor::compile_page_shader("half4 main(float2 xy) { return nonsense; }"sv);
    EXPECT(!compilation.effect);
    EXPECT(compilation.error.starts_with("It does not compile"sv));
}

TEST_CASE(a_page_shader_that_reads_more_than_the_page_is_refused)
{
    auto other_uniform = Compositor::compile_page_shader(R"(
        uniform shader iChunk;
        uniform float4x4 secret;
        half4 main(float2 xy) { return iChunk.eval(xy) * secret[0][0]; }
    )"sv);
    EXPECT(!other_uniform.effect);
    EXPECT_EQ(other_uniform.error, "It reads the unknown uniform secret"sv);

    auto other_child = Compositor::compile_page_shader(R"(
        uniform shader iChunk;
        uniform shader other;
        half4 main(float2 xy) { return iChunk.eval(xy) + other.eval(xy); }
    )"sv);
    EXPECT(!other_child.effect);
    EXPECT_EQ(other_child.error, "It reads the unknown child other"sv);

    auto wrong_type = Compositor::compile_page_shader(R"(
        uniform shader iChunk;
        uniform float2 iFrame;
        half4 main(float2 xy) { return iChunk.eval(xy + iFrame); }
    )"sv);
    EXPECT(!wrong_type.effect);
}
