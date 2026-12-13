// Wortvorschläge: Präfix, Umlaute, Großschreibung, Lernen, Speichern.
#include "owui/word_suggest.h"

#include <algorithm>
#include <string>
#include <vector>

#include "check.h"
#include "../fakes/fake_platform.h"

using namespace owui;

static bool Has(const std::vector<std::string>& v, const std::string& w) {
    return std::find(v.begin(), v.end(), w) != v.end();
}

static void TestWordBoundary() {
    CHECK_EQ(WordSuggest::WordStart("Ich bra"), size_t(4));
    CHECK_EQ(WordSuggest::WordStart("Ich "), size_t(4));
    CHECK_EQ(WordSuggest::WordStart("über"), size_t(0));
    CHECK_EQ(WordSuggest::WordStart("Hallo, wi"), size_t(7));
    CHECK_EQ(WordSuggest::Apply("Ich bra", "brauche"), std::string("Ich brauche "));
    CHECK_EQ(WordSuggest::Apply("", "Hallo"), std::string("Hallo "));
    CHECK_EQ(WordSuggest::Fold("Grüße"), std::string("grusse"));
    CHECK_EQ(WordSuggest::Fold("ÄÖÜ"), std::string("aou"));
}

static void TestBuiltIn() {
    WordSuggest w;
    w.SetLang(UiLang::De);
    auto s = w.Suggest("Ich bra");
    CHECK(!s.empty());
    CHECK(Has(s, "brauche"));
    CHECK(s.size() <= 3);
    // Umlaute ohne Punkte tippen
    s = w.Suggest("Das ist fu");
    CHECK(Has(s, "für"));
    s = w.Suggest("Das ist fur");
    CHECK(Has(s, "für"));
    // Satzanfang → groß
    s = w.Suggest("Wie ist das Wetter. we");
    CHECK(!s.empty());
    CHECK(s[0][0] >= 'A' && s[0][0] <= 'Z');
    s = w.Suggest("we");
    CHECK(!s.empty() && s[0][0] >= 'A' && s[0][0] <= 'Z');
    // mitten im Satz klein, Nomen bleiben groß
    s = w.Suggest("ich habe einen ter");
    CHECK(Has(s, "Termin"));
    s = w.Suggest("ich wei");
    CHECK(Has(s, "weiß"));
    // ohne Präfix, unbekanntes Wort davor, nichts gelernt: nichts
    CHECK(w.Suggest("Okay, ").empty());
    CHECK(w.Suggest("Zylinderkopf ").empty());
    CHECK(w.Suggest("").empty());
    // Englisch
    w.SetLang(UiLang::En);
    s = w.Suggest("I need some hel");
    CHECK(Has(s, "help"));
    CHECK(!Has(s, "hallo"));
    s = w.Suggest("I need some help");
    CHECK(s.empty() || s[0] != "Hallo");
    // Englisch eingestellt, deutsch getippt: deutsche Liste füllt auf
    s = w.Suggest("hal");
    CHECK(s.size() == 3);
    CHECK(Has(s, "Hallo") || Has(s, "Halb"));
}

static void TestLearn() {
    WordSuggest w;
    w.SetLang(UiLang::De);
    w.Learn("Wie wird das Wetter in Heidelberg?");
    w.Learn("Fahrplan nach Heidelberg bitte");
    CHECK(w.dirty());
    auto s = w.Suggest("Ich fahre nach Hei");
    CHECK(!s.empty() && s[0] == "Heidelberg");
    // gelernte Wörter vor der Liste
    w.Learn("Wetterdienst Wetterdienst");
    s = w.Suggest("der wet");
    CHECK(!s.empty() && s[0] == "Wetterdienst");
    // Satzanfang wird klein gemerkt, wenn die Liste das Wort klein kennt
    w.Learn("Bitte schnell.");
    w.Learn("Bitte jetzt.");
    s = w.Suggest("ganz bit");
    CHECK(Has(s, "bitte"));
    CHECK(!Has(s, "Bitte"));
    // ohne Präfix: oft benutzte eigene Wörter
    s = w.Suggest("Okay, ");
    CHECK(Has(s, "Heidelberg") || Has(s, "Wetterdienst") || Has(s, "Bitte"));
    // Satzzeichen, Zahlen, Einzelbuchstaben werden nicht gelernt
    size_t before = w.learned();
    w.Learn("a 1234 , !!");
    CHECK_EQ(w.learned(), before);
}

