#include "owui/glyphs.h"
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
    CHECK(b[8].table_head && !b[9].table_head);
    CHECK_EQ(b[8].cells.size(), size_t{2});
    CHECK_EQ(b[9].cells.size(), size_t{2});
    if (b[9].cells.size() == 2) CHECK_EQ(Flat(b[9].cells[1]), std::string("Sonne"));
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

static void TestTablesAndEmoji() {
    // Tabelle ohne Kopfzeile, Zellen mit Auszeichnung, zweite Tabelle mit Kopf
    auto t = ParseMarkdownBlocks("| **09:00** | Standup | – |\n| 10:00 | Review | Raum 2 |\n\n| A | B |\n|:--|--:|\n| 1 | 2 |");
    CHECK_EQ(t.size(), size_t{4});
    if (t.size() == 4) {
        CHECK(!t[0].table_head && !t[1].table_head && t[2].table_head && !t[3].table_head);
        CHECK_EQ(t[0].cells.size(), size_t{3});
        if (t[0].cells.size() == 3) {
            CHECK_EQ(Flat(t[0].cells[0]), std::string("<b>09:00</b>"));
            CHECK_EQ(Flat(t[0].cells[2]), std::string("–"));
        }
    }
    // Emojis: Variantenzeichen, ZWJ, Hauttöne weg; bekannte bleiben; unbekannte fallen weg; Umlaute bleiben
    CHECK_EQ(CleanGlyphs("🌤️ Wetter"), std::string("🌤 Wetter"));
    CHECK_EQ(CleanGlyphs("👍🏽 gut"), std::string("👍 gut"));
    CHECK_EQ(CleanGlyphs("👨‍👩‍👧"), std::string("👨👩👧"));
    CHECK_EQ(CleanGlyphs("Grüße ✅ ⏱ →"), std::string("Grüße ✅ ⏱ →"));
    CHECK_EQ(CleanGlyphs("1️⃣ Punkt"), std::string("1 Punkt"));
    CHECK_EQ(CleanGlyphs("a \xF0\x9F\xA9\xBD b"), std::string("a b"));  // U+1FA7D (zu neu für die Schrift)
    CHECK_EQ(CleanGlyphs("Größe 5 €"), std::string("Größe 5 €"));
    CHECK_EQ(CleanGlyphs("kaputt \xFF ok"), std::string("kaputt \xFF ok"));
    auto h = ParseMarkdownBlocks("## 📅 Termine heute");
    CHECK(h.size() == 1 && Flat(h[0].spans) == "📅 Termine heute");
    // Vorlesen: Emojis und Pfeile gar nicht
    CHECK_EQ(StripEmoji("🌤️ Heiter, 12 °C → morgen ☔"), std::string("Heiter, 12 °C morgen "));
}

int main() {
    TestInline();
    TestTablesAndEmoji();
    TestBlocks();
    TestStreamingCode();
    TEST_MAIN_END();
}
