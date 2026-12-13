// SPDX-License-Identifier: MIT
// Bilder für das E-Ink-Display: dekodieren (JPEG/PNG/GIF/BMP), verkleinern, auf 16 Graustufen dithern.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owui {

struct GrayImage {
    int w = 0, h = 0;
    std::vector<uint8_t> px;  // w*h, 0 = schwarz, 255 = weiß
    bool empty() const { return w <= 0 || h <= 0; }
    size_t bytes() const { return px.size(); }
};

enum class ImageError { None, Unsupported, TooLarge, Corrupt };

// Dekodiert und verkleinert in einem Schritt auf höchstens max_w × max_h (Seitenverhältnis bleibt,
// nie vergrößern). Transparenz wird auf Weiß gelegt. max_pixels begrenzt die Quellgröße (Speicher).
std::optional<GrayImage> DecodeImage(std::string_view bytes, int max_w, int max_h,
                                     ImageError* err = nullptr, uint32_t max_pixels = 2400000);

// Flächenmittelung beim Verkleinern; kleinere Bilder bleiben, wie sie sind.
GrayImage FitImage(const GrayImage& src, int max_w, int max_h);

// Floyd-Steinberg auf 16 Graustufen (Panel-Stufen 0, 17, …, 255).
void Dither16(GrayImage& img);

// data:image/png;base64,… → Bytes. Leer bei ungültiger URI.
std::string DecodeDataUri(std::string_view uri);

}  // namespace owui
