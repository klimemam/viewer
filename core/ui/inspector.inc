// core/main.cpp から #include される断片。単独ではコンパイルしない。担当: ImageView/compare
// The A/B legend, on its own row BENEATH the plot. It used to be a filled box
// pinned inside the plot rect, top right, where it covered the data it was
// explaining: on a narrow panel it took roughly half the plot width, and any
// distribution with its peak on the right disappeared behind it. (The union
// range default makes that rarer; it does not make a box that hides data
// right.) One line, left to right, like everything else in these panels, at
// the cost of one text row - which the layouts reserve whether or not compare
// is on, so turning it on never moves the plot out from under the cursor.
//
// The swatches show a SAMPLE of each stroke - A's neutral ink, B's tint -
// because a text-only "A" and "B" leaves the reader matching words to lines.
// A is the neutral ink every plot draws in; B carries the blue tint it is
// actually drawn with (a mono series would otherwise give both sides the same
// grey). Names are elided from the FRONT: the tail is what tells two captures
// apart. They come from abDocLabel, so two stacks of one series do not both
// read "frame_000.npy".
// The ink B is drawn in when it shares a plot with A. Two curves of the same
// hue need one difference the eye can take in without tracing either of them;
// a dash pattern is not it, because a profile dense enough to matter turns
// dashes into a solid line at one zoom and into a broken curve at the next.
// Lifting toward white keeps the plane identity (R stays red) and separates
// the sides by weight, which survives decimation.
static const ImU32 AB_B_INK = IM_COL32(120, 190, 255, 230);   // the mono case, and the legend
static ImU32 abLiftInk(ImU32 c, float t) {
    int r = (int)( c        & 0xFF), g = (int)((c >> 8) & 0xFF);
    int b = (int)((c >> 16) & 0xFF), a = (int)((c >> 24) & 0xFF);
    auto up = [&](int v) { return v + (int)((255 - v) * t); };
    return IM_COL32(up(r), up(g), up(b), a);
}

static float abLegendSw()  { return 24 * app.uiScale; }
static float abLegendGap() { return 6 * app.uiScale; }
static std::string abLegendText(const char* side, const std::string& name) {
    return std::string(side) + ": " + elideFront(name, 26);
}
static float abLegendEntryW(const char* side, const std::string& name, bool stale) {
    float w = abLegendSw() + abLegendGap() +
              ImGui::CalcTextSize(abLegendText(side, name).c_str()).x;
    if (stale) w += abLegendGap() + ImGui::CalcTextSize(AB_STALE_TOKEN).x;
    return w;
}
// Too narrow for both entries side by side: stack them rather than clip one.
static bool abLegendOneLine(const std::string& aName, const std::string& bName, bool bStale) {
    return abLegendEntryW("A", aName, false) + 18 * app.uiScale +
           abLegendEntryW("B", bName, bStale) <= ImGui::GetContentRegionAvail().x;
}
static float abLegendH(const std::string& aName, const std::string& bName, bool bStale) {
    return ImGui::GetTextLineHeightWithSpacing() *
           (abLegendOneLine(aName, bName, bStale) ? 1.0f : 2.0f);
}
static void drawABLegendRow(const std::string& aName, const std::string& bName,
                            bool bStale = false) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float s = app.uiScale, fh = ImGui::GetFontSize();
    const float sw = abLegendSw(), gap = abLegendGap(), sep = 18 * s;
    const ImU32 ink = IM_COL32(215, 222, 228, 255);
    const ImU32 inkB = IM_COL32(120, 190, 255, 255);
    const bool one = abLegendOneLine(aName, bName, bStale);
    const float lineAdvance = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const std::string la = abLegendText("A", aName), lb = abLegendText("B", bName);
    dl->AddLine(ImVec2(p.x, p.y + fh * 0.5f), ImVec2(p.x + sw, p.y + fh * 0.5f), ink, 1.6f);
    dl->AddText(ImVec2(p.x + sw + gap, p.y), ink, la.c_str());
    const float bx = one ? p.x + abLegendEntryW("A", aName, false) + sep : p.x;
    const float by = one ? p.y : p.y + lineAdvance;
    dl->AddLine(ImVec2(bx, by + fh * 0.5f), ImVec2(bx + sw, by + fh * 0.5f), inkB, 1.6f);
    dl->AddText(ImVec2(bx + sw + gap, by), ink, lb.c_str());
    if (bStale)
        dl->AddText(ImVec2(bx + sw + gap + ImGui::CalcTextSize(lb.c_str()).x + gap, by),
                    AB_AMBER32, AB_STALE_TOKEN);
    // consume exactly what abLegendH promised (ImGui adds one ItemSpacing after)
    ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x,
                        one ? ImGui::GetTextLineHeight()
                            : ImGui::GetTextLineHeight() + lineAdvance));
}

// The ink each compare slot is stroked in when they share one plot - Temporal's
// chart and the Histogram overlay both. A, B and
// the extras are SLOTS, not CFA planes, so hue is free here - the iron rule is
// about mixing planes inside a statistic, and the per-frame mean is a pooled
// level that says so on its axis. A keeps the neutral green every plot draws
// in and B keeps the blue the shared legend flies, so nothing that already
// reads as A or B changes colour when a C appears.
static ImU32 slotInk(size_t i) {
    static const ImU32 INK[] = {
        IM_COL32(105, 220, 130, 255),   // A
        IM_COL32(120, 190, 255, 230),   // B - AB_B_INK
        IM_COL32(245, 170,  90, 255),   // C
        IM_COL32(205, 140, 245, 255),   // D
        IM_COL32(235, 225, 110, 255),   // E
        IM_COL32(120, 225, 225, 255),   // F
        IM_COL32(245, 130, 160, 255),   // G
    };
    return INK[i % (sizeof INK / sizeof INK[0])];
}
// How many slots the palette can tell APART. The modulo above wraps, so slot H
// comes back in A's green: two curves the same colour on one chart is the panel
// omitting a slot again, this time behind a colour instead of an array bound.
// A caller that overlays slots must cap at this and SAY which letters it left
// off - never draw past it and let the wrap do the lying.
static size_t slotInkCount() { return 7; }

// The Temporal chart's legend. drawABLegendRow knows exactly two slots; this
// one takes as many as the compare slots hold and WRAPS, because C/D/E push a
// single row off the panel. Measuring and drawing are the same code (draw=false
// only skips the ink), so the height reserved for the plot above is the height
// the legend actually takes and adding a slot never moves the plot out from
// under the cursor.
struct SlotLegendEntry { std::string text; ImU32 ink; };
// `width` is the row's width when it is measured BEFORE the pane it will be
// drawn in exists: the projection sizes its side-by-side panes around this
// row, and a legend measured at the panel's full width wraps at a different
// place than the same legend drawn in a pane a third as wide. 0 = the current
// content width, which is right whenever the row is drawn where it is measured.
static float slotLegendRow(const std::vector<SlotLegendEntry>& e, bool draw,
                           float width = 0.0f) {
    if (e.empty()) return 0.0f;
    const float sw = abLegendSw(), gap = abLegendGap(), sep = 18 * app.uiScale;
    const float fh = ImGui::GetFontSize(), adv = ImGui::GetTextLineHeightWithSpacing();
    const float availW = width > 0.0f ? width
                                      : std::max(ImGui::GetContentRegionAvail().x, 1.0f);
    ImDrawList* dl = draw ? ImGui::GetWindowDrawList() : nullptr;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImU32 txt = IM_COL32(215, 222, 228, 255);
    float x = 0;
    int row = 0;
    for (size_t i = 0; i < e.size(); i++) {
        float w = sw + gap + ImGui::CalcTextSize(e[i].text.c_str()).x;
        if (i && x + sep + w > availW) { row++; x = 0; }
        else if (i) x += sep;
        if (draw) {
            float ex = p.x + x, ey = p.y + row * adv;
            dl->AddLine(ImVec2(ex, ey + fh * 0.5f), ImVec2(ex + sw, ey + fh * 0.5f),
                        e[i].ink, 1.6f);
            dl->AddText(ImVec2(ex + sw + gap, ey), txt, e[i].text.c_str());
        }
        x += w;
    }
    float h = (row + 1) * adv;
    // consume exactly h (ImGui adds one ItemSpacing after the Dummy)
    if (draw) ImGui::Dummy(ImVec2(availW, std::max(h - ImGui::GetStyle().ItemSpacing.y, 1.0f)));
    return h;
}

