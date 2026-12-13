#include <vector>
#include "check.h"
#include "owui/sse_parser.h"
using namespace owui;

int main() {
    std::vector<SseEvent> ev;
    SseParser p([&](const SseEvent& e) { ev.push_back(e); });

    // OpenAI-Stil, in willkürliche Stücke zerteilt, mit CRLF
    std::string stream =
        ": keep-alive\r\n\r\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"Hal\"}}]}\r\n\r\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"lo\"}}]}\n\n"
        "event: status\ndata: zeile1\ndata: zeile2\nid: 7\n\n"
        "data: [DONE]\n\n";
    for (size_t i = 0; i < stream.size(); i += 3) p.Feed(std::string_view(stream).substr(i, 3));

    CHECK_EQ(ev.size(), size_t(4));
    CHECK_EQ(ev[0].data, std::string("{\"choices\":[{\"delta\":{\"content\":\"Hal\"}}]}"));
    CHECK_EQ(ev[2].event, std::string("status"));
    CHECK_EQ(ev[2].data, std::string("zeile1\nzeile2"));
    CHECK_EQ(ev[2].id, std::string("7"));
    CHECK_EQ(ev[3].data, std::string("[DONE]"));

    // CR allein als Zeilenende, und CR/LF über Chunk-Grenze
    ev.clear();
    p.Feed("data: a\r");
    p.Feed("\ndata: b\r\r");
    CHECK_EQ(ev.size(), size_t(1));
    CHECK_EQ(ev[0].data, std::string("a\nb"));

    // Finish ohne abschließende Leerzeile
    ev.clear();
    p.Feed("data: rest");
    CHECK_EQ(ev.size(), size_t(0));
    p.Finish();
    CHECK_EQ(ev.size(), size_t(1));
    CHECK_EQ(ev[0].data, std::string("rest"));

    // Reset verwirft Angefangenes
    ev.clear();
    p.Feed("data: halb");
    p.Reset();
    p.Feed("\n\n");
    CHECK_EQ(ev.size(), size_t(0));

    // Überlange Zeilen werden verworfen, danach geht es normal weiter
    ev.clear();
    p.Feed("data: " + std::string(SseParser::kMaxLine + 10, 'x') + "\n");
    p.Feed("data: ok\n\n");
    CHECK_EQ(ev.size(), size_t(1));
    CHECK_EQ(ev[0].data, std::string("ok"));

    TEST_MAIN_END();
}
