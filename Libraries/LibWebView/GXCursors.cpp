/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <LibCore/EventLoop.h>
#include <LibGfx/Bitmap.h>
#include <LibIPC/Decoder.h>
#include <LibIPC/Encoder.h>
#include <LibImageDecoderClient/Client.h>
#include <LibThreading/ThreadPool.h>
#include <LibWebView/GXCursors.h>
#include <LibWebView/ImageDecoderManager.h>
#include <RustFFI.h>

namespace WebView {

// NB: A cursor pack has some fifty files of a few KiB each.
static constexpr u64 maximum_cursor_file_size = 1 * MiB;
static constexpr u64 maximum_cursor_files_size = 16 * MiB;

namespace {

// A cursor as its file gives it, with each image an icon file of its own that is yet to be decoded.
struct ParsedImage {
    ByteBuffer ico;
    Gfx::IntPoint hotspot;
};

struct ParsedCursor {
    Vector<Vector<ParsedImage>> frames;
    Vector<GxCursorStep> steps;
};

// The cursor in the bytes of a .cur or .ani file, or nothing if it is not one.
Optional<ParsedCursor> parse_cursor(ReadonlyBytes bytes)
{
    ParsedCursor parsed;
    auto on_image = [](void* context, size_t frame, u32, u32, u16 hotspot_x, u16 hotspot_y, FFI::FfiBytes ico) {
        auto& parsed = *static_cast<ParsedCursor*>(context);
        while (parsed.frames.size() <= frame)
            parsed.frames.append({});
        parsed.frames[frame].append({ .ico = MUST(ByteBuffer::copy(ico.data, ico.length)), .hotspot = { hotspot_x, hotspot_y } });
    };
    auto on_step = [](void* context, size_t frame, u32 duration_ms) {
        static_cast<ParsedCursor*>(context)->steps.append({ .frame = static_cast<u32>(frame), .duration_ms = duration_ms });
    };
    if (!FFI::web_extensions_gx_cursor_parse({ bytes.data(), bytes.size() }, &parsed, on_image, on_step))
        return {};
    return parsed;
}

// The decoding of the images of the cursors of a set, which the browser does in an ImageDecoder of its own, never in
// its own process, as with the other images of its own that it shows.
class CursorDecoding final : public RefCounted<CursorDecoding> {
public:
    CursorDecoding(Vector<Array<String, 2>> items, HashMap<String, ParsedCursor> parsed, Function<void(Vector<GxCursor>)> on_load)
        : m_items(move(items))
        , m_parsed(move(parsed))
        , m_on_load(move(on_load))
    {
    }

    void start()
    {
        for (auto& [path, cursor] : m_parsed) {
            auto& frames = m_decoded.ensure(path);
            frames.resize(cursor.frames.size());
            for (size_t frame = 0; frame < cursor.frames.size(); ++frame)
                frames[frame].resize(cursor.frames[frame].size());
        }
        size_t images = 0;
        for (auto const& [path, cursor] : m_parsed) {
            for (auto const& frame : cursor.frames)
                images += frame.size();
        }
        if (images == 0) {
            finish();
            return;
        }

        auto handle = ImageDecoderManager::the().connect_browser_client();
        auto transport = handle.is_error() ? ErrorOr<NonnullOwnPtr<IPC::Transport>> { handle.release_error() } : handle.value().create_transport();
        if (transport.is_error()) {
            warnln("Could not decode the cursors of a GX mod: {}", transport.error());
            if (!handle.is_error())
                ImageDecoderManager::the().process_did_release_decoder(ImageDecoderManager::browser_client_id);
            finish();
            return;
        }
        m_decoder = make_ref_counted<ImageDecoderClient::Client>(transport.release_value());
        m_decoder->on_death = [self = NonnullRefPtr { *this }] {
            // NB: A decoder that died answers no more, so the images it was decoding are left out.
            self->m_pending = 0;
            self->finish();
        };

        m_pending = images;
        for (auto& [path, cursor] : m_parsed) {
            for (size_t frame = 0; frame < cursor.frames.size(); ++frame) {
                for (size_t index = 0; index < cursor.frames[frame].size(); ++index) {
                    auto const& image = cursor.frames[frame][index];
                    auto on_resolved = [self = NonnullRefPtr { *this }, path, frame, index, hotspot = image.hotspot](ImageDecoderClient::DecodedImage& decoded) -> ErrorOr<void> {
                        if (!decoded.frames.is_empty()) {
                            if (auto shareable = decoded.frames.first().bitmap->to_bitmap_backed_by_anonymous_buffer(); !shareable.is_error())
                                self->m_decoded.get(path)->at(frame)[index] = GxCursorImage { .bitmap = Gfx::ShareableBitmap { shareable.release_value(), Gfx::ShareableBitmap::ConstructWithKnownGoodBitmap }, .hotspot = hotspot };
                        }
                        self->image_done();
                        return {};
                    };
                    auto on_rejected = [self = NonnullRefPtr { *this }](Error&) { self->image_done(); };
                    (void)m_decoder->decode_image(image.ico, move(on_resolved), move(on_rejected), {}, "image/x-icon"sv);
                }
            }
        }
    }

private:
    void image_done()
    {
        if (m_pending > 0 && --m_pending == 0)
            finish();
    }

