#include <cstring>
#include "check.h"
#include "owui/i18n.h"
using namespace owui;

int main() {
    for (unsigned i = 0; i < static_cast<unsigned>(StrId::Count); ++i) {
        auto id = static_cast<StrId>(i);
        CHECK(std::strlen(Tr(id, UiLang::De)) > 0);
        CHECK(std::strlen(Tr(id, UiLang::En)) > 0);
    }
    SetUiLang(UiLang::En);
    CHECK_EQ(std::string(Tr(StrId::HoldToTalk)), std::string("Hold to talk"));
    SetUiLang(UiLang::De);
    CHECK_EQ(std::string(Tr(StrId::HoldToTalk)), std::string("Halten zum Sprechen"));
    CHECK(ParseUiLang("de-DE") == UiLang::De);
    CHECK(ParseUiLang("en-US") == UiLang::En);
    CHECK(ParseUiLang(nullptr) == UiLang::En);
    TEST_MAIN_END();
}
