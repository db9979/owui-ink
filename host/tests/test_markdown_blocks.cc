#include "owui/markdown_blocks.h"

#include "check.h"

using namespace owui;

static std::string Flat(const std::vector<MdSpan>& spans) {
    std::string s;
    for (auto& sp : spans) s += (sp.bold ? "<b>" : "") + std::string(sp.code ? "<c>" : "") + (sp.italic ? "<i>" : "") + sp.text +
                               (sp.italic ? "</i>" : "") + (sp.code ? "</c>" : "") + (sp.bold ? "</b>" : "");
    return s;
}

static void TestInline() {
    CHECK_EQ(Flat(ParseInline("Das ist **fett** und *kursiv*.")), std::string("Das ist <b>fett</b> und <i>kursiv</i>."));
    CHECK_EQ(Flat(ParseInline("Nutze `ls -la` hier")), std::string("Nutze <c>ls -la</c> hier"));
    CHECK_EQ(Flat(ParseInline("Siehe [Wetter **Berlin**](https://x.org) [1]")), std::string("Siehe Wetter <b>Berlin</b> [1]"));
    CHECK_EQ(Flat(ParseInline("3 * 4 = 12")), std::string("3 * 4 = 12"));
    CHECK_EQ(Flat(ParseInline("Preis \\*nicht kursiv\\*")), std::string("Preis *nicht kursiv*"));
    CHECK_EQ(Flat(ParseInline("halb **offen")), std::string("halb <b>offen</b>"));  // Streaming
    CHECK_EQ(Flat(ParseInline("Text ![Diagramm](a.png) weiter")), std::string("Text [Diagramm] weiter"));
    CHECK_EQ(Flat(ParseInline("Zeile<br>neu")), std::string("Zeile\nneu"));
}

static void TestBlocks() {
    auto b = ParseMarkdownBlocks(
        "## Dein Tag\n"
        "Heute ist\nein guter Tag.\n\n"
        "- 10:00 **Team-Call**\n"
        "  mit allen\n"
        "  - Unterpunkt\n"
        "2. Zahnarzt\n"
        "> Zitat eins\n> Zitat zwei\n"
        "---\n"
        "![Karte](/api/v1/files/abc/content \"Titel\")\n"
        "| Tag | Wetter |\n|---|---|\n| Mo | Sonne |\n"
        "```python\nprint('hi')\n```\n"
        "Ende");
    CHECK_EQ(b.size(), size_t{12});
    if (b.size() != 12) return;
    CHECK(b[0].type == MdBlockType::Heading && b[0].level == 2);
    CHECK_EQ(Flat(b[0].spans), std::string("Dein Tag"));
    CHECK(b[1].type == MdBlockType::Paragraph);
    CHECK_EQ(Flat(b[1].spans), std::string("Heute ist ein guter Tag."));
    CHECK(b[2].type == MdBlockType::ListItem && b[2].marker == "•" && b[2].level == 0);
    CHECK_EQ(Flat(b[2].spans), std::string("10:00 <b>Team-Call</b> mit allen"));
    CHECK(b[3].type == MdBlockType::ListItem && b[3].level == 1);
    CHECK(b[4].marker == "2.");
    CHECK(b[5].type == MdBlockType::Quote);
    CHECK_EQ(Flat(b[5].spans), std::string("Zitat eins Zitat zwei"));
    CHECK(b[6].type == MdBlockType::Rule);
    CHECK(b[7].type == MdBlockType::Image);
    CHECK_EQ(b[7].code, std::string("/api/v1/files/abc/content"));
    CHECK_EQ(b[7].alt, std::string("Karte"));
    CHECK(b[8].type == MdBlockType::TableRow);
    CHECK_EQ(Flat(b[8].spans), std::string("Tag  ·  Wetter"));
    CHECK_EQ(Flat(b[9].spans), std::string("Mo  ·  Sonne"));
    CHECK(b[10].type == MdBlockType::Code);
    CHECK_EQ(b[10].code, std::string("print('hi')"));
    CHECK_EQ(Flat(b[11].spans), std::string("Ende"));
}

static void TestStreamingCode() {
    auto b = ParseMarkdownBlocks("Hier:\n```\nint x = 1;\nint y");
    CHECK_EQ(b.size(), size_t{2});
    if (b.size() == 2) {
        CHECK(b[1].type == MdBlockType::Code);
        CHECK_EQ(b[1].code, std::string("int x = 1;\nint y"));
    }
    CHECK(ParseMarkdownBlocks("").empty());
    CHECK(ParseMarkdownBlocks("\n\n").empty());
    auto h = ParseMarkdownBlocks("#Kein Titel");
    CHECK(h.size() == 1 && h[0].type == MdBlockType::Paragraph);
}

int main() {
    TestInline();
    TestBlocks();
    TestStreamingCode();
    TEST_MAIN_END();
}