// The heading strip over one half of a side-by-side pair. Neutral colour: which
// side you are looking at is the message, not which channel.
// The height drawABBand consumes (strip plus the 2*s it leaves under it), so a
// layout that sizes a pane around the band budgets what the band takes.
static float abBandH() { return ImGui::GetTextLineHeight() + 6 * app.uiScale; }
static void drawABBand(const char* side, const std::string& name, bool stale = false) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float s = app.uiScale;
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    float h = abBandH() - 2 * s;
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(52, 58, 66, 255), 3 * s);
    std::string t = std::string(side) + "   " + elideFront(name, 34);
    dl->PushClipRect(p, ImVec2(p.x + w, p.y + h), true);
    dl->AddText(ImVec2(p.x + 6 * s, p.y + 2 * s), IM_COL32(225, 230, 236, 255), t.c_str());
    if (stale)
        dl->AddText(ImVec2(p.x + 6 * s + ImGui::CalcTextSize(t.c_str()).x + 8 * s,
                           p.y + 2 * s), AB_AMBER32, AB_STALE_TOKEN);
    dl->PopClipRect();
    ImGui::Dummy(ImVec2(w, h + 2 * s));
}

// Why the side-by-side layout fell back to an overlay used to be said in a
// line of its own above the plot. It came and went with the panel width and
// cluttered the panel (user 2026-10-28:「panel narrower than 320 pixって表示は
// 乱雑になるからなくても良い」), so the fallback is silent on the panel and the
// threshold lives in the manual and the layout control's tooltip. The layout
// arithmetic still asks for the note's height, which is now none.
static const float AB_MIN_SIDE = 320.0f;
static float abNarrowNoteH() { return 0.0f; }
static void abNarrowNote() {}

// A and B series correspond BY NAME (R <-> R), never by index: the canon says
// CFA planes are never mixed, and ch0 is not R. -1 = this series exists on one
// side only, and is drawn as such.
static int abSeriesMatch(const char* const* names, int n, const char* want) {
    if (!want) return -1;
    for (int i = 0; i < n; i++)
        if (names[i] && strcmp(names[i], want) == 0) return i;
    return -1;
}

// L2 host service: line plot for analyzer curve output (the only curve UI —
// plugins never draw; they emit_series and this renders every curve the same way)
static void drawAnalysisPlots() {
    const auto& S = app.ana.series;
    if (S.empty()) return;
    std::vector<std::string> names;
    for (const auto& s : S) {
        bool seen = false;
        for (const auto& n : names) if (n == s.name) { seen = true; break; }
        if (!seen) names.push_back(s.name);
    }
    for (const auto& nm : names) {
        float xmin = FLT_MAX, xmax = -FLT_MAX, ymin = FLT_MAX, ymax = -FLT_MAX;
        const App::AnalysisState::Series* first = nullptr;
        for (const auto& s : S) {
            if (s.name != nm || s.ys.empty()) continue;
            if (!first) first = &s;
            for (size_t i = 0; i < s.ys.size(); i++) {
                float xv = s.xs.empty() ? (float)i : s.xs[i];
                float yv = s.ys[i];
                if (!std::isfinite(xv) || !std::isfinite(yv)) continue;
                xmin = std::min(xmin, xv); xmax = std::max(xmax, xv);
                ymin = std::min(ymin, yv); ymax = std::max(ymax, yv);
            }
        }
        if (!first || xmin > xmax || ymin > ymax) continue;
        // the user's reference line is part of the picture: keep it in range
        // instead of silently clipping the one line they asked to see
        if (app.anaRefOn && std::isfinite(app.anaRef)) {
            ymin = std::min(ymin, app.anaRef);
            ymax = std::max(ymax, app.anaRef);
        }
        ImGui::TextDisabled("%s", nm.c_str());
        bool xInt = true;                     // integer axis when the plugin sends no x
        for (const auto& s : S)
            if (s.name == nm && !s.xs.empty()) { xInt = false; break; }
        PlotRect pr = beginPlot(first->xLabel.empty() ? (xInt ? "sample index" : "x")
                                                     : first->xLabel.c_str(),
                                first->yLabel.empty() ? nm.c_str() : first->yLabel.c_str(),
                                xmin, xmax, ymin, ymax, xInt, false, 140.0f * app.uiScale);
        if (!pr.ok) continue;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PushClipRect(pr.p0, pr.p1, true);
        for (const auto& s : S) {
            if (s.name != nm || s.ys.size() < 2) continue;
            ImU32 col = s.colorIdx >= 0 ? ANN_COLORS[s.colorIdx & 7]
                                        : IM_COL32(200, 205, 210, 255);
            ImVec2 prev(0, 0); bool has = false;
            for (size_t i = 0; i < s.ys.size(); i++) {
                float xv = s.xs.empty() ? (float)i : s.xs[i];
                float yv = s.ys[i];
                if (!std::isfinite(xv) || !std::isfinite(yv)) { has = false; continue; }
                ImVec2 pt = pr.at(xv, yv);
                if (has) dl->AddLine(prev, pt, col, 1.5f);
                prev = pt; has = true;
            }
        }
        // reference line, dashed: data and reference must never read as one
        // curve. Amber, like the frame markers on the temporal plots.
        if (app.anaRefOn && std::isfinite(app.anaRef) &&
            app.anaRef >= pr.ymin && app.anaRef <= pr.ymax) {
            float y = pr.at(pr.xmin, app.anaRef).y;
            ImU32 rc = IM_COL32(255, 184, 77, 220);
            float dash = 6.0f * app.uiScale;
            ImVec2 seg[2] = { ImVec2(pr.p0.x, y), ImVec2(pr.p1.x, y) };
            addDashedPolyline(dl, seg, 2, rc, 1.0f, dash, dash);
            char rb[32];
            snprintf(rb, sizeof rb, "ref %.4g", app.anaRef);
            ImVec2 rts = ImGui::CalcTextSize(rb);
            dl->AddText(ImVec2(pr.p1.x - rts.x - 4 * app.uiScale,
                               y - rts.y - 2 * app.uiScale), rc, rb);
        }
        // hover readout: crosshair snapped to the nearest sample, values for
        // every curve in a tooltip. Nobody should eyeball numbers off a plot
        // in a measurement tool - the curve is the shape, the tooltip is the
        // number. (A tooltip, so the layout never moves.)
        ImVec2 mp = ImGui::GetIO().MousePos;
        if (ImGui::IsWindowHovered() && mp.x >= pr.p0.x && mp.x <= pr.p1.x &&
            mp.y >= pr.p0.y && mp.y <= pr.p1.y) {
            float fx = pr.xmin + (mp.x - pr.p0.x) / (pr.p1.x - pr.p0.x) * (pr.xmax - pr.xmin);
            int best = -1;
            float bd = FLT_MAX;
            for (size_t i = 0; i < first->ys.size(); i++) {
                float xv = first->xs.empty() ? (float)i : first->xs[i];
                float d = fabsf(xv - fx);
                if (d < bd) { bd = d; best = (int)i; }
            }
            if (best >= 0) {
                float sx = first->xs.empty() ? (float)best : first->xs[best];
                float lx = pr.at(sx, pr.ymin).x;
                dl->AddLine(ImVec2(lx, pr.p0.y), ImVec2(lx, pr.p1.y),
                            IM_COL32(150, 160, 170, 120));
                ImGui::BeginTooltip();
                // quantity + unit on the readout too: the tooltip may end up
                // in a screenshot without the axes that explain it
                ImGui::TextDisabled("%s = %.5g   (y: %s)",
                                    first->xLabel.empty() ? "x" : first->xLabel.c_str(), sx,
                                    first->yLabel.empty() ? nm.c_str() : first->yLabel.c_str());
                for (const auto& s : S) {
                    if (s.name != nm || (size_t)best >= s.ys.size()) continue;
                    ImU32 col = s.colorIdx >= 0 ? ANN_COLORS[s.colorIdx & 7]
                                                : IM_COL32(200, 205, 210, 255);
                    const char* lbl = s.col >= 0 && s.col < (int)app.ana.cols.size()
                                    ? app.ana.cols[s.col].c_str() : "?";
                    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(col),
                                       "%s  %.5g", lbl, s.ys[best]);
                }
                ImGui::EndTooltip();
            }
        }
        dl->PopClipRect();
    }
}

// Numeric cell: fixed column width + right alignment, so digits keep their
// position while flipping through frames (values must be comparable at a glance).
// U+03C3, as UTF-8 bytes. A macro rather than a literal at each use, because
// "\xcf\x83f" is read as \xcf followed by the three-digit escape \x83f - the
// letter after the escape has to be a separate string, and getting that wrong
// is a warning, not an error.
#define SIGMA "\xcf\x83"
static void textNum(const char* fmt, double v) {
    char buf[64];
    snprintf(buf, sizeof buf, fmt, v);
    float w = ImGui::CalcTextSize(buf).x;
    float avail = ImGui::GetContentRegionAvail().x;
    if (avail > w) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - w));
    ImGui::TextUnformatted(buf);
}
static void textNumStr(const std::string& s) {
    float w = ImGui::CalcTextSize(s.c_str()).x;
    float avail = ImGui::GetContentRegionAvail().x;
    if (avail > w) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - w));
    ImGui::TextUnformatted(s.c_str());
}
// content width for a full-precision number; the table adds CellPadding itself
static float numColW() { return ImGui::CalcTextSize("-0.00000e+00").x; }

