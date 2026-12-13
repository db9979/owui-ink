# libwebp (nur Decoder)

Quelle: https://github.com/webmproject/libwebp, Tag v1.5.0 (BSD-3-Clause, siehe COPYING und PATENTS).
Übernommen sind nur die Decoder-Dateien aus `src/dec`, `src/dsp`, `src/utils` und die Header
aus `src/webp` (plus zwei Encoder-Header, die `lossless.h` einbindet). Unverändert bis auf
`src/webp/config.h`, das hier leer ist: mit `HAVE_CONFIG_H` baut libwebp ohne SIMD und ohne
Threads – gleich auf ESP32-S31, Host und WebAssembly.
