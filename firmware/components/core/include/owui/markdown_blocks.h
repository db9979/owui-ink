// SPDX-License-Identifier: MIT
// Zerlegt Markdown-Antworten in Blöcke für die E-Ink-Darstellung (ohne Grafikbibliothek, host-testbar).
// Robust gegen halbfertigen Text während des Streamings (offene Codeblöcke, offene **).
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace owui {

struct MdSpan {
    std::string text;
    bool bold = false;
    bool italic = false;
    bool code = false;
};

enum class MdBlockType { Paragraph, Heading, ListItem, Code, Quote, Rule, Image, TableRow };

struct MdBlock {
    MdBlockType type = MdBlockType::Paragraph;
    int level = 0;            // Überschrift 1–6 bzw. Einrückung der Liste (0, 1, 2 …)
    std::string marker;       // Liste: "•" oder "3."
    std::vector<MdSpan> spans;
    std::string code;         // Code: Inhalt; Image: URL
    std::string alt;          // Image: Alternativtext
    // TableRow: Zellen einzeln (spans enthält die Zeile mit „ · “ verbunden, für Vorlesen und Vorschauen);
    // table_head: Kopfzeile (die Zeile vor |---|). Aufeinanderfolgende TableRow-Blöcke bilden eine Tabelle.
    std::vector<std::vector<MdSpan>> cells;
    bool table_head = false;
};

std::vector<MdBlock> ParseMarkdownBlocks(std::string_view md);

// Inline-Auszeichnung eines Textstücks (**fett**, *kursiv*, `code`, [Link](url) → Linktext).
// Der Text läuft durch CleanGlyphs (owui/glyphs.h): keine leeren Kästchen für unbekannte Emojis.
std::vector<MdSpan> ParseInline(std::string_view text);

}  // namespace owui