// ---- a column of numbers that lines up on the decimal point (issue #313) ----
// textNumStr puts the END of each string at the right edge, so the "." of
// 1.23457 and of 12.3457 sit one digit apart, a clamp "*" pushes its row's
// digits left by a star, and a font whose digits are not all one width (the
// CJK faces merged into the atlas need not be) lets "1" and "8" drift too.
// Stepping frames on a comparison made each of those visible as a column that
// wobbles. Three rules, in one place:
//   1. the integer part ends, and the fraction starts, at the column's point x;
//   2. every number of a column is printed with the SAME decimals (NumShape);
//   3. digits and the sign advance by the width of "0", the point by ".".
// A mark after the number (the clamp "*") sits in its own slot right of the
// fraction, so it never moves a digit.
//
// The layout is a pure function of the strings and a table of glyph widths, so
// --numalign-selftest asserts the x of every glyph without a window or a font;
// textNumAligned only hands the pieces to the draw list.
struct NumMetrics {
    float digit = 0;     // the advance of every digit and of the sign: the width of "0"
    float point = 0;     // the advance of "."
    std::function<float(const std::string&)> textW;   // any other run: a mark, a word
};
// What a whole column agrees on.
struct NumShape {
    int dec = 0;         // decimals every number of the column is printed with
    int intW = 1;        // characters the integer part reserves, sign included
    float sfxW = 0;      // the slot right of the fraction for a mark like "*"
};
// One glyph (or one run of ordinary text) to draw. slotX is where its advance
// starts, x where the glyph is drawn - centred in the slot, so a narrow "1" in
// a proportional font sits under the middle of an "8" rather than its left edge.
struct NumPiece { std::string s; float slotX = 0; float x = 0; };
struct NumLayout {
    std::vector<NumPiece> pieces;
    float pointX = 0;    // the integer part's right edge: where "." is drawn
    float width = 0;     // the block: integer part, point, fraction and mark slot
    int fracDigits = 0;  // digits this number printed after the point
};
static float numBlockWidth(const NumShape& c, const NumMetrics& m) {
    return c.intW * m.digit + (c.dec > 0 ? m.point + c.dec * m.digit : 0.0f) + c.sfxW;
}
// The display spelling of one value at a column's decimals. A value %.*f would
// spell with sixteen or more integer digits (or not at all: nan, inf) is given
// as %.6g, and numLayout sets anything that is not plain digits as a word.
// A value that is NOT zero is never printed as zero: one that rounds to nothing
// at these decimals is given as a word with two significant digits (%.1e), and
// zero itself is never "-0" - both are a wrong reading, not a rounding.
static std::string numFixed(double v, int dec) {
    char b[64];
    if (v == 0) v = 0.0;                                   // -0.0 -> 0.0
    if (!std::isfinite(v) || std::fabs(v) >= 1e15) {
        snprintf(b, sizeof b, "%.6g", v);
        return b;
    }
    snprintf(b, sizeof b, "%.*f", std::clamp(dec, 0, 6), v);
    if (v != 0 && std::string(b).find_first_of("123456789") == std::string::npos)
        snprintf(b, sizeof b, "%.1e", v);
    return b;
}
static bool numIsPlain(const std::string& s) {
    return !s.empty() && s.find_first_not_of("-0123456789.") == std::string::npos;
}
static NumLayout numLayout(const std::string& num, const std::string& mark,
                           const NumShape& c, const NumMetrics& m) {
    NumLayout L;
    L.pointX = c.intW * m.digit;
    L.width = numBlockWidth(c, m);
    auto glyph = [&](char ch, float slotX, float adv) {
        const std::string g(1, ch);
        L.pieces.push_back({ g, slotX, slotX + (adv - m.textW(g)) * 0.5f });
    };
    if (!numIsPlain(num)) {
        // a word - "nan", "inf", "1.5e+15", "3.0e-07": it ends where the
        // integer parts end when it fits there, else at the block's right edge,
        // and a word wider than the block widens the layout (numColDecide has
        // put its width into the column's) - it is never clipped
        const float w = m.textW(num);
        float x = L.pointX - w;
        if (x < 0) x = std::max(0.0f, L.width - w);
        L.width = std::max(L.width, x + w);
        L.pieces.push_back({ num, x, x });
    } else {
        const size_t dot = num.find('.');
        const std::string ip = num.substr(0, dot);
        float x = L.pointX - (float)ip.size() * m.digit;   // right-aligned on the point
        for (char ch : ip) { glyph(ch, x, m.digit); x += m.digit; }
        if (dot != std::string::npos) {
            glyph('.', L.pointX, m.point);
            x = L.pointX + m.point;                          // left-aligned after it
            for (size_t k = dot + 1; k < num.size(); k++) {
                glyph(num[k], x, m.digit);
                x += m.digit;
                L.fracDigits++;
            }
        }
    }
    if (!mark.empty()) {
        // the mark's slot is the column's, not this number's: after the column's
        // last decimal, whatever this value printed
        const float x = L.pointX + (c.dec > 0 ? m.point + c.dec * m.digit : 0.0f);
        L.pieces.push_back({ mark, x, x });
    }
    return L;
}
// Decimals that give the column's LARGEST magnitude four significant digits:
// 1234 -> 0, 12.34 -> 2, 0.1234 -> 4, never more than 6. Zero (or nothing
// finite) is given 3, the spelling 0.000 of four digits.
static int numAutoDecimals(double maxAbs) {
    if (!(maxAbs > 0) || !std::isfinite(maxAbs)) return 3;
    const int e = (int)std::floor(std::log10(maxAbs));
    return std::clamp(3 - e, 0, 6);
}
// ...and enough that EVERY nonzero value of the column keeps two significant
// digits: A = 12.3 over B = 0.0004 is 12.30000 over 0.00040, never 12.30 over
// 0.00. Still capped at 6 - below that numFixed spells the value as a word.
static int numColumnDecimals(const std::vector<double>& vals) {
    double mx = 0;
    for (double v : vals) if (std::isfinite(v)) mx = std::max(mx, std::fabs(v));
    int dec = numAutoDecimals(mx);
    for (double v : vals) {
        if (!std::isfinite(v) || v == 0) continue;
        const int e = (int)std::floor(std::log10(std::fabs(v)));
        dec = std::max(dec, std::clamp(1 - e, 0, 6));
    }
    return std::min(dec, 6);
}
// The hysteresis, for decimals and for integer width alike: ONE step down is
// held - a value crossing 10.00 and back while frames are stepped would
// otherwise move the whole column every frame - and anything else is taken at
// once. Growing at once is never a loss (no digit is dropped, no number is
// clipped); two steps down is a change of magnitude, not a wobble.
static int numHold(int cur, int next) { return next == cur - 1 ? cur : next; }

