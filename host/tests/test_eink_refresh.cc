#include "owui/eink_refresh.h"

#include "check.h"

using namespace owui;

static void TestMergeAndModes() {
    RefreshPlanner p;
    p.Invalidate({20, 100, 300, 30}, RefreshMode::Fast);
    p.Invalidate({20, 140, 300, 30}, RefreshMode::Fast);   // nah → zusammen
    p.Invalidate({20, 900, 100, 40}, RefreshMode::Fast);   // weit weg → eigener Bereich
    p.Invalidate({0, 0, 684, 56}, RefreshMode::Quality);
    auto ops = p.Plan();
    CHECK_EQ(ops.size(), size_t{3});
    if (ops.size() == 3) {
        int fast = 0, quality = 0;
        for (auto& o : ops) {
            fast += o.mode == RefreshMode::Fast;
            quality += o.mode == RefreshMode::Quality;
            if (o.mode == RefreshMode::Fast && o.rect.y == 100) CHECK_EQ(o.rect.h, 70);
        }
        CHECK_EQ(fast, 2);
        CHECK_EQ(quality, 1);
    }
    CHECK(p.Plan().empty());
}

static void TestFastInsideQualityDropped() {
    RefreshPlanner p;
    p.Invalidate({0, 200, 684, 400}, RefreshMode::Quality);
    p.Invalidate({50, 300, 100, 20}, RefreshMode::Fast);
    auto ops = p.Plan();
    CHECK_EQ(ops.size(), size_t{1});
    CHECK(ops[0].mode == RefreshMode::Quality);
}

static void TestFullTriggers() {
    RefreshPlanner p;
    p.RequestFull();
    p.Invalidate({0, 0, 10, 10}, RefreshMode::Fast);
    auto ops = p.Plan();
    CHECK(ops.size() == 1 && ops[0].mode == RefreshMode::Full);

    p.Invalidate({0, 0, 684, 900}, RefreshMode::Quality);  // > 60 % der Fläche
    ops = p.Plan();
    CHECK(ops.size() == 1 && ops[0].mode == RefreshMode::Full);

    RefreshPlanner::Config c;
    c.fast_limit = 3;
    RefreshPlanner q(c);
    for (int i = 0; i < 3; ++i) {
        q.Invalidate({0, i * 100, 50, 20}, RefreshMode::Fast);
        CHECK(q.Plan()[0].mode == RefreshMode::Fast);
    }
    q.Invalidate({0, 0, 50, 20}, RefreshMode::Fast);
    CHECK(q.Plan()[0].mode == RefreshMode::Full);  // Ghosting löschen
    CHECK_EQ(q.fast_count(), 0);

    p.Invalidate({-50, 1200, 100, 100}, RefreshMode::Fast);  // wird auf den Bildschirm beschnitten
    ops = p.Plan();
    CHECK(ops.size() == 1 && ops[0].rect.x == 0 && ops[0].rect.h == 16);
}

static void TestSettle() {
    RefreshPlanner p;
    CHECK(p.Settle().empty());
    p.Invalidate({20, 300, 600, 30}, RefreshMode::Fast);
    p.Plan();
    p.Invalidate({20, 340, 600, 30}, RefreshMode::Fast);
    p.Plan();
    auto ops = p.Settle();
    CHECK(ops.size() == 1 && ops[0].mode == RefreshMode::Quality);
    CHECK(ops[0].rect.y == 300 && ops[0].rect.h == 70);
    CHECK(p.Settle().empty());
}

int main() {
    TestMergeAndModes();
    TestFastInsideQualityDropped();
    TestFullTriggers();
    TestSettle();
    TEST_MAIN_END();
}
