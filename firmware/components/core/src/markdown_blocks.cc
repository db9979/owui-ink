// SPDX-License-Identifier: MIT
#include "owui/markdown_blocks.h"
#include "owui/glyphs.h"

#include <cctype>

namespace owui {
namespace {

std::string_view TrimLeft(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    return s;
}
std::string_view Trim(std::string_view s) {
    s = TrimLeft(s);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}
size_t Indent(std::string_view line) {
    size_t n = 0;
    for (char c : line) {
        if (c == ' ') ++n;
        else if (c == '\t') n += 4;
        else break;
    }
    return n;
}
bool IsRule(std::string_view t) {
    if (t.size() < 3) return false;
    char c = t[0];
    if (c != '-' && c != '*' && c != '_') return false;
    for (char x : t)
        if (x != c && x != ' ') return false;
    return true;
}
bool IsTableSeparator(std::string_view t) {
    if (t.empty() || t.front() != '|') return false;
    for (char c : t)
        if (c != '|' && c != '-' && c != ':' && c != ' ') return false;
    return true;
}

void AddSpan(std::vector<MdSpan>& out, std::string text, bool b, bool i, bool c) {
    if (text.empty()) return;
    if (!out.empty() && out.back().bold == b && out.back().italic == i && out.back().code == c) {
        out.back().text += text;
        return;
    }
    out.push_back({std::move(text), b, i, c});
}

MdSpan Space() {
    MdSpan s;
    s.text = " ";
    return s;
}

}  // namespace

std::vector<MdSpan> ParseInline(std::string_view s) {
    std::vector<MdSpan> out;
    std::string cur;
    bool bold = false, italic = false;
    auto flush = [&] { AddSpan(out, std::move(cur), bold, italic, false); cur.clear(); };
    for (size_t i = 0; i < s.size();) {
        char c = s[i];
        if (c == '\\' && i + 1 < s.size() && std::ispunct(static_cast<unsigned char>(s[i + 1]))) {
            cur += s[i + 1];
            i += 2;
            continue;
        }
        if (c == '`') {
            size_t end = s.find('`', i + 1);
            if (end == std::string_view::npos) { cur += s.substr(i + 1); break; }  // offen (Streaming)
            flush();
            AddSpan(out, std::string(s.substr(i + 1, end - i - 1)), bold, italic, true);
            i = end + 1;
            continue;
        }
        if ((c == '*' || c == '_') && i + 1 < s.size() && s[i + 1] == c) {
            flush();
            bold = !bold;
            i += 2;
            continue;
        }
        if (c == '*') {
            // einzelnes * nur als Kursiv, wenn es an ein Wort grenzt (nicht "3 * 4")
            bool next_word = i + 1 < s.size() && s[i + 1] != ' ';
            bool prev_word = i > 0 && s[i - 1] != ' ';
            if ((!italic && next_word) || (italic && prev_word)) {
                flush();
                italic = !italic;
                ++i;
                continue;
            }
        }
        if (c == '!' && i + 1 < s.size() && s[i + 1] == '[') {
            // Bild mitten im Text: Alternativtext in Klammern
            size_t close = s.find("](", i + 2), end = close == std::string_view::npos ? close : s.find(')', close);
            if (end != std::string_view::npos) {
                std::string alt(s.substr(i + 2, close - i - 2));
                cur += "[" + (alt.empty() ? std::string("Bild") : alt) + "]";
                i = end + 1;
                continue;
            }
        }
        if (c == '[') {
            size_t close = s.find("](", i + 1);
            size_t nl = s.find('[', i + 1);
            if (close != std::string_view::npos && (nl == std::string_view::npos || nl > close)) {
                size_t end = s.find(')', close);
                if (end != std::string_view::npos) {
                    std::string_view label = s.substr(i + 1, close - i - 1);
                    for (auto& sp : ParseInline(label)) {  // Linktext kann selbst formatiert sein
                        flush();
                        AddSpan(out, sp.text, bold || sp.bold, italic || sp.italic, sp.code);
                    }
                    i = end + 1;
                    continue;
                }
            }
        }
        if (c == '<') {  // einfache HTML-Reste
            if (s.substr(i, 4) == "<br>" || s.substr(i, 5) == "<br/>" || s.substr(i, 6) == "<br />") {
                cur += '\n';
                i = s.find('>', i) + 1;
                continue;
            }
        }
        cur += c;
        ++i;
    }
    flush();
    // Emojis: nur zeichnen, was die Schriften können; Variantenzeichen/ZWJ/Hauttöne weg (sonst leere Kästchen)
    std::vector<MdSpan> clean;
    clean.reserve(out.size());
    for (auto& sp : out) {
        sp.text = CleanGlyphs(sp.text);
        if (!sp.text.empty()) clean.push_back(std::move(sp));
    }
    return clean;
}

std::vector<MdBlock> ParseMarkdownBlocks(std::string_view md) {
    std::vector<MdBlock> out;
    std::string para;
    auto flush_para = [&] {
        if (para.empty()) return;
        MdBlock b;
        b.type = MdBlockType::Paragraph;
        b.spans = ParseInline(para);
        out.push_back(std::move(b));
        para.clear();
    };
    bool in_code = false;
    size_t table_run = 0;  // Tabellenzeilen am Stück (die erste vor |---| ist die Kopfzeile)
    std::string code;
    size_t pos = 0;
    while (pos <= md.size()) {
        size_t nl = md.find('\n', pos);
        std::string_view raw = md.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
        pos = nl == std::string_view::npos ? md.size() + 1 : nl + 1;
        if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);
        std::string_view t = Trim(raw);

        if (t.substr(0, 3) == "```" || t.substr(0, 3) == "~~~") {
            if (in_code) {
                MdBlock b;
                b.type = MdBlockType::Code;
                if (!code.empty() && code.back() == '\n') code.pop_back();
                b.code = std::move(code);
                out.push_back(std::move(b));
                code.clear();
                in_code = false;
            } else {
                flush_para();
                in_code = true;
            }
            continue;
        }
        if (in_code) {
            code.append(raw).append("\n");
            continue;
        }
        if (t.empty() || t[0] != '|') table_run = 0;
        if (t.empty()) { flush_para(); continue; }

        if (t[0] == '#') {
            size_t lvl = 0;
            while (lvl < t.size() && t[lvl] == '#') ++lvl;
            if (lvl <= 6 && (lvl == t.size() || t[lvl] == ' ')) {
                flush_para();
                MdBlock b;
                b.type = MdBlockType::Heading;
                b.level = static_cast<int>(lvl);
                std::string_view h = Trim(t.substr(lvl));
                while (!h.empty() && h.back() == '#') h.remove_suffix(1);  // "## Titel ##"
                b.spans = ParseInline(Trim(h));
                out.push_back(std::move(b));
                continue;
            }
        }
        if (IsRule(t)) {
            flush_para();
            MdBlock r;
            r.type = MdBlockType::Rule;
            out.push_back(std::move(r));
            continue;
        }
        if (t.size() > 4 && t.substr(0, 2) == "![" && t.back() == ')') {
            size_t close = t.find("](");
            if (close != std::string_view::npos && t.find(')', close) == t.size() - 1) {
                flush_para();
                MdBlock b;
                b.type = MdBlockType::Image;
                b.alt = std::string(t.substr(2, close - 2));
                std::string_view url = t.substr(close + 2, t.size() - close - 3);
                if (size_t sp = url.find(' '); sp != std::string_view::npos) url = url.substr(0, sp);  // Titel
                if (url.size() >= 2 && url.front() == '<' && url.back() == '>') url = url.substr(1, url.size() - 2);
                b.code = std::string(url);
                out.push_back(std::move(b));
                continue;
            }
        }
        if (t[0] == '>') {
            flush_para();
            MdBlock b;
            b.type = MdBlockType::Quote;
            b.spans = ParseInline(Trim(t.substr(1)));
            if (!out.empty() && out.back().type == MdBlockType::Quote) {  // mehrzeiliges Zitat
                out.back().spans.push_back(Space());
                for (auto& s : b.spans) out.back().spans.push_back(s);
            } else {
                out.push_back(std::move(b));
            }
            continue;
        }
        if (t[0] == '|') {
            flush_para();
            if (IsTableSeparator(t)) {  // die Zeile davor ist die Kopfzeile
                if (table_run == 1) out.back().table_head = true;
                continue;
            }
            std::vector<std::vector<MdSpan>> cell_spans;
            std::string row;
            std::string_view cells = t.substr(1);
            if (!cells.empty() && cells.back() == '|') cells.remove_suffix(1);
            size_t start = 0;
            while (start <= cells.size()) {
                size_t bar = cells.find('|', start);
                std::string_view cell = Trim(cells.substr(start, bar == std::string_view::npos ? bar : bar - start));
                if (!row.empty()) row += "  ·  ";
                row.append(cell);
                cell_spans.push_back(ParseInline(cell));
                if (bar == std::string_view::npos) break;
                start = bar + 1;
            }
            MdBlock b;
            b.type = MdBlockType::TableRow;
            b.spans = ParseInline(row);
            b.cells = std::move(cell_spans);
            ++table_run;
            out.push_back(std::move(b));
            continue;
        }
        // Listen: "- ", "* ", "+ ", "1. ", "1) "
        {
            size_t ind = Indent(raw);
            std::string marker;
            size_t skip = 0;
            if ((t[0] == '-' || t[0] == '*' || t[0] == '+') && t.size() > 1 && t[1] == ' ') {
                marker = "•";
                skip = 2;
            } else {
                size_t d = 0;
                while (d < t.size() && d < 3 && std::isdigit(static_cast<unsigned char>(t[d]))) ++d;
                if (d > 0 && d + 1 < t.size() && (t[d] == '.' || t[d] == ')') && t[d + 1] == ' ') {
                    marker = std::string(t.substr(0, d)) + ".";
                    skip = d + 2;
                }
            }
            if (!marker.empty()) {
                flush_para();
                MdBlock b;
                b.type = MdBlockType::ListItem;
                b.level = static_cast<int>(ind / 2 > 3 ? 3 : ind / 2);
                b.marker = marker;
                b.spans = ParseInline(Trim(t.substr(skip)));
                out.push_back(std::move(b));
                continue;
            }
            // Fortsetzungszeile eines Listenpunkts (eingerückt, direkt darunter)
            if (ind >= 2 && para.empty() && !out.empty() && out.back().type == MdBlockType::ListItem) {
                out.back().spans.push_back(Space());
                for (auto& s : ParseInline(t)) out.back().spans.push_back(s);
                continue;
            }
        }
        if (!para.empty()) para += ' ';
        para.append(t);
    }
    if (in_code) {  // Streaming: Codeblock noch offen
        MdBlock b;
        b.type = MdBlockType::Code;
        if (!code.empty() && code.back() == '\n') code.pop_back();
        b.code = std::move(code);
        out.push_back(std::move(b));
    }
    flush_para();
    return out;
}

}  // namespace owui