// What one column is drawn with this frame.
struct NumCol {
    NumShape shape;
    float width = 0;          // the column's content width: block, header and words
    const char* probe = "";   // its name in g_numAlignProbe
};
// What a column remembers between frames. `key` names the comparison it was
// decided for (the sides, their stacks and planes, the decimals setting); a
// different key starts it again from the values in front of it.
struct NumColState {
    bool set = false;
    std::string key;
    NumShape shape;
    float wordW = 0;     // the widest word the column has had: "-", "computing...", 1.5e+15
};
// fixedDec >= 0 is the decimals setting's fixed choice and is used as it is;
// < 0 decides them from the values. markW: the width of the widest mark any
// row of the column carries now (0 for none). wordW: of the widest non-number
// cell; the values numFixed spells as words are added here. The mark slot and
// the word width only grow until the key changes - a "computing..." that
// comes and goes with every step is the same wobble.
//
// pending: some cell of the column is still being computed (the #283 worker),
// so `vals` is a PART of the column - one side's numbers without the other's.
// The shape is kept as it was rather than decided from the part, or the "."
// would move twice: once when a side goes pending and again when it lands.
// Only the integer width may grow then, so nothing is clipped.
static NumCol numColDecide(NumColState& st, const std::string& key,
                           const std::vector<double>& vals, int fixedDec,
                           float markW, float wordW, float headW, const NumMetrics& m,
                           bool pending = false) {
    const std::string k = key + "|dec=" + std::to_string(fixedDec < 0 ? -1 : fixedDec);
    const bool fresh = !st.set || st.key != k;
    const bool hold = !fresh && pending;
    int dec = fixedDec >= 0 ? std::clamp(fixedDec, 0, 6) : numColumnDecimals(vals);
    if (hold) dec = st.shape.dec;
    else if (!fresh && fixedDec < 0) dec = numHold(st.shape.dec, dec);
    int iw = 1;
    for (double v : vals) {
        const std::string s = numFixed(v, dec);
        if (numIsPlain(s)) iw = std::max(iw, (int)std::min(s.find('.'), s.size()));
        else               wordW = std::max(wordW, m.textW(s));
    }
    if (hold) iw = std::max(iw, st.shape.intW);
    else if (!fresh) iw = numHold(st.shape.intW, iw);
    st.set = true;
    st.key = k;
    st.shape.dec = dec;
    st.shape.intW = iw;
    st.shape.sfxW = fresh ? markW : std::max(st.shape.sfxW, markW);
    st.wordW = fresh ? wordW : std::max(st.wordW, wordW);
    NumCol c;
    c.shape = st.shape;
    c.width = std::max({ numBlockWidth(st.shape, m), st.wordW, headW });
    return c;
}
static NumMetrics numMetricsNow() {
    NumMetrics m;
    m.digit = ImGui::CalcTextSize("0").x;
    m.point = ImGui::CalcTextSize(".").x;
    m.textW = [](const std::string& s) { return ImGui::CalcTextSize(s.c_str()).x; };
    return m;
}
// Every number textNumAligned drew since the last clear, in screen x - for the
// selftests that hold a real panel's column to the rule. The Projection panel
// clears it at its top, being the panel that draws through it.
struct NumAlignProbe { std::string col, text; float pointX = 0; int fracDigits = 0; };
static std::vector<NumAlignProbe> g_numAlignProbe;
// The block sits at the column's right edge (so a column wider than its
// numbers, for its header, still reads as a right-aligned column) and is one
// item the width of the column, so IsItemHovered works on it as on a Text.
static void textNumAligned(const NumCol& col, double v, const char* mark = "") {
    const NumMetrics m = numMetricsNow();
    const NumLayout L = numLayout(numFixed(v, col.shape.dec), mark ? mark : "", col.shape, m);
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float x0 = p.x + std::max(0.0f, col.width - L.width);
    const float y = p.y + w->DC.CurrLineTextBaseOffset;
    const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
    for (const NumPiece& pc : L.pieces)
        w->DrawList->AddText(ImVec2(x0 + pc.x, y), ink, pc.s.c_str());
    std::string text;
    for (const NumPiece& pc : L.pieces) text += pc.s;
    g_numAlignProbe.push_back({ col.probe, text, x0 + L.pointX, L.fracDigits });
    ImGui::Dummy(ImVec2(col.width, ImGui::GetTextLineHeight()));
}

// What the channels of a ch-channel document are CALLED, at least four entries
// long whatever ch is, so a caller that indexes 0..3 cannot walk off it.
//
// 2ch is usually UV, or a complex pair, and almost never RG - so it is C0/C1
// rather than the first two of R/G/B/A. That branch was written long ago and
// was UNREACHABLE for a local .npy until issue #71: (H,W,2) was read as a
// stack of 1-channel frames, so nothing ever arrived here with ch == 2. Lifted
// out of drawInspector() so the selftest can assert it is reached now, instead
// of the rule change quietly landing on a branch nobody has ever seen run.
static const char* const* channelLabels(int ch) {
    static const char* const LB1[] = { "V",  "?",  "?", "?" };
    static const char* const LB2[] = { "C0", "C1", "?", "?" };
    static const char* const LB3[] = { "R",  "G",  "B", "A" };
    return ch == 1 ? LB1 : ch == 2 ? LB2 : LB3;
}

// What the Pixel table PRINTED this frame, for --hover-selftest: the header's
// three value columns ("hdr=raw [DN]|norm x|screen;") and one "row=ch|raw|x|
// screen;" per channel - the same strings that went to ImGui, recorded as they
// are passed, on the g_paneBadgeProbe rule. A probe that re-formatted the
// numbers would be a second spelling of exactly the thing the test exists to
// catch.
static std::string g_pixelProbe;

