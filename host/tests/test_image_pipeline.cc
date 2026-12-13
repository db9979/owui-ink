// Bilder für das E-Ink-Display: dekodieren, verkleinern, dithern.
#include <string>

#include "owui/image_pipeline.h"
#include "check.h"

using namespace owui;

// 40×20 PNG, Graustufenverlauf links→rechts, obere 5 Zeilen transparent
static const char* kPng =
    "iVBORw0KGgoAAAANSUhEUgAAACgAAAAUCAYAAAD/Rn+7AAAAQElEQVR4nO3QsQkAMRTDUOUIf/+NcxukcREXErh/eAHMTO0+yhOY"
    "Vg/cwHmNuFX/oMA0gWkC0wSmCUwTmFYP/AEcJwPnETigiAAAAABJRU5ErkJggg==";
// 200×100 JPEG, linke Hälfte schwarz, rechte weiß
static const char* kJpg =
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAMCAgMCAgMDAwMEAwMEBQgFBQQEBQoHBwYIDAoMDAsKCwsNDhIQDQ4RDgsLEBYQERMU"
    "FRUVDA8XGBYUGBIUFRT/2wBDAQMEBAUEBQkFBQkUDQsNFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQU"
    "FBQUFBQUFBT/wAARCABkAMgDASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUF"
    "BAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVW"
    "V1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi"
    "4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAEC"
    "AxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVm"
    "Z2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq"
    "8vP09fb3+Pn6/9oADAMBAAIRAxEAPwD8qqKKKACiiigAooooAKKKKACiiigAooooA/VT/ghj/wA1s/7gn/t/X6qV+Vf/AAQx/wCa"
    "2f8AcE/9v6/VSgAooooAKKKKACiiigAooooAKKKKACiiigD+VeiiigAooooAKKKKACiiigAooooAKKKKAP1U/wCCGP8AzWz/ALgn"
    "/t/X6qV+Vf8AwQx/5rZ/3BP/AG/r9VKACiiigAooooAKKKKACiiigAooooAKKKKAP5V6KKKACiiigAooooAKKKKACiiigAooooA/"
    "VT/ghj/zWz/uCf8At/X6qV+Vf/BDH/mtn/cE/wDb+v1UoAKKKKACiiigAooooAKKKKACiiigAooooA/lXooooAKKKKACiiigAooo"
    "oAKKKKACiiigD9VP+CGP/NbP+4J/7f1+qlflX/wQx/5rZ/3BP/b+v1UoAKKKKACiiigAooooAKKKKACiiigAooooA/lXooooAKKK"
    "KACiiigAooooAKKKKACiiigD9VP+CGP/ADWz/uCf+39fqpX5V/8ABDH/AJrZ/wBwT/2/r9VKACiiigAooooAKKKKACiiigAooooA"
    "KKKKAP5V6KKKACiiigAooooAKKKKACiiigAooooA/VT/AIIY/wDNbP8AuCf+39fqpX5V/wDBDH/mtn/cE/8Ab+v1UoAKKKKACiii"
    "gAooooAKKKKACiiigAooooA/lXooooAKKKKACiiigAooooAKKKKACiiigD9VP+CGP/NbP+4J/wC39fqpRRQAUUUUAFFFFABRRRQA"
    "UUUUAFFFFABRRRQB/9k=";

static void TestDecodePngWithAlpha() {
    std::string bytes = DecodeDataUri(std::string("data:image/png;base64,") + kPng);
    CHECK(bytes.size() > 50);
    ImageError e;
    auto img = DecodeImage(bytes, 684, 1216, &e);
    CHECK(img.has_value());
    if (!img) return;
    CHECK_EQ(img->w, 40);
    CHECK_EQ(img->h, 20);
    CHECK_EQ(int(img->px[0]), 255);                 // transparent → Papierweiß
    CHECK(img->px[10 * 40 + 0] < 10);               // links dunkel
    CHECK(img->px[10 * 40 + 39] > 220);             // rechts hell
}

static void TestDecodeJpegScaled() {
    std::string bytes = DecodeDataUri(std::string("data:image/jpeg;base64,") + kJpg);
    auto img = DecodeImage(bytes, 100, 1000);
    CHECK(img.has_value());
    if (!img) return;
    CHECK_EQ(img->w, 100);
    CHECK_EQ(img->h, 50);
    CHECK(img->px[25 * 100 + 10] < 30);
    CHECK(img->px[25 * 100 + 90] > 225);
}

