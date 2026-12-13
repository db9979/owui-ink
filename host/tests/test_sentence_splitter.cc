#include <vector>
#include "check.h"
#include "owui/sentence_splitter.h"
using namespace owui;

static std::vector<std::string> Run(Lang lang, const std::string& text, size_t step = 2) {
    std::vector<std::string> out;
    SentenceSplitter s(lang, [&](const std::string& x) { out.push_back(x); });
    for (size_t i = 0; i < text.size(); i += step) s.Feed(std::string_view(text).substr(i, step));
    s.Flush();
    return out;
}

int main() {
    // Grundfall + Abkürzung + Datum
    auto a = Run(Lang::De, "Morgen wird es regnerisch, z. B. ab 15 Uhr. Am 14. Dezember wird es kalt! Nimm eine Jacke mit.");
    CHECK_EQ(a.size(), size_t(3));
    CHECK_EQ(a[0], std::string("Morgen wird es regnerisch, z. B. ab 15 Uhr."));
    CHECK_EQ(a[1], std::string("Am 14. Dezember wird es kalt!"));
    CHECK_EQ(a[2], std::string("Nimm eine Jacke mit."));

    // Markdown wird bereinigt, Zitatmarker und Bilder entfernt
    auto b = Run(Lang::De, "## Dein Tag\n\n- **10:00** Team-Call [1]\n- 13:30 Zahnarzt\n\n![Karte](/api/v1/files/x/content)\nSiehe [Wetter](https://wetter.de) für Details.");
    CHECK(!b.empty());
    std::string all;
    for (auto& x : b) all += x + "|";
    CHECK(all.find("**") == std::string::npos);
    CHECK(all.find("[1]") == std::string::npos);
    CHECK(all.find("api/v1") == std::string::npos);
    CHECK(all.find("Siehe Wetter für Details.") != std::string::npos);
    CHECK(all.find("Dein Tag") != std::string::npos);

    // Codeblöcke werden einmal angekündigt und nicht vorgelesen
    auto c = Run(Lang::De, "Hier ist das Skript:\n```python\nprint('hallo. welt.')\n```\nDanach einfach ausführen.");
    std::string call;
    for (auto& x : c) call += x + "|";
    CHECK(call.find("Codeblock ausgelassen.") != std::string::npos);
    CHECK(call.find("print") == std::string::npos);
    CHECK(call.find("Danach einfach ausführen.") != std::string::npos);

    // Englisch: Abkürzungen, Dezimalzahlen
    auto d = Run(Lang::En, "It costs 3.50 dollars, e.g. at the shop. Mr. Smith agrees. Done");
    CHECK_EQ(d.size(), size_t(2));
    CHECK_EQ(d[0], std::string("It costs 3.50 dollars, e.g. at the shop."));
    CHECK_EQ(d[1], std::string("Mr. Smith agrees. Done"));  // kurzer Rest wird angehängt

    // Erster Satz darf kurz sein (schnelle erste Sprachausgabe), spätere kurze werden zusammengelegt
    auto e = Run(Lang::De, "Gern! Ja. Nein. Das ist ein längerer Satz mit Inhalt.");
    CHECK_EQ(e.size(), size_t(2));
    CHECK_EQ(e[0], std::string("Gern! Ja."));
    CHECK_EQ(e[1], std::string("Nein. Das ist ein längerer Satz mit Inhalt."));

    // Token-weise Zufuhr ergibt dasselbe wie Block-Zufuhr
    std::string t = "Erster Satz ist hier. Zweiter Satz folgt jetzt. Dritter.";
    CHECK(Run(Lang::De, t, 1) == Run(Lang::De, t, 1000));

    // Langer erster Satz: Anfang schon am Komma vorlesen (nicht bei "3,5"), danach wieder ganze Sätze
    auto f = Run(Lang::De, "Der Himmel ist blau wegen der Rayleigh-Streuung des Sonnenlichts, die kurze Wellen "
                           "mit 3,5-facher Stärke streut, sodass Blau überwiegt. Abends ist der Weg länger, "
                           "deshalb wird er rot.");
    CHECK_EQ(f.size(), size_t(3));
    CHECK_EQ(f[0], std::string("Der Himmel ist blau wegen der Rayleigh-Streuung des Sonnenlichts,"));
    CHECK_EQ(f[1], std::string("die kurze Wellen mit 3,5-facher Stärke streut, sodass Blau überwiegt."));
    CHECK_EQ(f[2], std::string("Abends ist der Weg länger, deshalb wird er rot."));
    auto g = Run(Lang::De, "Kurz und knapp, gut. Danach geht es weiter mit einem langen Satz.");
    CHECK_EQ(g[0], std::string("Kurz und knapp, gut."));  // Komma vor 40 Zeichen: nicht trennen
    auto h = Run(Lang::De, "Das ist eine längere Einleitung ohne Komma \xE2\x80\x93 und dann der Rest des Satzes.");
    CHECK_EQ(h.size(), size_t(2));
    std::string t2 = "Das hier ist ein ziemlich langer Anfang eines Satzes, der weitergeht. Und noch einer.";
    CHECK(Run(Lang::De, t2, 1) == Run(Lang::De, t2, 1000));

    TEST_MAIN_END();
}
