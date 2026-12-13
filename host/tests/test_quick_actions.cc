// Schnellstart-Kacheln: Einlesen, Grenzen, Rundreise, Vorgaben.
#include "owui/quick_actions.h"

#include "owui/i18n.h"
#include "check.h"

using namespace owui;

int main() {
    auto q = ParseQuickActions(R"({"actions":[
        {"label":"Nachrichten","prompt":"Was gibt es Neues?","web":true},
        {"label":"","prompt":"Nur Frage"},
        {"label":"Leer","prompt":"   "},
        {"label":"Übersetzen","prompt":"Übersetze: ","edit":true},
        {"prompt":42},
        "kein Objekt"]})");
    CHECK_EQ(q.size(), size_t{3});
    if (q.size() == 3) {
        CHECK(q[0].web && !q[0].edit);
        CHECK_EQ(q[1].label, std::string("Nur Frage"));      // Name aus der Frage
        CHECK(q[2].edit);
        CHECK_EQ(q[2].prompt, std::string("Übersetze:"));    // Leerzeichen am Rand weg
    }
    // Nacktes Feld, Höchstzahl, lange Namen ohne zerteilte Umlaute
    std::string many = "[";
    for (int i = 0; i < 12; ++i) many += std::string(i ? "," : "") + R"({"label":"ääääääääääääääääääääääääää","prompt":"x"})";
    many += "]";
    auto m = ParseQuickActions(many);
    CHECK_EQ(m.size(), kMaxQuickActions);
    CHECK(m[0].label.size() <= 40 && m[0].label.size() % 2 == 0);
    // Rundreise
    auto back = ParseQuickActions(SerializeQuickActions(q));
    CHECK_EQ(back.size(), q.size());
    if (back.size() == 3) CHECK(back[0].label == "Nachrichten" && back[0].web && back[2].edit);
    // Kaputtes JSON → leer
    CHECK(ParseQuickActions("{nope").empty());
    // Vorgaben je Sprache
    SetUiLang(UiLang::De);
    auto d = DefaultQuickActions();
    CHECK(!d.empty() && d[0].label == "Nachrichten" && d[0].web);
    SetUiLang(UiLang::En);
    CHECK_EQ(DefaultQuickActions()[0].label, std::string("News"));
    TEST_MAIN_END();
}