static void TestPersistAndLimit() {
    fake::FakeStorage st;
    WordSuggest w;
    w.Learn("Heidelberg Heidelberg Kiwix");
    w.Save(st);
    CHECK(!w.dirty());
    WordSuggest v;
    v.Load(st);
    CHECK_EQ(v.learned(), size_t(2));
    auto s = v.Suggest("nach hei");
    CHECK(!s.empty() && s[0] == "Heidelberg");
    // Obergrenze: seltene Wörter fallen weg, häufige bleiben
    v.Learn("Kiwix Kiwix Kiwix");
    for (int i = 0; i < 400; ++i) v.Learn("wort" + std::to_string(i) + "x");
    CHECK_EQ(v.learned(), WordSuggest::kMaxLearned);
    s = v.Suggest("ki");
    CHECK(!s.empty() && s[0] == "Kiwix");
    v.Save(st);
    WordSuggest u;
    u.Load(st);
    CHECK_EQ(u.learned(), WordSuggest::kMaxLearned);
    // kaputter Speicher
    st.Set("vocab", "::;;abc;x:0;gut:3");
    u.Load(st);
    CHECK_EQ(u.learned(), size_t(1));
}

static void TestNextWordAndTypos() {
    WordSuggest w;
    w.SetLang(UiLang::De);
    // eingebaute Wortfolgen
    auto s = w.Suggest("Wie wird das ");
    CHECK(!s.empty() && s[0] == "Wetter");
    s = w.Suggest("Guten ");
    CHECK(Has(s, "Morgen"));
    s = w.Suggest("Das ist. guten ");
    CHECK(Has(s, "Morgen"));
    // gelernte Wortfolgen gehen vor
    w.Learn("Wie wird das Training morgen? Wie wird das Training heute?");
    s = w.Suggest("wie wird das ");
    CHECK(!s.empty() && s[0] == "Training");
    CHECK(Has(s, "Wetter"));
    // Satzzeichen trennt Wortfolgen
    w.Learn("Ich komme. Morgen geht es los");
    s = w.Suggest("ich komme ");
    CHECK(!Has(s, "Morgen"));
    // Tippfehler
    s = w.Suggest("Das Wetetr");
    CHECK(Has(s, "Wetter"));
    s = w.Suggest("ich brauceh");
    CHECK(Has(s, "brauche"));
    s = w.Suggest("Nachrichetn");
    CHECK(Has(s, "Nachrichten"));
    s = w.Suggest("ab");  // zu kurz für Korrekturen, normale Vorschläge
    CHECK(s.size() <= 3);
    // vergessen
    CHECK(w.Forget("training"));
    s = w.Suggest("wie wird das ");
    CHECK(!Has(s, "Training"));
    CHECK(!w.Forget("gibtsnicht"));
    // Rundreise mit Wortfolgen
    fake::FakeStorage st;
    w.Learn("Kiwix suchen. Kiwix suchen");
    w.Save(st);
    WordSuggest v;
    v.Load(st);
    CHECK(v.pairs() == w.pairs());
    s = v.Suggest("Bitte kiwix ");
    CHECK(!s.empty() && s[0] == "suchen");
    auto list = v.Learned();
    CHECK(!list.empty() && list[0].second >= list.back().second);
    v.ForgetAll();
    CHECK(v.learned() == 0 && v.pairs() == 0 && v.dirty());
}

int main() {
    TestNextWordAndTypos();
    TestWordBoundary();
    TestBuiltIn();
    TestLearn();
    TestPersistAndLimit();
    TEST_MAIN_END();
}
