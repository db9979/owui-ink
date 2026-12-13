#include "owui/stream_filter.h"

#include "check.h"

using namespace owui;

static std::string FeedAll(StreamTagFilter& f, std::initializer_list<const char*> parts) {
    std::string out;
    for (const char* p : parts) out += f.Feed(p);
    return out + f.Finish();
}

static void TestToolCallHidden() {
    StreamTagFilter f;
    CHECK_EQ(FeedAll(f, {"<tool_call> <function=kiwix_suchen> <parameter=suchbegriff> Frauenkirche Dresden "
                         "</parameter> </function> </tool_call>"}),
             std::string(""));
    StreamTagFilter g;
    CHECK_EQ(FeedAll(g, {"Vorher ", "<tool_", "call>{\"a\":1}</tool", "_call>", " nachher"}),
             std::string("Vorher  nachher"));
}

static void TestOtherToolFormats() {
    StreamTagFilter f;
    CHECK_EQ(FeedAll(f, {"Ich hole dir die Wetterdaten.\n<tool> <tool_name>wetter</tool_name> </tool>"}),
             std::string("Ich hole dir die Wetterdaten.\n"));
    StreamTagFilter g;
    CHECK_EQ(FeedAll(g, {"A<function_calls><invoke name=\"x\"/></function_calls>B"}), std::string("AB"));
    StreamTagFilter h;
    CHECK_EQ(FeedAll(h, {"<toolbox> bleibt"}), std::string("<toolbox> bleibt"));  // nur ganze Namen
}

static void TestThinkAcrossChunks() {
    StreamTagFilter f;
    std::string out = f.Feed("<thi");
    CHECK_EQ(out, std::string(""));
    out += f.Feed("nk>Ich überlege…</th");
    CHECK(f.inside());
    out += f.Feed("ink>Antwort.");
    out += f.Finish();
    CHECK_EQ(out, std::string("Antwort."));
}

static void TestDetailsNested() {
    std::string t = "<details type=\"tool_calls\" done=\"true\"><summary>Werkzeug</summary>"
                    "<details><summary>x</summary>inner</details>Ergebnis</details>\n\nDie Frauenkirche ist schön.";
    CHECK_EQ(StripHiddenBlocks(t), std::string("Die Frauenkirche ist schön."));
}

static void TestNormalTextPassesImmediately() {
    StreamTagFilter f;
    CHECK_EQ(f.Feed("Wenn a < b gilt"), std::string("Wenn a < b gilt"));
    CHECK_EQ(f.Feed("<br>Zeile <b>fett</b>"), std::string("<br>Zeile <b>fett</b>"));
    CHECK_EQ(f.Feed("x <3 y"), std::string("x <3 y"));
    CHECK_EQ(f.Feed("Ende <de"), std::string("Ende "));  // könnte <details> werden
    CHECK_EQ(f.Feed("r Satz"), std::string("<der Satz"));
}

static void TestUnclosedBlockStaysHidden() {
    StreamTagFilter f;
    CHECK_EQ(FeedAll(f, {"Hallo <think>endlos"}), std::string("Hallo "));
}

int main() {
    TestToolCallHidden();
    TestOtherToolFormats();
    TestThinkAcrossChunks();
    TestDetailsNested();
    TestNormalTextPassesImmediately();
    TestUnclosedBlockStaysHidden();
    TEST_MAIN_END();
}
