// SPDX-License-Identifier: MIT
#include "owui/image_pipeline.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

extern "C" {
unsigned char* stbi_load_from_memory(const unsigned char* buffer, int len, int* x, int* y, int* channels_in_file,
                                     int desired_channels);
int stbi_info_from_memory(const unsigned char* buffer, int len, int* x, int* y, int* comp);
void stbi_image_free(void* retval_from_stbi_load);
}

#include "src/webp/decode.h"

namespace owui {

namespace {

bool IsWebP(std::string_view b) { return b.size() >= 12 && b.substr(0, 4) == "RIFF" && b.substr(8, 4) == "WEBP"; }

// WebP (Kiwix/Wikipedia, OpenWebUI-Uploads): libwebp skaliert schon beim Dekodieren auf die Zielgröße
std::optional<GrayImage> DecodeWebP(std::string_view bytes, int max_w, int max_h, ImageError* err, uint32_t max_pixels) {
    auto fail = [err](ImageError e) -> std::optional<GrayImage> { if (err) *err = e; return std::nullopt; };
    const auto* data = reinterpret_cast<const uint8_t*>(bytes.data());
    WebPDecoderConfig cfg;
    if (!WebPInitDecoderConfig(&cfg)) return fail(ImageError::Corrupt);
    if (WebPGetFeatures(data, bytes.size(), &cfg.input) != VP8_STATUS_OK) return fail(ImageError::Corrupt);
    int w = cfg.input.width, h = cfg.input.height;
    if (cfg.input.has_animation) return fail(ImageError::Unsupported);
    if (w <= 0 || h <= 0 || static_cast<uint64_t>(w) * static_cast<uint64_t>(h) > max_pixels)
        return fail(ImageError::TooLarge);
    if (max_w > 0 && max_h > 0 && (w > max_w || h > max_h)) {
        double s = std::min(static_cast<double>(max_w) / w, static_cast<double>(max_h) / h);
        cfg.options.use_scaling = 1;
        cfg.options.scaled_width = std::max(1, static_cast<int>(w * s + 0.5));
        cfg.options.scaled_height = std::max(1, static_cast<int>(h * s + 0.5));
        w = cfg.options.scaled_width;
        h = cfg.options.scaled_height;
    }
    cfg.output.colorspace = MODE_RGBA;
    if (WebPDecode(data, bytes.size(), &cfg) != VP8_STATUS_OK) {
        WebPFreeDecBuffer(&cfg.output);
        return fail(ImageError::Corrupt);
    }
    GrayImage g;
    g.w = w;
    g.h = h;
    g.px.resize(static_cast<size_t>(w) * h);
    const uint8_t* rgba = cfg.output.u.RGBA.rgba;
    int stride = cfg.output.u.RGBA.stride;
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = rgba + static_cast<size_t>(y) * stride;
        for (int x = 0; x < w; ++x) {
            const uint8_t* q = row + x * 4;
            unsigned v = (299u * q[0] + 587u * q[1] + 114u * q[2] + 500u) / 1000u;  // Rec. 601
            unsigned a = q[3];
            g.px[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>((v * a + 255u * (255u - a)) / 255u);
        }
    }
    WebPFreeDecBuffer(&cfg.output);
    return g;
}

}  // namespace

std::optional<GrayImage> DecodeImage(std::string_view bytes, int max_w, int max_h, ImageError* err,
                                     uint32_t max_pixels) {
    auto fail = [err](ImageError e) -> std::optional<GrayImage> { if (err) *err = e; return std::nullopt; };
    if (err) *err = ImageError::None;
    if (bytes.size() < 8 || bytes.size() > 0x7fffffff) return fail(ImageError::Corrupt);
    const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
    int len = static_cast<int>(bytes.size());
    if (IsWebP(bytes)) return DecodeWebP(bytes, max_w, max_h, err, max_pixels);
    int w = 0, h = 0, comp = 0;
    if (!stbi_info_from_memory(data, len, &w, &h, &comp)) {
        // AVIF, SVG … erkennt weder stb noch libwebp
        bool known = bytes.substr(0, 4) == "\x89PNG" || bytes.substr(0, 2) == "\xff\xd8" ||
                     bytes.substr(0, 3) == "GIF" || bytes.substr(0, 2) == "BM";
        return fail(known ? ImageError::Corrupt : ImageError::Unsupported);
    }
    if (w <= 0 || h <= 0 || static_cast<uint64_t>(w) * static_cast<uint64_t>(h) > max_pixels)
        return fail(ImageError::TooLarge);
    // Mit Alpha: als Grau+Alpha laden und auf weißes Papier legen
    bool alpha = comp == 2 || comp == 4;
    int ch = alpha ? 2 : 1;
    unsigned char* p = stbi_load_from_memory(data, len, &w, &h, &comp, ch);
    if (!p) return fail(ImageError::Corrupt);
    GrayImage g;
    g.w = w;
    g.h = h;
    g.px.resize(static_cast<size_t>(w) * h);
    if (alpha) {
        for (size_t i = 0; i < g.px.size(); ++i) {
            unsigned v = p[i * 2], a = p[i * 2 + 1];
            g.px[i] = static_cast<uint8_t>((v * a + 255u * (255u - a)) / 255u);
        }
    } else {
        std::memcpy(g.px.data(), p, g.px.size());
    }
    stbi_image_free(p);
    return FitImage(g, max_w, max_h);
}

GrayImage FitImage(const GrayImage& src, int max_w, int max_h) {
    if (src.empty() || max_w <= 0 || max_h <= 0) return {};
    if (src.w <= max_w && src.h <= max_h) return src;
    double s = std::min(static_cast<double>(max_w) / src.w, static_cast<double>(max_h) / src.h);
    GrayImage d;
    d.w = std::max(1, static_cast<int>(src.w * s + 0.5));
    d.h = std::max(1, static_cast<int>(src.h * s + 0.5));
    d.w = std::min(d.w, max_w);
    d.h = std::min(d.h, max_h);
    d.px.resize(static_cast<size_t>(d.w) * d.h);
    // Flächenmittelung: jede Zielzelle mittelt den überdeckten Quellbereich (ganzzahlige Grenzen)
    for (int y = 0; y < d.h; ++y) {
        int y0 = static_cast<int>(static_cast<int64_t>(y) * src.h / d.h);
        int y1 = std::max(y0 + 1, static_cast<int>(static_cast<int64_t>(y + 1) * src.h / d.h));
        for (int x = 0; x < d.w; ++x) {
            int x0 = static_cast<int>(static_cast<int64_t>(x) * src.w / d.w);
            int x1 = std::max(x0 + 1, static_cast<int>(static_cast<int64_t>(x + 1) * src.w / d.w));
            uint32_t sum = 0;
            for (int yy = y0; yy < y1; ++yy) {
                const uint8_t* row = &src.px[static_cast<size_t>(yy) * src.w];
                for (int xx = x0; xx < x1; ++xx) sum += row[xx];
            }
            d.px[static_cast<size_t>(y) * d.w + x] = static_cast<uint8_t>(sum / static_cast<uint32_t>((y1 - y0) * (x1 - x0)));
        }
    }
    return d;
}

void Dither16(GrayImage& img) {
    if (img.empty()) return;
    // Fehler in 1/16-Schritten, zwei Zeilen Puffer
    std::vector<int> cur(img.w + 2, 0), next(img.w + 2, 0);
    for (int y = 0; y < img.h; ++y) {
        std::fill(next.begin(), next.end(), 0);
        uint8_t* row = &img.px[static_cast<size_t>(y) * img.w];
        for (int x = 0; x < img.w; ++x) {
            int v = row[x] + cur[x + 1] / 16;
            v = std::clamp(v, 0, 255);
            int q = (v + 8) / 17 * 17;
            q = std::min(q, 255);
            row[x] = static_cast<uint8_t>(q);
            int e = v - q;
            cur[x + 2] += e * 7;
            next[x] += e * 3;
            next[x + 1] += e * 5;
            next[x + 2] += e;
        }
        std::swap(cur, next);
    }
}

std::string DecodeDataUri(std::string_view uri) {
    if (uri.substr(0, 5) != "data:") return {};
    size_t comma = uri.find(',');
    if (comma == std::string_view::npos) return {};
    std::string_view meta = uri.substr(5, comma - 5);
    if (meta.size() < 7 || meta.substr(meta.size() - 7) != ";base64") return {};
    std::string out;
    out.reserve((uri.size() - comma) * 3 / 4);
    uint32_t acc = 0;
    int bits = 0;
    for (char c : uri.substr(comma + 1)) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+' || c == '-') v = 62;
        else if (c == '/' || c == '_') v = 63;
        else if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
        else return {};
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xff));
        }
    }
    return out;
}

}  // namespace owui