static void drawInspector() {
    ImageDoc* im = cur();
    ImGui::SeparatorText("Pixel");
    // Layout must not depend on hover state: the section always occupies the same
    // number of rows, otherwise everything below jumps as the cursor enters/leaves.
    {
        // hover may sit outside A when the cursor is over a larger B pane
        bool live = im && app.hoverX >= 0 && app.hoverX < im->w && app.hoverY < im->h;
        if (live && im->cfa)
            ImGui::Text("(%d, %d)  [%s]", app.hoverX, app.hoverY,
                        CFA_CH_NAMES[cfaChannelAt(*im, app.hoverX, app.hoverY)]);
        else if (live)
            ImGui::Text("(%d, %d)", app.hoverX, app.hoverY);
        else
            ImGui::TextDisabled("(-, -)  hover the image");
        int nch = im ? im->ch : 1;
        const char* const* lb = channelLabels(nch);
        // The mapping the texture was built with (compare.inc): the x and screen
        // columns are DisplayMap::xOf / byteOf of the sample through
        // hoverReadoutOf, which is also what the status bar prints. Three
        // numbers per channel - 生値 raw, 表示値 x, 画面値 screen - and what each
        // one is, and what the screen column means under CFA colorize or a
        // colormap, is written once, at DisplayMap.
        const DisplayMap M = im ? displayMapOf(*im) : DisplayMap{};
        // With compare on, the same pixel in B (and A-B) is the number the eye
        // cannot read off a wipe: two extra columns, present whenever compare is.
        ImageDoc* b = cmpB();
        bool bHere = b && app.hoverX >= 0 && app.hoverX < b->w && app.hoverY < b->h;
        // "DN" is only true for integer sensor data; a float .npy may hold
        // reflectance, e-, or anything else, so do not assert a unit for it.
        auto isInt = [](const std::string& t) {
            return !t.empty() && (t[0] == 'u' || t[0] == 'i' || t == "bool");
        };
        auto unitOf = [&](const std::string& t) { return isInt(t) ? " [DN]" : ""; };
        std::string tA = im ? im->dtype : "f32";
        // A-B in the wider of the two types: u16 minus f32 rounded to whole DN
        // would hide exactly the sub-DN residual you opened the compare for
        std::string tDiff = (b && !isInt(b->dtype)) ? b->dtype : tA;
        std::string hRaw = std::string(b ? "A" : "raw") + unitOf(tA);
        std::string hB = std::string("B") + (b ? unitOf(b->dtype) : "");
        std::string hDiff = std::string("A-B") + unitOf(tDiff);
        // The screen column is the byte the texture holds for this sample; with
        // a colormap that byte picks the colour, so it is the LUT's index and
        // the header says so.
        const char* hScreen = M.colormap ? "screen idx" : "screen";
        g_pixelProbe = std::string("hdr=") + hRaw + "|norm x|" + hScreen + ";";
        // fixed widths: the numbers must not shift as the cursor moves
        if (ImGui::BeginTable("px", b ? 6 : 4, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("ch", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 2.4f);
            ImGui::TableSetupColumn(hRaw.c_str(), ImGuiTableColumnFlags_WidthFixed, numColW());
            ImGui::TableSetupColumn("norm x", ImGuiTableColumnFlags_WidthFixed, numColW());
            ImGui::TableSetupColumn(hScreen, ImGuiTableColumnFlags_WidthFixed,
                                    ImGui::CalcTextSize("screen idx").x);
            if (b) {
                ImGui::TableSetupColumn(hB.c_str(), ImGuiTableColumnFlags_WidthFixed, numColW());
                ImGui::TableSetupColumn(hDiff.c_str(), ImGuiTableColumnFlags_WidthFixed, numColW());
            }
            ImGui::TableHeadersRow();
            for (int c = 0; c < nch; c++) {
                ImGui::TableNextRow();
                const char* chLabel = c < 4 ? lb[std::min(c, 3)] : "?";
                ImGui::TableNextColumn(); ImGui::TextUnformatted(chLabel);
                float v = 0;
                if (live) {
                    v = im->sample(app.hoverX, app.hoverY, c);
                    const HoverReadout r = hoverReadoutOf(*im, M, v);
                    ImGui::TableNextColumn(); textNumStr(r.raw);
                    ImGui::TableNextColumn(); textNumStr(r.x);
                    ImGui::TableNextColumn(); textNumStr(r.screen);
                    g_pixelProbe += std::string("row=") + chLabel + "|" + r.raw + "|" + r.x +
                                    "|" + r.screen + ";";
                } else {
                    ImGui::TableNextColumn(); ImGui::TextDisabled("-");
                    ImGui::TableNextColumn(); ImGui::TextDisabled("-");
                    ImGui::TableNextColumn(); ImGui::TextDisabled("-");
                }
                if (b) {
                    if (bHere && c < b->ch) {
                        float bv = b->sample(app.hoverX, app.hoverY, c);
                        ImGui::TableNextColumn(); textNumStr(fmtVal(bv, b->dtype));
                        ImGui::TableNextColumn(); textNumStr(fmtVal(v - bv, tDiff));
                    } else {
                        ImGui::TableNextColumn(); ImGui::TextDisabled("-");
                        ImGui::TableNextColumn(); ImGui::TextDisabled("-");
                    }
                }
            }
            ImGui::EndTable();
        }
        if (b && im) {
            ImGui::TextDisabled("A: %s", abDocLabel(im).c_str());
            ImGui::TextDisabled("B: %s", abDocLabel(b).c_str());
            if (b->w != im->w || b->h != im->h)
                ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.35f, 1), "size differs: B is %dx%d",
                                   b->w, b->h);
            if (b->dtype != im->dtype)
                ImGui::TextDisabled("dtype differs: A %s / B %s", im->dtype.c_str(), b->dtype.c_str());
            if (app.compareMode == App::CmpFlip) {
                ImGui::Checkbox("auto blink", &app.flipAuto);
                ImGui::SetNextItemWidth(numColW() * 2);
                // round numbers: 0.5 s per side, not 0.4736
                if (ImGui::InputFloat("seconds per side", &app.flipPeriod, 0.1f, 0.5f, "%.2f"))
                    app.flipPeriod = std::clamp(app.flipPeriod, 0.05f, 10.0f);
                ImGui::TextDisabled("showing %s   (Space or B toggles)",
                                    app.flipShowB ? "B" : "A");
            }
            if (app.compareMode == App::CmpDiff) {
                bool intType = !im->dtype.empty() && (im->dtype[0] == 'u' || im->dtype[0] == 'i');
                bool autoGain = app.diffGain <= 0;
                if (ImGui::Checkbox("auto scale", &autoGain))
                    app.diffGain = autoGain ? 0 : app.diff.gain;
                if (!autoGain) {
                    // shadow buffer: each keystroke would otherwise rebuild the
                    // whole difference image (107 ms at 12 Mpx)
                    static float g = 0;
                    static bool gEditing = false;
                    if (!gEditing) g = app.diffGain > 0 ? app.diffGain : app.diff.gain;
                    ImGui::SetNextItemWidth(numColW() * 2);
                    // step on round numbers, as everywhere else
                    ImGui::InputFloat(intType ? "full scale [DN]" : "full scale", &g,
                                      niceCeil(g) * 0.1f, niceCeil(g), "%g");
                    gEditing = ImGui::IsItemActive();
                    if (ImGui::IsItemDeactivatedAfterEdit()) app.diffGain = std::max(g, 1e-9f);
                } else {
                    ImGui::TextDisabled("full scale +-%g%s (99.9%% of |A-B|)",
                                        app.diff.gain, intType ? " DN" : "");
                }
                ImGui::Checkbox("magnitude only |A-B|", &app.diffAbs);
            }
        }
    }

    ImGui::SeparatorText("Image");
    if (im) {
        // two short lines instead of one long one: the merged line was clipped in
        // a ~300px dock (Text never wraps and there is no horizontal scrollbar)
        if (im->seqId != 0) {
            std::vector<int> fr = framesOfSeq(im->seqId);
            int pos = 0;
            for (int i = 0; i < (int)fr.size(); i++) if (fr[i] == app.current) pos = i;
            ImGui::Text("%dx%d  %dch  %s   frame %d/%d", im->w, im->h, im->ch, im->dtype.c_str(),
                        pos + 1, (int)fr.size());
        } else {
            ImGui::Text("%dx%d  %dch  %s", im->w, im->h, im->ch, im->dtype.c_str());
        }
        ImGui::TextDisabled("min %s / max %s", fmtVal(im->vmin, im->dtype).c_str(),
                            fmtVal(im->vmax, im->dtype).c_str());
        // What holding these pixels as float32 COST (rp::F32Loss). Amber, the
        // house colour for "this is being shown, and something about it is not
        // what you would assume" - the same ink the stale-frame line below
        // uses, for a neighbouring reason: there the picture is old, here the
        // numbers are not the file's.
        //
        // Directly under min/max on purpose. Those two are the first numbers
        // read off this panel and the two most likely to be at the extreme of
        // the range, which is exactly where a u32 stops fitting - and both of
        // them are printed through fmtVal, so a marked "~" appears one line
        // above the sentence that explains it.
        //
        // It appears only when the census is non-empty, so a u32 file whose
        // values all fit says nothing at all, and an f64 file written from
        // float32 data says nothing either. This panel does not warn about
        // dtypes; it reports a measurement.
        //
        // The GUARD IS THE STRING, not a second predicate beside it.
        // f32LossNote() returns "" exactly when there is nothing to say, so
        // asking `.any()` here would be a second opinion on the same question -
        // one this panel could hold while the sentence disagreed, and one no
        // test could reach without driving a frame. Written this way, what
        // --precision-selftest asserts (empty for a file that fits, and the
        // exact wording for one that does not) IS the condition on this line.
        if (std::string loss = rp::f32LossNote(im->src->f32loss, im->dtype); !loss.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, AB_AMBER);
            ImGui::TextWrapped("%s", loss.c_str());
            ImGui::PopStyleColor();
        }
        // #335: the same place and the same ink for the bigger statement -
        // these numbers are a decoded picture, not the file's DN at all.
        if (const std::string& pv = docProvenance(im); !pv.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, AB_AMBER);
            ImGui::TextWrapped("%s", pv.c_str());
            ImGui::PopStyleColor();
        }
        // ...and, for any frame of a video file, which file and which instant.
        if (const App::SeqInfo* vsi = videoSeqOf(im)) {
            const App::NamedAxis* ta = vsi->axis("time");
            const double t = ta && im->seqIndex < (int)ta->vals.size() ? ta->vals[(size_t)im->seqIndex] : 0.0;
            ImGui::TextDisabled("video: %s  |  t = %.6g s%s", dispPath(vsi->videoPath).c_str(), t,
                                vsi->sourceFps > 0 ? ("  |  " + fmtFps(vsi->sourceFps)).c_str() : "");
            if (!im->src->remoteErr.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, AB_AMBER);
                ImGui::TextWrapped("not decoded: %s", im->src->remoteErr.c_str());
                ImGui::PopStyleColor();
            }
        }
        if (!im->note.empty()) ImGui::TextWrapped("%s", im->note.c_str());
        // §10.1: a stale reduced frame must say so where its provenance is
        // read. Amber, the A/B panels' stale ink - one vocabulary for "this
        // is being shown, and it is out of date".
        if (avgIsStale(im)) {
            ImGui::PushStyleColor(ImGuiCol_Text, AB_AMBER);
            ImGui::TextWrapped("%s the source stack was reloaded after this frame was "
                               "computed - the picture shows the OLD pixels. Right-click "
                               "it in Files > Recompute from stack.", AB_STALE_TOKEN);
            ImGui::PopStyleColor();
        }
        // #56: and the same duty one layer down - if the STACK this frame is
        // in was left of two generations by a failed reload, the panel where
        // its provenance is read has to say so. Red, not the amber above: the
        // amber marks a picture that can be refreshed, this marks a stack that
        // cannot be, and the sentence is the one the Files row is outlined for.
        if (std::string rn = seqReloadNote(im->seqId); !rn.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, RELOAD_FAIL_RED);
            ImGui::TextWrapped("%s", rn.c_str());
            ImGui::PopStyleColor();
        }
        // ---- how this file was read, and how to read it differently ----------
        // docs/features/adapters/input-adapters.md §4.13. Every file answers this, including the
        // ones read natively: "reader native" is a fact about this file, and a
        // row that only appeared for adapter-read files would leave the user
        // guessing whether the question even applies to the others.
        if (!im->src->path.empty() && im->src->remoteUrl.empty()) {
            std::string spec = readerFor(im->src->path);
            // ...and WHERE it ran (issue #180). A reader that ran on the peer
            // reads exactly like one that ran here unless the row says so, and
            // "which machine" is half of what makes a number reproducible - the
            // other half (which python) is beside the frames as metadata.
            std::string ranOn;
            if (!spec.empty() && isRemoteUrl(im->src->path)) {
                std::string rh, rpp;
                int rpt = 0;
                remote::parseUrl(im->src->path, rh, rpp, &rpt);
                ranOn = "  (ran on " + (rh.empty() ? std::string("the local peer") : rh) + ")";
            }
            ImGui::TextDisabled("reader    %s%s", spec.empty() ? "native" : spec.c_str(),
                                ranOn.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("change...")) openReaderPicker(im->src->path, "");
            if (!spec.empty()) {
                ImGui::SameLine();
                if (ImGui::SmallButton("edit")) {
                    std::string how;
                    if (adapter::openInEditor(readerFileOf(spec), how))
                        toast("opened in " + how + ": " + baseName(readerFileOf(spec)));
                    else toast(how, true);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("native")) {
                    // Back to native for this file, and said out loud: the
                    // memory is a record of a choice, so unmaking it is a choice
                    // too and must be as reachable as making it was.
                    forgetReader(im->src->path);
                    toast(baseName(im->src->path) + ": reader forgotten - opens natively next time");
                }
            }
        }
        // Where these pixels came from inside their container, and what else the
        // container held. An .npz member's provenance is the file PLUS the array
        // name, and the members that are not pixels (exposure, gain, a note) are
        // the reason the file was written that way - so they belong beside it
        // rather than in a panel of their own (docs/features/adapters/npz-design.md §4 item 3).
        if (!im->src->member.empty()) {
            // One FIELD holds the name, because "a named part inside one
            // container file" is one idea and the session, the identity tuple
            // and the Inspector all key off it. The WORD is the container's
            // own, and it comes from the format table (Backend::partWord) -
            // calling an EXR layer an "npz member" would be wrong twice, and
            // testing the extension HERE would be a second place that knows
            // what an .exr is.
            const imagefile::Backend* pb = imagefile::forPath(im->src->path);
            ImGui::TextDisabled("%-11s %s", pb && pb->partWord ? pb->partWord : "npz member",
                                im->src->member.c_str());
            for (const auto& e : app.npzMeta) {
                if (e.path != im->src->path) continue;
                if (e.items.empty()) break;
                if (ImGui::TreeNodeEx("##npzmeta", ImGuiTreeNodeFlags_SpanAvailWidth,
                                      "other members (%d)", (int)e.items.size())) {
                    for (const auto& kv : e.items)
                        ImGui::TextDisabled("%s   %s", kv.first.c_str(), kv.second.c_str());
                    ImGui::TreePop();
                }
                break;
            }
        }
        // ---- how this array was read, and how else this SHAPE could be read --
        // docs/features/adapters/input-adapters.md §3.3. The successor to --npy-axis: what the
        // viewer decided is on screen, and the ways out are computed from the
        // actual shape, so a reading this array cannot support is never offered.
        //
        // A peer older than protocol 9 cannot say what the file declares, so
        // npyShape is empty and every line below is unreachable - which would
        // leave exactly the blank #124 was filed about, now with a REASON that
        // exists and is not being shown. So the reason is shown. "-" and not a
        // guessed shape: the client genuinely does not know, and inventing one
        // from w/h/ch would be the interpretation talking, not the file.
        if (im->src->npyShape.empty() && !im->src->remoteUrl.empty() &&
            im->src->remoteProto > 0 && im->src->remoteProto < 9) {
            ImGui::TextDisabled("read as   -   (this peer speaks protocol %d and does "
                                "not say)", im->src->remoteProto);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", rp::npyReReadTooOldText(im->src->remoteProto).c_str());
        }
        if (!im->src->npyShape.empty()) {
            const std::vector<int64_t>& shp = im->src->npyShape;
            const int nowRead = im->src->npyRead != NR_NATIVE ? im->src->npyRead
                                                             : npyNativeRead(shp);
            ImGui::TextDisabled("read as   %s", npyReadLabel(shp, nowRead).c_str());
            std::vector<int> opts = npyReadOptions(shp);
            // A peer that predates protocol 9 can say what the file declares -
            // that is what puts the line above on screen at all - and cannot
            // serve a different reading of it (issue #124). The menu is
            // therefore NOT drawn, and what replaces it is the reason, because
            // the one thing worse than the blank this issue was filed about is
            // a control that looks live and does nothing. Said here rather than
            // discovered on click: an affordance that refuses after the fact
            // has already cost the user the gesture.
            const int proto = im->src->remoteProto;
            const bool peerTooOld = !im->src->remoteUrl.empty() && proto > 0 && proto < 9;
            if (opts.size() > 1 && peerTooOld) {
                ImGui::TextDisabled("re-read as...   not from this peer");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", rp::npyReReadTooOldText(proto).c_str());
            } else if (opts.size() > 1 && npyReReadAvailable(*im->src)) {
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.75f);
                if (ImGui::BeginCombo("##reread", "re-read as...",
                                      ImGuiComboFlags_NoArrowButton)) {
                    for (int r : opts) {
                        if (r == nowRead) continue;
                        if (ImGui::Selectable(npyReadLabel(shp, r).c_str())) {
                            g_reReadAsk = im->uid;      // confirm first: §3.3 says
                            g_reReadWant = r;           // what is lost, BEFORE
                        }
                    }
                    ImGui::EndCombo();
                }
                if (g_reReadAsk == im->uid && !ImGui::IsPopupOpen("Re-read"))
                    ImGui::OpenPopup("Re-read");
                if (ImGui::BeginPopupModal("Re-read", nullptr,
                                           ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::Text("%s  %s", baseName(im->src->path).c_str(),
                                npyShapeText(shp).c_str());
                    ImGui::Text("read as   %s", npyReadLabel(shp, nowRead).c_str());
                    ImGui::Text("re-read as   %s", npyReadLabel(shp, g_reReadWant).c_str());
                    std::string loss = npyReReadLoss(im);
                    if (!loss.empty()) {
                        ImGui::Separator();
                        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
                        ImGui::TextWrapped("%s", loss.c_str());
                        ImGui::PopTextWrapPos();
                    }
                    ImGui::Separator();
                    if (ImGui::Button("Re-read")) {
                        g_reReadGo = im->uid;           // pumpReRead runs it next frame
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Cancel")) {
                        g_reReadAsk = 0; g_reReadWant = NR_NATIVE;
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }
            }
        }
        if (im->ch == 1) {
            // interpretation axis: change what the 1ch data means AFTER opening
            const char* modes[3] = { "Gray", "Bayer", "Quad Bayer" };
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
            if (ImGui::BeginCombo("Interpret", modes[std::clamp(im->cfa, 0, 2)])) {
                for (int i = 0; i < 3; i++)
                    if (ImGui::Selectable(modes[i], i == im->cfa) && i != im->cfa) {
                        im->cfa = i;
                        im->texDirty = true;
                        seqMosaicChanged(im);
                    }
                ImGui::EndCombo();
            }
            if (im->cfa) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1);
                if (ImGui::BeginCombo("##cfapat", CFA_PATTERNS[im->cfaPattern & 3])) {
                    for (int i = 0; i < 4; i++)
                        if (ImGui::Selectable(CFA_PATTERNS[i], i == im->cfaPattern)) {
                            im->cfaPattern = i;
                            im->texDirty = true;
                            seqMosaicChanged(im);
                        }
                    ImGui::EndCombo();
                }
            }
        }
        if (im->cfa) {
            if (ImGui::Checkbox("Colorize CFA pattern", &im->cfaColorize)) im->texDirty = true;
        }
        if (im->src->rawDtype >= 0 && ImGui::Button("Reinterpret raw...")) {
            openRawDialogFor(im->src->path);            // prefill size guesses from the file
            if (rawDlg.open) {                          // only if the file was readable
            rawDlg.dtype = im->src->rawDtype;
            rawDlg.interp = im->src->rawInterp;
            if (RAW_INTERP_CH[rawDlg.interp] == 1)      // 1ch family: honor current interpretation
                rawDlg.interp = im->cfa == 2 ? RI_QUAD : im->cfa == 1 ? RI_BAYER : RI_GRAY;
            rawDlg.w = im->src->srcW > 0 ? im->src->srcW : im->w;
            rawDlg.h = im->src->srcH > 0 ? im->src->srcH : im->h;
            rawDlg.offset = im->src->rawOffset;
            rawDlg.littleEndian = im->src->rawLE;
            rawDlg.cfaPattern = im->cfaPattern & 3;
            rawDlg.cropOn = isCropped(*im);
            rawDlg.cropX = im->src->cropX; rawDlg.cropY = im->src->cropY;
            rawDlg.cropW = im->w; rawDlg.cropH = im->h;
            rawDlg.replaceIdx = app.current;
            rawGuessDims(rawDlg);
            }
        }
        {
            App::Ann* selAnn = findAnn(app.selectedAnn);
            bool roiSel = selAnn && selAnn->type == 0;
            if (isCropped(*im))
                ImGui::TextDisabled("crop %dx%d @ (%d,%d) of %dx%d",
                                    im->w, im->h, im->src->cropX, im->src->cropY,
                                    im->src->srcW, im->src->srcH);
            if (roiSel && ImGui::Button("Crop to selected ROI")) cropCurrentToSelectedRoi();
            if (isCropped(*im)) {
                if (roiSel) ImGui::SameLine();
                if (ImGui::Button("Restore full")) restoreFull();
            }
        }
        if (im->ch == 1 && !plugin_host::displays().empty()) {
            if (im->cfa && im->cfaColorize) {
                ImGui::TextDisabled("colormap disabled while CFA colorize is on");
            } else {
                const char* curName = (im->displayLut >= 0 &&
                                       im->displayLut < (int)plugin_host::displays().size())
                    ? plugin_host::displays()[im->displayLut].name.c_str() : "Gray";
                if (ImGui::BeginCombo("Colormap", curName)) {
                    if (ImGui::Selectable("Gray", im->displayLut < 0)) { im->displayLut = -1; im->texDirty = true; }
                    for (int i = 0; i < (int)plugin_host::displays().size(); i++)
                        if (ImGui::Selectable(plugin_host::displays()[i].name.c_str(), im->displayLut == i)) {
                            im->displayLut = i; im->texDirty = true;
                        }
                    ImGui::EndCombo();
                }
            }
        }

        ImGui::SeparatorText("Range (black / white)");
        // #321: the section reads in the order the questions are asked - WHO
        // shares one range (`applies to`), HOW it is decided (`rule`), what is
        // IN FORCE, then the numbers and the buttons that write it. The A/B
        // rule used to sit in the Pixel section above, so the eye met "union"
        // before "Per stack" and had to put the two together itself.
        // Each row is a set of segments: radio choices, one click commits -
        // they are modes, not a list. Every choice goes through the setters in
        // export.inc (setRangeScope / setRangeRule / setCompareRule), and every
        // row's words come from the functions the selftest reads.
        {
            const ImGuiStyle& st = ImGui::GetStyle();
            const float rowX = ImGui::GetCursorPosX();
            const float labelW = ImGui::CalcTextSize("applies to").x + 2 * st.ItemSpacing.x;
            const int scope = rangeScopeOf(im);
            auto rowLabel = [&](const char* t) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(t);
                ImGui::SameLine(rowX + labelW);
            };
            // one segment; wraps under the row's first segment when the panel
            // is too narrow for the next one
            bool firstSeg = true;
            auto seg = [&](const std::string& label, bool lit, bool amber, bool enabled,
                           const char* tip) {
                const float w = ImGui::CalcTextSize(label.c_str(), nullptr, true).x + 2 * st.FramePadding.x;
                if (!firstSeg) {
                    ImGui::SameLine();
                    if (ImGui::GetCursorPosX() + w > ImGui::GetWindowContentRegionMax().x) {
                        ImGui::NewLine();
                        ImGui::SetCursorPosX(rowX + labelW);
                    }
                }
                firstSeg = false;
                int pushed = 0;
                if (lit) {
                    const ImVec4 a = amber ? ImVec4(0.62f, 0.43f, 0.13f, 1.0f)
                                           : ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive);
                    ImGui::PushStyleColor(ImGuiCol_Button, a);
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, a);
                    pushed = 2;
                }
                ImGui::BeginDisabled(!enabled);
                const bool hit = ImGui::Button(label.c_str());
                ImGui::EndDisabled();
                if (pushed) ImGui::PopStyleColor(pushed);
                if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("%s", tip);
                return hit && enabled && !lit;
            };

            // ---- applies to: who shares one range -----------------------------
            static const char* SCOPE_TIP[4] = {
                "This frame only. Its range leaves the stack and stays with this frame until "
                "you choose stack again. Marked in amber here and in the footer.",
                "Every frame of this stack shares one range - a single image is its own "
                "stack. The default.",
                "Every compared side - A, B and the slots - while Compare A/B is on. Display "
                "only: each stack keeps its own numbers and gets them back when compare ends.",
                "One display range over every open image. Display only: each stack keeps its "
                "own numbers and gets them back when you leave." };
            rowLabel("applies to");
            for (const RangeSeg& s : rangeScopeSegs(im))
                if (seg(s.label + "##rscope", s.scope == scope, s.scope == RS_Frame, true, SCOPE_TIP[s.scope]))
                    setRangeScope(s.scope, im);
            ImGui::SetCursorPosX(rowX + labelW);
            if (scope == RS_Frame) ImGui::TextColored(AB_AMBER, "%s", rangeScopeName(im, scope).c_str());
            else                   ImGui::TextDisabled("%s", rangeScopeName(im, scope).c_str());
            if (scope == RS_Stack) {
                const int nOwn = ownFramesElsewhere(im);
                if (nOwn > 0) {
                    ImGui::SetCursorPosX(rowX + labelW);
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextDisabled("%s", ownFramesLine(nOwn).c_str());
                    ImGui::SameLine();
                    if (ImGui::SmallButton("rejoin all")) rejoinAllOwn(im);
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Every frame of this stack wears the stack's range again.");
                }
            }

            // ---- rule: how that range is decided ------------------------------
            static const char* RULE_TIP_STACK[2] = {
                "Every frame is drawn at its own fit - min-max, 0.1-99.9% or median->target, "
                "chosen with the three fit buttons below. Display only: the stack's stored "
                "numbers stay. A fixed preset or a typed number switches back to one range.",
                "One black/white for the whole stack - the numbers below. A fit button reads "
                "the frame on screen and spreads its answer; a fixed preset or a typed number "
                "spreads that." };
            static const char* RULE_TIP_AB[4] = {
                nullptr,
                "Every side at A's numbers - A's stack's range, or A's own when A keeps one. It does "
                "not move while you step A.",
                "Every side re-fits to min/max across every compared side, every step. No side "
                "clips, none is favoured.",
                "Every side at its own fit (the fit buttons choose which). The sides are not on "
                "one scale and the line below says so." };
            firstSeg = true;
            rowLabel("rule");
            const int ruleLit = rangeRuleLit(scope);
            for (const auto& r : rangeRuleSegs(scope)) {
                const char* tip = scope == RS_Stack ? RULE_TIP_STACK[r.first == RR_OneRange ? 1 : 0]
                                : scope == RS_Compared ? RULE_TIP_AB[std::clamp(r.first, 1, 3)]
                                : nullptr;
                if (seg(r.second + "##rrule", r.first < 0 || r.first == ruleLit, false, r.first >= 0, tip)) {
                    if (scope == RS_Stack) setRangeRule(r.first, im);
                    else                   setCompareRule(r.first);
                }
            }

            // ---- in force: the range on screen, and why -----------------------
            rowLabel("in force");
            const InForce f = inForceOf(*im);
            ImGui::PushTextWrapPos(0.0f);
            if (f.amber) ImGui::TextColored(AB_AMBER, "%s", f.text.c_str());
            else         ImGui::TextUnformatted(f.text.c_str());
            ImGui::PopTextWrapPos();
            if (!f.warn.empty()) {
                ImGui::SetCursorPosX(rowX + labelW);
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextColored(AB_AMBER, "%s", f.warn.c_str() + (f.warn.rfind(" · ", 0) == 0 ? 4 : 0));
                ImGui::PopTextWrapPos();
            }
        }
        const std::string tail = rangeScopeTail(im);
        const bool eachRule = rangeEachRule(im), unionRule = rangeUnionRule(im);
        // EnterReturnsTrue is not allowed on InputScalar-family widgets (asserts in
        // debug builds); edit a shadow buffer and commit on deactivate-after-edit.
        static float bwEdit[2];
        static bool bwEditing = false;
        if (!bwEditing) { bwEdit[0] = effBlack(*im); bwEdit[1] = effWhite(*im); }
        ImGui::SetNextItemWidth(-1);
        ImGui::InputFloat2("##bw", bwEdit, "%.5g");
        bwEditing = ImGui::IsItemActive();
        if (ImGui::IsItemDeactivatedAfterEdit() && bwEdit[1] > bwEdit[0])
            setRange(*im, bwEdit[0], bwEdit[1]);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("black / white -> %s%s", tail.c_str(),
                              eachRule || unionRule ? "\n(a typed range is one range: the rule moves to it)" : "");
        {   // SIX buttons in TWO rows of three, measured from the panel and
            // never wider than it. The split is by what the button ANSWERS,
            // which is what the eye is looking for: the top row are the three
            // FITS (they read the pixels), the bottom row the three fixed
            // conventions (they do not). One row of six put "Med" between
            // "Auto %" and "0-1" and read as a list of unrelated presets.
            float bw = (ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x) / 3.0f;
            bw = std::max(bw, ImGui::GetFontSize() * 2.0f);
            // ...each lit by the lamp table (rangeButtonLit, #321 §3.2): under
            // one range its own answer IS the range in force (#248, compared,
            // never remembered); under a fitting rule the fit chosen; under the
            // union Auto, as a fact. ButtonHovered is pushed to the same colour
            // as Button: without it a lit button reverts to the ordinary hover
            // tint under the cursor and reads as having just gone OFF.
            const float eb = effBlack(*im), ew = effWhite(*im);
            auto lit = [&](int btn) {
                bool on = rangeButtonLit(*im, btn, eb, ew);
                if (on) {
                    const ImVec4 a = ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive);
                    ImGui::PushStyleColor(ImGuiCol_Button, a);
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, a);
                }
                return on;
            };
            static const char* UNION_FIT_TIP =
                "the union is min-max over every side; for a percentile or median fit per side "
                "choose \"each side fits itself\"";
            // A fit button: under a fitting rule it CHOOSES the fit; otherwise
            // it reads `im` (or, linked, every open image) and writes the answer.
            auto fitButton = [&](const char* label, int btn, int flavor, auto&& fit, const char* what) {
                bool on = lit(btn);
                ImGui::BeginDisabled(!rangeButtonEnabled(*im, btn));
                if (ImGui::Button(label, ImVec2(bw, 0))) {
                    if (eachRule) setFlavor(flavor);
                    else if (!unionRule) { float lo = im->vmin, hi = im->vmax; fit(lo, hi); setRange(*im, lo, hi); }
                }
                ImGui::EndDisabled();
                if (on) ImGui::PopStyleColor(2);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    if (unionRule && btn != RB_Auto) ImGui::SetTooltip("%s", UNION_FIT_TIP);
                    else if (unionRule) ImGui::SetTooltip("the union: min-max over every compared side");
                    else if (eachRule) ImGui::SetTooltip("draw every %s at its own %s",
                                                         rangeScopeOf(im) == RS_Compared ? "side" : "frame", what);
                    else if (app.linkRange) ImGui::SetTooltip("%s over all open images -> %s", what, tail.c_str());
                    else ImGui::SetTooltip("%s of this frame -> %s", what, tail.c_str());
                }
            };
            fitButton("Auto", RB_Auto, AF_MinMax, [&](float& lo, float& hi) {
                if (app.linkRange)                       // fit every image, not just this one
                    for (const auto& d : app.images) { lo = std::min(lo, d->vmin); hi = std::max(hi, d->vmax); }
            }, "min/max");
            ImGui::SameLine();
            // ...and the same fit with the tails cut off. One hot pixel is
            // enough to make "Auto" useless, and cutting it is a DIFFERENT
            // answer rather than a better one - min/max is the only fit that
            // shows every pixel you have - so both stay on the row (#245).
            fitButton("Auto %", RB_AutoPct, AF_Pct, [&](float& lo, float& hi) {
                autoPercentileFit(*im, lo, hi);
            }, "0.1-99.9%");
            ImGui::SameLine();
            // ...and the third question neither of them asks: not "what is in
            // the picture" but "where do I want the bulk of it to sit" (#252).
            fitButton("Med", RB_Median, AF_Median, [&](float& lo, float& hi) {
                medianFit(*im, lo, hi);
            }, "median -> target");

            auto fixedButton = [&](const char* label, int btn, float b, float w) {
                bool on = lit(btn);
                if (ImGui::Button(label, ImVec2(bw, 0))) setRange(*im, b, w);
                if (on) ImGui::PopStyleColor(2);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s -> %s%s", label, tail.c_str(),
                                      eachRule || unionRule ? "\n(a fixed range is one range: the rule moves to it)" : "");
            };
            fixedButton("0-1", RB_0_1, 0, 1);
            ImGui::SameLine();
            fixedButton("0-255", RB_0_255, 0, 255);
            ImGui::SameLine();
            fixedButton("0-65535", RB_0_65535, 0, 65535);
        }
        {   // The Med fit's parameters, directly UNDER the button that uses
            // them and in the order the sentence is read: "put the median at
            // <target>, measuring up from <black>". Editing them re-fits
            // nothing on its own - Med is the button, these are its numbers -
            // but the row above answers by comparison, so a changed parameter
            // shows immediately as the lamp going out.
            const ImGuiStyle& st = ImGui::GetStyle();
            const float numW = ImGui::GetFontSize() * 3.6f;
            float comboW = ImGui::GetContentRegionAvail().x - 2 * numW
                         - ImGui::CalcTextSize("target").x - ImGui::CalcTextSize("black").x
                         - 2 * st.ItemInnerSpacing.x - 3 * st.ItemSpacing.x;
            comboW = std::max(comboW, ImGui::GetFontSize() * 5.0f);
            // EnterReturnsTrue is not allowed on InputScalar-family widgets
            // (asserts in debug builds), so these edit shadow buffers and
            // commit on deactivate-after-edit - the bwEdit pattern above.
            static float tgtEdit = 0.5f;
            static bool tgtEditing = false;
            if (!tgtEditing) tgtEdit = app.medTarget;
            ImGui::TextUnformatted("target");
            ImGui::SameLine(0, st.ItemInnerSpacing.x);
            ImGui::SetNextItemWidth(numW);
            ImGui::InputFloat("##medtarget", &tgtEdit, 0.0f, 0.0f, "%.3g");
            tgtEditing = ImGui::IsItemActive();
            // The open interval (0, 1): 0 divides, and 1 means "white = the
            // median", i.e. half the picture clipped. A value outside it is
            // simply not taken, and the line above puts the one in force back
            // in the field the moment it is let go.
            if (ImGui::IsItemDeactivatedAfterEdit() && tgtEdit > 0.0f && tgtEdit < 1.0f)
                app.medTarget = tgtEdit;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("where the median lands on the 0..1 display bar,\n"
                                  "before gamma. Must be inside (0, 1)");

            ImGui::SameLine();
            ImGui::TextUnformatted("black");
            ImGui::SameLine(0, st.ItemInnerSpacing.x);
            int bm = app.medBlackMode;
            ImGui::SetNextItemWidth(comboW);
            if (ImGui::Combo("##medblack", &bm, "value\0min\0min 0.1%\0"))
                app.medBlackMode = bm;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("value: the number beside this box\n"
                                  "min: the measured minimum of the pixels\n"
                                  "min 0.1%%: the 0.1 percentile - the one to use when a\n"
                                  "  cold pixel or a dead column owns the minimum");

            ImGui::SameLine();
            static float bvEdit = 0.0f;
            static bool bvEditing = false;
            if (!bvEditing) bvEdit = app.medBlackValue;
            ImGui::BeginDisabled(app.medBlackMode != MB_Value);
            ImGui::SetNextItemWidth(numW);
            ImGui::InputFloat("##medblackval", &bvEdit, 0.0f, 0.0f, "%.5g");
            bvEditing = ImGui::IsItemActive();
            if (ImGui::IsItemDeactivatedAfterEdit() && std::isfinite(bvEdit))
                app.medBlackValue = bvEdit;
            ImGui::EndDisabled();
        }

        const int g = displayGammaPreset(app.dispGamma);
        ImGui::TextUnformatted("gamma"); ImGui::SameLine();
        if (ImGui::RadioButton("1.0", g == 0) && g != 0) {
            app.dispGamma = 1.0f;
            settingsDisplayGuiChanged(SK_gamma, "appearance.displayGamma");
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("2.2", g == 1) && g != 1) {
            app.dispGamma = 2.2f;
            settingsDisplayGuiChanged(SK_gamma, "appearance.displayGamma");
        }
        if (g < 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("custom %s", displayGammaText(app.dispGamma).c_str());
        }
        {   // only share the row if the checkbox actually fits (fails at 200% DPI)
            const ImGuiStyle& st = ImGui::GetStyle();
            float need = ImGui::GetFrameHeight() + st.ItemInnerSpacing.x +
                         ImGui::CalcTextSize("grid (G)").x + st.ItemSpacing.x;
            float used = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x -
                         ImGui::GetCursorStartPos().x;
            if (ImGui::GetContentRegionAvail().x - used >= need) ImGui::SameLine();
            if (ImGui::Checkbox("grid (G)", &app.showGrid))
                settingsDisplayGuiChanged(SK_pixelGrid, "appearance.pixelGrid");
        }
    } else {
        ImGui::TextDisabled("no image");
    }

}

