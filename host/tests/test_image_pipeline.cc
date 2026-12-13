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
    TestFitAndDither();
    TEST_MAIN_END();
}
