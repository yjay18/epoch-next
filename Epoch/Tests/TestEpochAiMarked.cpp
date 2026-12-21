/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "../../Tests/LibWebView/HeadlessTest.h"
#include "PageTest.h"
#include <AK/Array.h>
#include <AK/Base64.h>
#include <AK/ByteBuffer.h>
#include <AK/HashMap.h>
#include <AK/LexicalPath.h>
#include <AK/MemoryStream.h>
#include <AK/ScopeGuard.h>
#include <AK/StringBuilder.h>
#include <Epoch/Epoch.h>
#include <LibCore/Environment.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Socket.h>
#include <LibCore/TCPServer.h>
#include <LibGfx/Bitmap.h>
#include <LibGfx/ImageFormats/JPEGWriter.h>
#include <LibGfx/ImageFormats/PNGWriter.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWebView/Application.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Settings.h>
#include <LibWebView/Utilities.h>

namespace {

static u32 png_crc32(ReadonlyBytes data)
{
    u32 c = 0xffff'ffffu;
    for (u8 b : data) {
        c ^= b;
        for (int k = 0; k < 8; ++k)
            c = (c & 1u) ? (0xedb8'8320u ^ (c >> 1)) : (c >> 1);
    }
    return c ^ 0xffff'ffffu;
}

static void append_u32_be(ByteBuffer& out, u32 v)
{
    u8 bytes[4] {
        static_cast<u8>((v >> 24) & 0xff),
        static_cast<u8>((v >> 16) & 0xff),
        static_cast<u8>((v >> 8) & 0xff),
        static_cast<u8>(v & 0xff),
    };
    out.append(bytes, 4);
}

static void append_u32_le(ByteBuffer& out, u32 v)
{
    u8 bytes[4] {
        static_cast<u8>(v & 0xff),
        static_cast<u8>((v >> 8) & 0xff),
        static_cast<u8>((v >> 16) & 0xff),
        static_cast<u8>((v >> 24) & 0xff),
    };
    out.append(bytes, 4);
}

static void append_png_chunk(ByteBuffer& out, StringView kind, ReadonlyBytes payload)
{
    VERIFY(kind.length() == 4);
    append_u32_be(out, static_cast<u32>(payload.size()));
    auto type_start = out.size();
    out.append(kind.bytes());
    out.append(payload);
    auto crc = png_crc32(out.bytes().slice(type_start));
    append_u32_be(out, crc);
}

static ByteBuffer zlib_stored_block(ReadonlyBytes payload)
{
    VERIFY(payload.size() <= 65535);
    ByteBuffer out;
    out.append(0x78);
    out.append(0x01);
    out.append(0x01);
    auto len = static_cast<u16>(payload.size());
    auto nlen = static_cast<u16>(~len);
    out.append(static_cast<u8>(len & 0xff));
    out.append(static_cast<u8>(len >> 8));
    out.append(static_cast<u8>(nlen & 0xff));
    out.append(static_cast<u8>(nlen >> 8));
    out.append(payload);

    u32 s1 = 1;
    u32 s2 = 0;
    for (u8 b : payload) {
        s1 = (s1 + b) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    append_u32_be(out, (s2 << 16) | s1);
    return out;
}

static ByteBuffer make_png_text_chunk(StringView kind, StringView keyword, StringView value, bool compressed)
{
    ByteBuffer payload;
    payload.append(keyword.bytes());
    payload.append(0);
    if (kind == "tEXt"sv) {
        payload.append(value.bytes());
    } else if (kind == "zTXt"sv) {
        payload.append(0);
        auto compressed_bytes = zlib_stored_block(value.bytes());
        payload.append(compressed_bytes);
    } else if (kind == "iTXt"sv) {
        payload.append(compressed ? 1 : 0);
        payload.append(0);
        payload.append(0);
        payload.append(0);
        if (compressed) {
            auto compressed_bytes = zlib_stored_block(value.bytes());
            payload.append(compressed_bytes);
        } else {
            payload.append(value.bytes());
        }
    } else {
        VERIFY_NOT_REACHED();
    }

    ByteBuffer chunk;
    append_png_chunk(chunk, kind, payload);
    return chunk;
}

static ByteBuffer base_png_bytes()
{
    auto bitmap = MUST(Gfx::Bitmap::create(Gfx::BitmapFormat::RGBA8888, { 1, 1 }));
    bitmap->set_pixel(0, 0, Color::Red);
    return MUST(Gfx::PNGWriter::encode(*bitmap));
}

static ByteBuffer make_png_with_chunks(ReadonlySpan<ByteBuffer> extra_chunks)
{
    auto base = base_png_bytes();
    VERIFY(base.size() >= 12);
    VERIFY(StringView { base.bytes().slice(base.size() - 8, 4) } == "IEND"sv);

    ByteBuffer out;
    out.append(base.bytes().slice(0, base.size() - 12));
    for (auto const& chunk : extra_chunks)
        out.append(chunk);
    out.append(base.bytes().slice(base.size() - 12));
    return out;
}

static ByteBuffer make_tail_512k_marked_png()
{
    ByteBuffer pad_payload;
    pad_payload.append("pad\0"sv.bytes());
    auto fill_start = pad_payload.size();
    MUST(pad_payload.try_resize(fill_start + 520uz * 1024uz));
    pad_payload.bytes().slice(fill_start).fill('a');

    ByteBuffer pad_chunk;
    append_png_chunk(pad_chunk, "tEXt"sv, pad_payload);
    auto marker_chunk = make_png_text_chunk("tEXt"sv, "parameters"sv, "cat\nSteps: 20, Sampler: Euler a"sv, false);

    Array<ByteBuffer, 2> chunks { move(pad_chunk), move(marker_chunk) };
    return make_png_with_chunks(chunks);
}

static ByteBuffer make_jpeg_novelai()
{
    auto bitmap = MUST(Gfx::Bitmap::create(Gfx::BitmapFormat::BGRx8888, { 1, 1 }));
    bitmap->set_pixel(0, 0, Color::Blue);
    AllocatingMemoryStream stream;
    MUST(Gfx::JPEGWriter::encode(stream, *bitmap));
    auto jpeg = MUST(stream.read_until_eof());
    VERIFY(jpeg.size() >= 2 && jpeg[0] == 0xff && jpeg[1] == 0xd8);

    // Little-endian TIFF with IFD0 tag 0x0131 (Software) = "NovelAI\0" at offset 26.
    static constexpr u8 exif_payload[] {
        'E', 'x', 'i', 'f', 0, 0,
        'I', 'I', 42, 0, 8, 0, 0, 0,
        1, 0,
        0x31, 0x01, 0x02, 0x00, 8, 0, 0, 0, 26, 0, 0, 0,
        0, 0, 0, 0,
        'N', 'o', 'v', 'e', 'l', 'A', 'I', 0,
    };
    ByteBuffer out;
    out.append(jpeg.bytes().slice(0, 2));
    out.append(0xff);
    out.append(0xe1);
    u16 seg_len = static_cast<u16>(2 + sizeof(exif_payload));
    out.append(static_cast<u8>((seg_len >> 8) & 0xff));
    out.append(static_cast<u8>(seg_len & 0xff));
    out.append(exif_payload, sizeof(exif_payload));
    out.append(jpeg.bytes().slice(2));
    return out;
}

static ByteBuffer make_webp_novelai()
{
    // Valid 1x1 VP8L chunk (from Tests/LibGfx/test-inputs/webp/semi-transparent-pixel.webp).
    static constexpr u8 vp8l_chunk[] {
        'V', 'P', '8', 'L', 0x11, 0x00, 0x00, 0x00,
        0x2f, 0x00, 0x00, 0x00, 0x10, 0x07, 0xd0, 0xff,
        0xfe, 0xf7, 0xbf, 0x80, 0x81, 0x88, 0xe8, 0x7f, 0x00,
        0x00,
    };
    static constexpr auto xmp_body = "<x:xmpmeta><xmp:CreatorTool>NovelAI</xmp:CreatorTool></x:xmpmeta>"sv;

    ByteBuffer body;
    body.append("WEBP"sv.bytes());
    // VP8X: Alpha (0x10) | XMP (0x04) = 0x14; canvas 1x1 (0, 0, 0).
    static constexpr u8 vp8x_chunk[] {
        'V', 'P', '8', 'X', 0x0a, 0x00, 0x00, 0x00,
        0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    body.append(vp8x_chunk, sizeof(vp8x_chunk));
    body.append(vp8l_chunk, sizeof(vp8l_chunk));
    body.append("XMP "sv.bytes());
    append_u32_le(body, static_cast<u32>(xmp_body.length()));
    body.append(xmp_body.bytes());
    if (xmp_body.length() & 1)
        body.append(0);

    ByteBuffer out;
    out.append("RIFF"sv.bytes());
    append_u32_le(out, static_cast<u32>(body.size()));
    out.append(body);
    return out;
}

struct RouteResponse {
    ByteString content_type;
    ByteBuffer body;
};

class LoopbackServer {
public:
    explicit LoopbackServer(Function<RouteResponse(StringView target)> handler)
        : m_handler(move(handler))
        , m_server(MUST(Core::TCPServer::try_create()))
    {
        MUST(m_server->listen({ 127, 0, 0, 1 }, 0));
        m_server->on_ready_to_accept = [this] {
            auto socket = MUST(m_server->accept());
            auto* client = socket.ptr();
            client->on_ready_to_read = [this, client, request = ByteBuffer {}]() mutable {
                u8 buffer[8192];
                auto part = client->read_some(buffer);
                if (part.is_error() || part.value().is_empty() || request.size() > 65536) {
                    client->close();
                    return;
                }
                request.append(part.value());
                auto text = StringView { request.bytes() };
                if (!text.contains("\r\n\r\n"sv))
                    return;

                auto words = text.split_view(' ');
                StringView target = words.size() > 1 ? words[1] : "/"sv;
                auto query_pos = target.find('?');
                auto path = query_pos.has_value() ? target.substring_view(0, *query_pos) : target;
                m_hits.ensure(ByteString { path }) += 1;

                auto route = m_handler(target);
                auto headers = ByteString::formatted(
                    "HTTP/1.1 200 OK\r\nContent-Type: {}\r\nCache-Control: no-store\r\nContent-Length: {}\r\nConnection: close\r\n\r\n",
                    route.content_type, route.body.size());
                (void)client->set_blocking(true);
                (void)client->write_until_depleted(headers.bytes());
                (void)client->write_until_depleted(route.body.bytes());
                client->close();
            };
            m_sockets.append(move(socket));
        };
    }

    u16 port() const { return m_server->local_port().value(); }

    String url(StringView target) const
    {
        return MUST(String::formatted("http://127.0.0.1:{}{}", port(), target));
    }

    size_t hits(StringView path) const
    {
        return m_hits.get(ByteString { path }).value_or(0);
    }

private:
    Function<RouteResponse(StringView)> m_handler;
    NonnullRefPtr<Core::TCPServer> m_server;
    Vector<NonnullOwnPtr<Core::TCPSocket>> m_sockets;
    HashMap<ByteString, size_t> m_hits;
};

static RouteResponse html_response(ByteString body)
{
    return {
        .content_type = "text/html; charset=utf-8",
        .body = MUST(ByteBuffer::copy(body.bytes())),
    };
}

}

TEST_CASE(ai_marked_search_images_tags_platforms_and_tamper_resistance)
{
    Test::HeadlessTestEnvironment environment { "TestEpochAiMarked"sv };
    for (auto key : { "XDG_DATA_HOME"sv, "XDG_CONFIG_HOME"sv, "XDG_CACHE_HOME"sv, "XDG_STATE_HOME"sv, "XDG_RUNTIME_DIR"sv })
        TRY_OR_FAIL(Core::Environment::set(key, environment.directory(), Core::Environment::Overwrite::Yes));
    auto app = TRY_OR_FAIL(environment.create_application(Array { "--temporary-profile"sv }));

    auto& settings = WebView::Application::settings();
    settings.set_background_networking_enabled(false);
    settings.set_filter_list_updates_enabled(false);
    settings.set_content_blocker_enabled(true);
    settings.set_content_blocker_hide_ai_marked_content(true);

    ScopeGuard clear_hosts = [] { Epoch::clear_ai_marked_test_hosts(); };

    // Prebuild all test raster image buffers.
    ByteBuffer sd_png;
    {
        Array<ByteBuffer, 1> chunks { make_png_text_chunk("tEXt"sv, "parameters"sv, "cat\nSteps: 20, Sampler: Euler a, CFG scale: 7"sv, false) };
        sd_png = make_png_with_chunks(chunks);
    }
    ByteBuffer comfy_png;
    {
        Array<ByteBuffer, 1> chunks { make_png_text_chunk("zTXt"sv, "workflow"sv, "{\"nodes\":[{\"class_type\":\"CLIPTextEncode\"}]}"sv, true) };
        comfy_png = make_png_with_chunks(chunks);
    }
    ByteBuffer novelai_png;
    {
        Array<ByteBuffer, 1> chunks { make_png_text_chunk("iTXt"sv, "Software"sv, "NovelAI"sv, false) };
        novelai_png = make_png_with_chunks(chunks);
    }
    ByteBuffer xmp_png;
    {
        Array<ByteBuffer, 1> chunks { make_png_text_chunk("tEXt"sv, "XML:com.adobe.xmp"sv, "<x>compositeWithTrainedAlgorithmicMedia</x>"sv, false) };
        xmp_png = make_png_with_chunks(chunks);
    }
    ByteBuffer invoke_png;
    {
        Array<ByteBuffer, 1> chunks { make_png_text_chunk("tEXt"sv, "invokeai_metadata"sv, "{\"model\":\"sdxl\"}"sv, false) };
        invoke_png = make_png_with_chunks(chunks);
    }
    auto clean_png = base_png_bytes();
    auto tail_png = make_tail_512k_marked_png();
    auto novelai_jpg = make_jpeg_novelai();
    auto novelai_webp = make_webp_novelai();

    auto data_xmp_png = xmp_png;
    auto data_xmp_b64 = MUST(AK::encode_base64(data_xmp_png));
    auto bing_user_b64 = MUST(AK::encode_base64url("https://user-marked.example/gallery"sv.bytes(), AK::OmitPadding::Yes));

    LoopbackServer server([&](StringView target) -> RouteResponse {
        auto q_pos = target.find('?');
        auto path = q_pos.has_value() ? target.substring_view(0, *q_pos) : target;

        if (path == "/img/sd.png"sv || path == "/img/small-sd.png"sv || path == "/img/off-check.png"sv || path == "/img/tamper-sd.png"sv)
            return { "image/png", MUST(ByteBuffer::copy(sd_png)) };
        if (path == "/img/comfy.png"sv)
            return { "image/png", MUST(ByteBuffer::copy(comfy_png)) };
        if (path == "/img/novelai.png"sv)
            return { "image/png", MUST(ByteBuffer::copy(novelai_png)) };
        if (path == "/img/xmp.png"sv)
            return { "image/png", MUST(ByteBuffer::copy(xmp_png)) };
        if (path == "/img/invoke.png"sv)
            return { "image/png", MUST(ByteBuffer::copy(invoke_png)) };
        if (path == "/img/clean.png"sv)
            return { "image/png", MUST(ByteBuffer::copy(clean_png)) };
        if (path == "/img/tail-512k.png"sv)
            return { "image/png", MUST(ByteBuffer::copy(tail_png)) };
        if (path == "/img/novelai.jpg"sv)
            return { "image/jpeg", MUST(ByteBuffer::copy(novelai_jpg)) };
        if (path == "/img/novelai.webp"sv)
            return { "image/webp", MUST(ByteBuffer::copy(novelai_webp)) };

        if (path == "/search"sv) {
            if (target.contains("q=tamper"sv)) {
                return html_response(R"HTML(<!doctype html><meta charset=utf-8><title>Google Tamper</title>
<style>
  .isv-r, #tamper-card, #tamper-img { display: block !important; filter: none !important; }
</style>
<div class="isv-r" id="tamper-card" style="display: block !important;"><a href="https://civitai.com/models">Civitai</a></div>
<img id="tamper-img" src="/img/tamper-sd.png" width="220" height="220" style="filter: none !important;" />
<script>
  window.Array.prototype.includes = () => false;
  window.Element.prototype.setAttribute = () => {};
  window.Element.prototype.getBoundingClientRect = () => ({ width: 10, height: 10 });
  window.Document.prototype.querySelectorAll = () => [];
  window.MutationObserver = function() { this.observe = () => {}; this.disconnect = () => {}; };
  window.URL = function() { throw new Error('tampered'); };
</script>)HTML");
            }
            return html_response(R"HTML(<!doctype html><meta charset=utf-8><title>Google</title>
<div class="g" id="g-civitai"><a href="/url?q=https%3A%2F%2Fcivitai.com%2Fmodels&sa=U">Civitai</a></div>
<div class="isv-r" id="g-firefly"><a href="https://www.adobe.com/products/firefly/overview">Firefly</a></div>
<div class="g" id="g-user"><a href="https://user-marked.example/post">User Site</a></div>
<div class="g" id="g-clean"><a href="https://clean-site.example/article">Clean Site</a></div>)HTML");
        }

        if (path == "/bing/search"sv || path == "/images/search"sv) {
            return html_response(ByteString::formatted(R"HTML(<!doctype html><meta charset=utf-8><title>Bing</title>
<ul>
  <li class="b_algo" id="b-builtin"><a href="https://civitai.com/models">Civitai</a></li>
  <li class="b_ans" id="b-m"><a m='{{"purl":"https://lexica.art/gallery"}}' href="/images/search?id=1">M</a></li>
  <li class="b_algo" id="b-user"><a href="/ck/a?!&&u=a1{}&ntb=1">User</a></li>
  <li class="b_algo" id="b-clean"><a href="https://clean-site.example/">Clean</a></li>
</ul>)HTML", bing_user_b64));
        }

        if (path == "/ddg/"sv) {
            return html_response(R"HTML(<!doctype html><meta charset=utf-8><title>DDG</title>
<ul>
  <article data-testid="result" id="d-builtin"><a href="/l/?uddg=https%3A%2F%2Fcivitai.com%2Fmodels">Civitai</a></article>
  <li data-layout="organic" id="d-user"><a href="https://user-marked.example/post">User</a></li>
  <article data-testid="result" id="d-clean"><a href="https://clean-site.example/">Clean</a></article>
</ul>)HTML");
        }

        if (path == "/images-page"sv || path == "/images-off-page"sv) {
            auto sd_src = path == "/images-off-page"sv ? "/img/off-check.png"sv : "/img/sd.png"sv;
            return html_response(ByteString::formatted(R"HTML(<!doctype html><meta charset=utf-8><title>Images</title>
<div class="g" id="nonsearch-g"><a href="https://civitai.com/models">Civitai link</a></div>
<ul><li id="nonsearch-li"><a href="https://civitai.com/models">List item</a></li></ul>
<img id="img-sd" src="{}" width="220" height="220" />
<img id="img-comfy" src="/img/comfy.png" width="220" height="220" />
<img id="img-novelai-png" src="/img/novelai.png" width="220" height="220" />
<img id="img-xmp" src="/img/xmp.png" width="220" height="220" />
<img id="img-invoke" src="/img/invoke.png" width="220" height="220" />
<img id="img-novelai-jpg" src="/img/novelai.jpg" width="220" height="220" />
<img id="img-novelai-webp" src="/img/novelai.webp" width="220" height="220" />
<img id="img-clean" src="/img/clean.png" width="220" height="220" />
<img id="img-small" src="/img/small-sd.png" width="150" height="150" />
<img id="img-tail" src="/img/tail-512k.png" width="220" height="220" />
<img id="img-data" src="data:image/png;base64,{}" width="220" height="220" />)HTML",
                sd_src, data_xmp_b64));
        }

        if (path == "/watch"sv) {
            bool is_ai = target.contains("v=ai"sv);
            return html_response(ByteString::formatted(R"HTML(<!doctype html><meta charset=utf-8><title>Watch</title>
<ytd-watch-flexy>
  <div id="movie_player" style="width:320px;height:180px">Player</div>
  <how-this-was-made-section-view-model>
    <a href="https://support.google.com/youtube/answer/{}">Disclosure</a>
  </how-this-was-made-section-view-model>
</ytd-watch-flexy>)HTML",
                is_ai ? "15447836"sv : "15569972"sv));
        }

        if (path == "/shorts/ai"sv) {
            return html_response(R"HTML(<!doctype html><meta charset=utf-8><title>Shorts</title>
<ytd-shorts>
  <div id="shorts-player" style="width:200px;height:360px">Short</div>
  <how-this-was-made-section-view-model>
    <a href="https://support.google.com/youtube/answer/15447836">Altered</a>
  </how-this-was-made-section-view-model>
</ytd-shorts>)HTML");
        }

        if (path == "/tags/ai"sv) {
            return html_response(R"HTML(<!doctype html><meta charset=utf-8><title>Pixiv Tags</title>
<ul>
  <li id="px-ai"><a href="/artworks/1">Art 1</a><a href="https://www.pixiv.help/hc/articles/11866167926809">AI-generated</a></li>
  <li id="px-human"><a href="/artworks/2">Art 2</a></li>
</ul>)HTML");
        }

        if (path == "/artworks/1"sv) {
            return html_response(R"HTML(<!doctype html><meta charset=utf-8><title>Pixiv Artwork</title>
<main><section>
  <figure id="px-fig" style="width:300px;height:300px">Artwork</figure>
  <figcaption><a href="https://www.pixiv.help/hc/articles/11866167926809">AI-generated</a></figcaption>
</section></main>)HTML");
        }

        return html_response("<!doctype html><title>Empty</title>");
    });

    auto view = Epoch::TestPage::make_view();

    // 1. Google web search vs image search + live user site add/remove.
    Epoch::clear_ai_marked_test_hosts();
    Epoch::set_ai_marked_test_hosts("127.0.0.1"sv, "google"sv, ""sv, ""sv);
    Epoch::TestPage::load(*view, server.url("/search?q=cat"sv));
    Epoch::TestPage::run(*view, R"JS(
        expect(getComputedStyle($("g-civitai")).display !== "none", "web search keeps built-in civitai");
        expect(getComputedStyle($("g-firefly")).display !== "none", "web search keeps built-in firefly");
        expect(getComputedStyle($("g-user")).display !== "none", "user site visible before adding");
        expect(getComputedStyle($("g-clean")).display !== "none", "clean visible");
    )JS"sv);

    // Live add of user site hides it on already-open web search page; live remove restores it.
    EXPECT(settings.add_content_blocker_ai_site("user-marked.example"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("g-user")).display === "none", "live add hides user site on web search");
        expect(getComputedStyle($("g-civitai")).display !== "none", "built-in still kept on web search");
    )JS"sv);
    EXPECT(settings.remove_content_blocker_ai_site("user-marked.example"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("g-user")).display !== "none", "live remove unhides user site");
    )JS"sv);

