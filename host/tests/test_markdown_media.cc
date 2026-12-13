#include "check.h"
#include "owui/markdown_media.h"
using namespace owui;

int main() {
    auto imgs = ExtractImages(
        "Text ![Karte](/api/v1/files/abc/content) mehr ![](<https://x.de/a b.png>) "
        "![Titel](https://cdn.example.com/p.png \"Ein Titel\") kaputt ![x](ohne-ende");
    CHECK_EQ(imgs.size(), size_t(3));
    CHECK_EQ(imgs[0].alt, std::string("Karte"));
    CHECK_EQ(imgs[0].url, std::string("/api/v1/files/abc/content"));
    CHECK_EQ(imgs[0].offset, size_t(5));
    CHECK_EQ(imgs[2].url, std::string("https://cdn.example.com/p.png"));

    const std::string base = "https://owui.example.de/";
    CHECK_EQ(ResolveUrl(base, "/api/v1/files/abc/content"), std::string("https://owui.example.de/api/v1/files/abc/content"));
    CHECK_EQ(ResolveUrl("https://h.de/owui", "/cache/image/1.png"), std::string("https://h.de/owui/cache/image/1.png"));
    CHECK_EQ(ResolveUrl(base, "//cdn.x/y.png"), std::string("https://cdn.x/y.png"));
    CHECK_EQ(ResolveUrl(base, "data:image/png;base64,AAA"), std::string("data:image/png;base64,AAA"));
    CHECK_EQ(ResolveUrl(base, "javascript:alert(1)"), std::string(""));
    CHECK_EQ(ResolveUrl(base, "file:///etc/passwd"), std::string(""));
    CHECK_EQ(ResolveUrl(base, "data:text/html,x"), std::string(""));

    CHECK(IsSameOrigin(base, "https://OWUI.example.de/api/v1/files/1"));
    CHECK(!IsSameOrigin(base, "https://owui.example.de.evil.com/x"));
    CHECK(!IsSameOrigin(base, "http://owui.example.de/x"));
    CHECK(!IsSameOrigin("http://owui.lan:3000", "http://owui.lan:3001/x"));
    TEST_MAIN_END();
}