static void TestErrors() {
    ImageError e;
    const std::string webp("RIFF\x10\0\0\0WEBPVP8 abcdefgh", 24);
    CHECK(!DecodeImage(webp, 100, 100, &e).has_value());
    CHECK(e == ImageError::Corrupt);  // WebP-Kopf, aber kaputte Daten
    const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>";
    CHECK(!DecodeImage(svg, 100, 100, &e).has_value());
    CHECK(e == ImageError::Unsupported);
    std::string bytes = DecodeDataUri(std::string("data:image/jpeg;base64,") + kJpg);
    CHECK(!DecodeImage(bytes, 100, 100, &e, 1000).has_value());
    CHECK(e == ImageError::TooLarge);
    CHECK(!DecodeImage(bytes.substr(0, 40), 100, 100, &e).has_value());
    CHECK(e == ImageError::Corrupt);
    CHECK(DecodeDataUri("data:image/png,abc").empty());
    CHECK(DecodeDataUri("https://x/y.png").empty());
    CHECK_EQ(DecodeDataUri("data:text/plain;base64,SGFsbG8="), std::string("Hallo"));
}

// Mit Pillow erzeugt: 40×20 verlustbehaftet (links schwarz, rechts Grau 128), 300×100 verlustfrei rot,
// 16×16 vollständig transparent, 8×8 animiert (2 Bilder)
static const char* kWebpLossy =
    "UklGRkIAAABXRUJQVlA4IDYAAADwAgCdASooABQAPjEUiEKiISEYBAAgAwS0gAA5XvbKAAD+/nzm/9pOf/4+B//yCv/x54AAAAA=";
static const char* kWebpLossless = "UklGRiIAAABXRUJQVlA4TBUAAAAvK8EYAAcQ/Y/+BwAU6f9/iuh/ai0A";
static const char* kWebpAlpha = "UklGRhoAAABXRUJQVlA4TA0AAAAvD8ADEAcQERGIiP4HAA==";
static const char* kWebpAnim =
    "UklGRpQAAABXRUJQVlA4WAoAAAACAAAABwAABwAAQU5JTQYAAAAAAAAAAABBTk1GMAAAAAAAAAAAAAcAAAcAAGQAAAJWUDggGAAAADAB"
    "AJ0BKggACAABQCYlpAADcAD+/TZoAEFOTUYwAAAAAAAAAAAABwAABwAAZAAAAFZQOCAYAAAANAEAnQEqCAAIAAAAJiWkAANwAP789AAA";

static std::string B64(const char* b) { return DecodeDataUri(std::string("data:image/webp;base64,") + b); }

static void TestDecodeWebP() {
    ImageError e;
    auto a = DecodeImage(B64(kWebpLossy), 684, 1216, &e);
    CHECK(a.has_value() && e == ImageError::None);
    if (a) {
        CHECK_EQ(a->w, 40);
        CHECK_EQ(a->h, 20);
        CHECK(a->px[10 * 40 + 5] < 30);
        CHECK(a->px[10 * 40 + 35] > 110 && a->px[10 * 40 + 35] < 146);
    }
    // verlustfrei + beim Dekodieren auf 150×50 verkleinert, Rot → Grau ≈ 76
    auto b = DecodeImage(B64(kWebpLossless), 150, 150, &e);
    CHECK(b.has_value());
    if (b) {
        CHECK_EQ(b->w, 150);
        CHECK_EQ(b->h, 50);
        CHECK(b->px[25 * 150 + 75] > 70 && b->px[25 * 150 + 75] < 82);
    }
    // Transparenz liegt auf weißem Papier
    auto c = DecodeImage(B64(kWebpAlpha), 100, 100, &e);
    CHECK(c.has_value());
    if (c) CHECK_EQ(int(c->px[8 * 16 + 8]), 255);
    CHECK(!DecodeImage(B64(kWebpAnim), 100, 100, &e).has_value());
    CHECK(e == ImageError::Unsupported);
    std::string cut = B64(kWebpLossy);
    CHECK(!DecodeImage(cut.substr(0, cut.size() - 20), 100, 100, &e).has_value());
    CHECK(e == ImageError::Corrupt);
    // Pixelgrenze gilt auch für WebP
    CHECK(!DecodeImage(B64(kWebpLossless), 100, 100, &e, 1000).has_value());
    CHECK(e == ImageError::TooLarge);
}

static void TestFitAndDither() {
    GrayImage g;
    g.w = 4; g.h = 2;
    g.px = {0, 0, 255, 255, 0, 0, 255, 255};
    GrayImage f = FitImage(g, 2, 10);
    CHECK_EQ(f.w, 2);
    CHECK_EQ(f.h, 1);
    CHECK_EQ(int(f.px[0]), 0);
    CHECK_EQ(int(f.px[1]), 255);
    CHECK_EQ(FitImage(g, 10, 10).w, 4);              // nie vergrößern
    GrayImage mid;
    mid.w = 64; mid.h = 64;
    mid.px.assign(64 * 64, 128);
    Dither16(mid);
    long sum = 0;
    for (uint8_t v : mid.px) { CHECK_EQ(v % 17, 0); sum += v; }
    long avg = sum / (64 * 64);
    CHECK(avg > 120 && avg < 136);                    // Helligkeit bleibt erhalten
}

int main() {
    TestDecodePngWithAlpha();
    TestDecodeJpegScaled();
    TestErrors();
    TestDecodeWebP();
    TestFitAndDither();
    TEST_MAIN_END();
}
