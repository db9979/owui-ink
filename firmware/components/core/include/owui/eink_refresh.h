// SPDX-License-Identifier: MIT
// E-Ink-Refresh-Planer: entscheidet, wie geänderte Bereiche auf das Panel kommen.
//  Fast    – schnelle Waveform (DU/A2): Tastendruck, Statuszeile, Streaming-Text. ~120–250 ms, etwas Ghosting.
//  Quality – 16 Graustufen (GC16) nur für den Bereich: Bilder, fertige Seite.
//  Full    – ganzer Bildschirm mit Blinken: Seitenwechsel, Screenwechsel, Ghosting entfernen.
// Rein logisch; der Display-Treiber (Gerät) bzw. der Simulator führt die Pläne aus.
#pragma once
#include <vector>

namespace owui {

enum class RefreshMode { Fast, Quality, Full };

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    int area() const { return w * h; }
    bool empty() const { return w <= 0 || h <= 0; }
};

class RefreshPlanner {
public:
    struct Config {
        int width = 684, height = 1216;
        int fast_limit = 24;          // danach einmal Full, um Ghosting zu löschen
        int full_area_percent = 60;   // Quality-Fläche darüber → gleich Full
        int merge_gap = 24;           // nahe Bereiche gleicher Art zusammenfassen (weniger Panel-Zyklen)
    };
    struct Op {
        Rect rect;
        RefreshMode mode;
    };

    RefreshPlanner() = default;
    explicit RefreshPlanner(Config c) : cfg_(c) {}

    void Invalidate(Rect r, RefreshMode mode);
    void RequestFull() { full_requested_ = true; }
    // Am Ende eines Render-Durchlaufs: liefert die Panel-Operationen und leert die Liste.
    std::vector<Op> Plan();
    // Ruhephase (z. B. Antwort fertig): offenes Ghosting mit einem Quality-Refresh der betroffenen Fläche aufräumen.
    std::vector<Op> Settle();

    int fast_count() const { return fast_count_; }

private:
    Rect Clip(Rect r) const;
    static Rect Union(Rect a, Rect b);
    bool Near(Rect a, Rect b) const;
    void Merge(std::vector<Rect>& rs) const;

    Config cfg_;
    std::vector<Rect> fast_, quality_;
    Rect ghost_;  // Fläche, die seit dem letzten sauberen Refresh nur schnell aktualisiert wurde
    bool full_requested_ = false;
    int fast_count_ = 0;
};

}  // namespace owui