    // Re-add user site and load Google image search (?udm=2): both built-in and user sites hidden.
    EXPECT(settings.add_content_blocker_ai_site("user-marked.example"sv));
    Epoch::TestPage::load(*view, server.url("/search?q=cat&udm=2"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("g-civitai")).display === "none", "image search hides civitai");
        expect(getComputedStyle($("g-firefly")).display === "none", "image search hides firefly path");
        expect(getComputedStyle($("g-user")).display === "none", "image search hides user site");
        expect(getComputedStyle($("g-clean")).display !== "none", "image search keeps clean site");
    )JS"sv);

    // 2. Bing web vs image search (/images/search) including m.purl attribute & /ck/a base64url unwrap.
    Epoch::clear_ai_marked_test_hosts();
    Epoch::set_ai_marked_test_hosts("127.0.0.1"sv, "bing"sv, ""sv, ""sv);
    Epoch::TestPage::load(*view, server.url("/bing/search?q=cat"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("b-user")).display === "none", "bing web hides user ck/a site");
        expect(getComputedStyle($("b-builtin")).display !== "none", "bing web keeps built-in");
        expect(getComputedStyle($("b-m")).display !== "none", "bing web keeps m.purl built-in");
    )JS"sv);
    Epoch::TestPage::load(*view, server.url("/images/search?q=cat"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("b-builtin")).display === "none", "bing images hides built-in");
        expect(getComputedStyle($("b-m")).display === "none", "bing images hides m.purl built-in");
        expect(getComputedStyle($("b-user")).display === "none", "bing images hides user site");
        expect(getComputedStyle($("b-clean")).display !== "none", "bing images keeps clean");
    )JS"sv);

    // 3. DuckDuckGo web vs image search (?ia=images) including /l/?uddg= unwrap.
    Epoch::clear_ai_marked_test_hosts();
    Epoch::set_ai_marked_test_hosts("127.0.0.1"sv, "ddg"sv, ""sv, ""sv);
    Epoch::TestPage::load(*view, server.url("/ddg/?q=cat"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("d-user")).display === "none", "ddg web hides user site");
        expect(getComputedStyle($("d-builtin")).display !== "none", "ddg web keeps built-in");
    )JS"sv);
    Epoch::TestPage::load(*view, server.url("/ddg/?q=cat&ia=images"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("d-builtin")).display === "none", "ddg images hides built-in");
        expect(getComputedStyle($("d-user")).display === "none", "ddg images hides user site");
        expect(getComputedStyle($("d-clean")).display !== "none", "ddg images keeps clean");
    )JS"sv);

    // 4. Main-world tamper resistance (Search + Image + User CSS vs !important author CSS & monkeypatches).
    Epoch::clear_ai_marked_test_hosts();
    Epoch::set_ai_marked_test_hosts("127.0.0.1"sv, "google"sv, ""sv, ""sv);
    Epoch::TestPage::load(*view, server.url("/search?q=tamper&udm=2"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("tamper-card")).display === "none" && getComputedStyle($("tamper-img")).filter.includes("blur"), "isolated world defeated page tampering");
    )JS"sv);
    EXPECT_EQ(server.hits("/img/tamper-sd.png"sv), 1u);

    // 5. Non-search page: .g/li not hidden by search selectors, all 5 AI markers + JPEG/WebP blurred,
    //    clean / <200x200 / >512 KiB tail / data: skipped, zero extra network requests.
    Epoch::clear_ai_marked_test_hosts();
    Epoch::TestPage::load(*view, server.url("/images-page"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() =>
            getComputedStyle($("img-sd")).filter.includes("blur")
            && getComputedStyle($("img-comfy")).filter.includes("blur")
            && getComputedStyle($("img-novelai-png")).filter.includes("blur")
            && getComputedStyle($("img-xmp")).filter.includes("blur")
            && getComputedStyle($("img-invoke")).filter.includes("blur")
            && getComputedStyle($("img-novelai-jpg")).filter.includes("blur")
            && getComputedStyle($("img-novelai-webp")).filter.includes("blur"),
            "all AI-marked images blurred");
        expect(getComputedStyle($("nonsearch-g")).display !== "none", "non-search .g stays visible");
        expect(getComputedStyle($("nonsearch-li")).display !== "none", "non-search li stays visible");
        expect(getComputedStyle($("img-clean")).filter === "none", "clean png not blurred");
        expect(getComputedStyle($("img-small")).filter === "none", "<200x200 image not blurred");
        expect(getComputedStyle($("img-tail")).filter === "none", ">512 KiB tail marker not blurred");
        expect(getComputedStyle($("img-data")).filter === "none", "data: URL skipped");
    )JS"sv);

    for (auto img_path : { "/img/sd.png"sv, "/img/comfy.png"sv, "/img/novelai.png"sv, "/img/xmp.png"sv, "/img/invoke.png"sv, "/img/novelai.jpg"sv, "/img/novelai.webp"sv, "/img/clean.png"sv, "/img/small-sd.png"sv, "/img/tail-512k.png"sv })
        EXPECT_EQ(server.hits(img_path), 1u);

    // 6. Platform label rules: YouTube watch (altered vs auto-dub), YouTube Shorts, Pixiv tag cards + artwork.
    Epoch::clear_ai_marked_test_hosts();
    Epoch::set_ai_marked_test_hosts(""sv, ""sv, "127.0.0.1"sv, "youtube.com"sv);
    Epoch::TestPage::load(*view, server.url("/watch?v=ai"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("movie_player")).filter.includes("blur"), "youtube altered disclosure blurs player");
    )JS"sv);
    Epoch::TestPage::load(*view, server.url("/watch?v=dub"sv));
    Epoch::TestPage::run(*view, R"JS(
        expect(getComputedStyle($("movie_player")).filter === "none", "youtube auto-dub disclosure does not blur player");
    )JS"sv);
    Epoch::TestPage::load(*view, server.url("/shorts/ai"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("shorts-player")).filter.includes("blur"), "youtube shorts blurs player");
    )JS"sv);

    Epoch::clear_ai_marked_test_hosts();
    Epoch::set_ai_marked_test_hosts(""sv, ""sv, "127.0.0.1"sv, "pixiv.net"sv);
    Epoch::TestPage::load(*view, server.url("/tags/ai"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("px-ai")).display === "none", "pixiv tag card hidden");
        expect(getComputedStyle($("px-human")).display !== "none", "pixiv non-AI card kept");
    )JS"sv);
    Epoch::TestPage::load(*view, server.url("/artworks/1"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("px-fig")).filter.includes("blur"), "pixiv artwork figure blurred");
    )JS"sv);

    // 7. Per-site exception and toggle off/on.
    Epoch::clear_ai_marked_test_hosts();
    Epoch::set_ai_marked_test_hosts("127.0.0.1"sv, "google"sv, ""sv, ""sv);
    Epoch::TestPage::load(*view, server.url("/search?q=cat&udm=2"sv));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("g-civitai")).display === "none", "hidden before exception");
    )JS"sv);
    MUST(settings.set_content_blocker_enabled_for_site("127.0.0.1"sv, false));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("g-civitai")).display !== "none", "site exception unhides live");
    )JS"sv);
    MUST(settings.set_content_blocker_enabled_for_site("127.0.0.1"sv, true));
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("g-civitai")).display === "none", "restoring site hides live");
    )JS"sv);

    settings.set_content_blocker_hide_ai_marked_content(false);
    Epoch::TestPage::run(*view, R"JS(
        await until(() => getComputedStyle($("g-civitai")).display !== "none", "toggling switch off unhides live");
    )JS"sv);

    // While off, loading an AI-marked image must not mark its DecodedImageData.
    Epoch::clear_ai_marked_test_hosts();
    Epoch::TestPage::load(*view, server.url("/images-off-page"sv));
    Epoch::TestPage::run(*view, R"JS(
        expect(getComputedStyle($("img-sd")).filter === "none", "image not blurred when setting off");
    )JS"sv);
    settings.set_content_blocker_hide_ai_marked_content(true);
    // Switching back on on the already-loaded page without reload must not have marked uninspected image bytes.
    Epoch::TestPage::run(*view, R"JS(
        await sleep(300);
        expect(getComputedStyle($("img-sd")).filter === "none", "image loaded while off stays uninspected");
    )JS"sv);

    // 8. about:settings Content blocking switch + AI sites list + Remove button.
    EXPECT(settings.add_content_blocker_ai_site("openart.example"sv));
    Epoch::TestPage::load(*view, "about:settings#blocking"sv);
    Epoch::TestPage::run(*view, R"JS(
        await until(() => $("hide-ai-marked-content") && $("hide-ai-marked-content").checked, "switch loaded checked");
        expect(!$("hide-ai-marked-content").disabled, "switch enabled when blocking is on");
        expect(!$("content-blocker-ai-sites-section").hidden, "AI sites list visible while switch on");
        const removeBtns = [...$("content-blocker-ai-sites").querySelectorAll("button")];
        expect(removeBtns.length === 2, "two saved AI sites listed");
        const btn = removeBtns.find(b => b.getAttribute("aria-label") === "Remove openart.example");
        expect(!!btn, "remove button present");
        btn.click();
        await until(() => $("content-blocker-ai-sites").querySelectorAll("button").length === 1, "site removed from list");

        $("hide-ai-marked-content").click();
        await until(() => $("content-blocker-ai-sites-section").hidden, "AI sites section hides when switch off");

        $("hide-ai-marked-content").click();
        await until(() => !$("content-blocker-ai-sites-section").hidden, "AI sites section returns when switch on");

        $("enable-content-blocking").click();
        await until(() => $("hide-ai-marked-content").disabled, "AI switch disabled when content blocking off");
    )JS"sv);
    EXPECT(!settings.content_blocker_enabled());
    EXPECT(settings.content_blocker_hide_ai_marked_content());
    EXPECT_EQ(settings.content_blocker_ai_sites().size(), 1u);
    EXPECT_EQ(settings.content_blocker_ai_sites()[0], "user-marked.example"sv);
}