    void finish()
    {
        if (m_finished)
            return;
        m_finished = true;
        if (m_decoder) {
            m_decoder->on_death = nullptr;
            // NB: This may run in a callback of the decoder's connection, which must outlive it.
            Core::deferred_invoke([decoder = move(m_decoder)] { });
            ImageDecoderManager::the().process_did_release_decoder(ImageDecoderManager::browser_client_id);
        }

        // NB: A cursor with a frame of which no image could be decoded is left out, as a step would show nothing.
        Vector<GxCursor> cursors;
        for (auto const& item : m_items) {
            auto cursor = m_parsed.get(item[1]);
            auto decoded = m_decoded.get(item[1]);
            if (!cursor.has_value() || !decoded.has_value())
                continue;
            Vector<Vector<GxCursorImage>> frames;
            bool usable = true;
            for (auto const& images : *decoded) {
                Vector<GxCursorImage> frame;
                for (auto const& image : images) {
                    if (image.has_value())
                        frame.append(*image);
                }
                usable &= !frame.is_empty();
                frames.append(move(frame));
            }
            if (usable && !frames.is_empty())
                cursors.append({ .kind = item[0], .frames = move(frames), .steps = cursor->steps });
        }
        auto on_load = move(m_on_load);
        on_load(move(cursors));
    }

    Vector<Array<String, 2>> m_items;
    HashMap<String, ParsedCursor> m_parsed;
    HashMap<String, Vector<Vector<Optional<GxCursorImage>>>> m_decoded;
    Function<void(Vector<GxCursor>)> m_on_load;
    RefPtr<ImageDecoderClient::Client> m_decoder;
    size_t m_pending { 0 };
    bool m_finished { false };
};

}

void load_gx_cursors(ExtensionRegistry::GxCursorFiles files, Function<void(Vector<GxCursor>)> on_load)
{
    Threading::ThreadPool::the().submit([files = move(files), on_load = move(on_load), event_loop = Core::EventLoop::current_weak()] mutable {
        // NB: A pack often gives one file for several cursor types, which is read and parsed once.
        Vector<String> paths;
        for (auto const& item : files.items) {
            if (!paths.contains_slow(item[1]))
                paths.append(item[1]);
        }
        auto contents = ExtensionRegistry::read_package_files(files.package, paths, maximum_cursor_file_size);

        HashMap<String, ParsedCursor> parsed;
        u64 total_size = 0;
        for (size_t index = 0; index < paths.size(); ++index) {
            auto const& bytes = contents[index];
            if (!bytes.has_value() || bytes->size() > maximum_cursor_file_size || total_size + bytes->size() > maximum_cursor_files_size)
                continue;
            total_size += bytes->size();
            if (auto cursor = parse_cursor(bytes->bytes()); cursor.has_value())
                parsed.set(paths[index], cursor.release_value());
            else
                dbgln("The cursor {} of the GX mod {} is not a cursor that the browser can read", paths[index], files.mod_id);
        }

        event_loop->deferred_invoke([items = move(files.items), parsed = move(parsed), on_load = move(on_load)] mutable {
            make_ref_counted<CursorDecoding>(move(items), move(parsed), move(on_load))->start();
        });
    });
}

}

namespace IPC {

template<>
ErrorOr<void> encode(Encoder& encoder, WebView::GxCursorImage const& image)
{
    TRY(encoder.encode(image.bitmap));
    TRY(encoder.encode(image.hotspot));
    return {};
}

template<>
ErrorOr<WebView::GxCursorImage> decode(Decoder& decoder)
{
    auto bitmap = TRY(decoder.decode<Gfx::ShareableBitmap>());
    auto hotspot = TRY(decoder.decode<Gfx::IntPoint>());
    return WebView::GxCursorImage { .bitmap = move(bitmap), .hotspot = hotspot };
}

template<>
ErrorOr<void> encode(Encoder& encoder, WebView::GxCursorStep const& step)
{
    TRY(encoder.encode(step.frame));
    TRY(encoder.encode(step.duration_ms));
    return {};
}

template<>
ErrorOr<WebView::GxCursorStep> decode(Decoder& decoder)
{
    auto frame = TRY(decoder.decode<u32>());
    auto duration_ms = TRY(decoder.decode<u32>());
    return WebView::GxCursorStep { .frame = frame, .duration_ms = duration_ms };
}

template<>
ErrorOr<void> encode(Encoder& encoder, WebView::GxCursor const& cursor)
{
    TRY(encoder.encode(cursor.kind));
    TRY(encoder.encode(cursor.frames));
    TRY(encoder.encode(cursor.steps));
    return {};
}

template<>
ErrorOr<WebView::GxCursor> decode(Decoder& decoder)
{
    auto kind = TRY(decoder.decode<String>());
    auto frames = TRY(decoder.decode<Vector<Vector<WebView::GxCursorImage>>>());
    auto steps = TRY(decoder.decode<Vector<WebView::GxCursorStep>>());
    // NB: A step of a frame that the cursor does not have would show nothing.
    for (auto const& step : steps) {
        if (step.frame >= frames.size())
            return Error::from_string_literal("IPC: A step of a GX cursor shows a frame that it does not have");
    }
    if (frames.is_empty() || steps.is_empty())
        return Error::from_string_literal("IPC: A GX cursor has no frame");
    return WebView::GxCursor { .kind = move(kind), .frames = move(frames), .steps = move(steps) };
}

}
