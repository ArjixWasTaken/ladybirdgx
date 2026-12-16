/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/StringView.h>
#include <Compositor/CompositorCoreRustFFI.h>

#include <core/SkRefCnt.h>

class SkImage;
class SkRuntimeEffect;
class SkShader;

namespace Compositor {

// The shader of a GX mod, which pages are drawn through. It is SkSL, as Opera GX runs it: it reads the page as the
// child shader iChunk, and may read the uniforms iChunkSize, iChunkOffset, iContentSize and iMouse (float2), and iFrame
// (float), iTick (float), and iDate, iVisibleRect and iRootViewColor (float4). See the core's page_shader.
struct PageShaderCompilation {
    sk_sp<SkRuntimeEffect> effect;
    // Why the shader cannot be used, where it has no effect.
    ByteString error;
};

// NB: The SkSL comes from a mod, and so is checked as any input would be: a shader that does not compile, or that reads
//     anything else than the page and the uniforms above, has no effect.
PageShaderCompilation compile_page_shader(StringView source);

// Whether the shader reads the time, and so draws differently as it passes.
bool page_shader_reads_time(SkRuntimeEffect const&);

// The shader that draws the page through the effect, with the page sampled from the image.
sk_sp<SkShader> make_page_shader(SkRuntimeEffect&, sk_sp<SkImage> page, RustFFI::PageShaderUniforms const&);

}
