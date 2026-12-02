// core/main.cpp から #include される断片。単独ではコンパイルしない。担当: パネル/解析
// What the Projection panel SAID about the slots on the last frame it drew -
// the same grammar as g_histSideProbe ("rowX;" per table side, "curves=",
// "said-no-curve=", "emph=", "plane="), because it guards the same equation:
// rows ⊆ curves ∪ said-no-curve. The projection was the panel issue #60 caught
// giving slots table rows while the plots drew A and B and said NOTHING about
// the letters they left off - the exact silence the histogram had already been
// cured of, unguarded here because no probe existed to assert it.
static std::string g_projSideProbe;

// What the profile plots DREW, one entry per side per plane per axis, on the
// last frame they drew. g_projSideProbe above answers "which LETTERS did the
// panel speak about"; this answers the question underneath it - "and did that
// letter's curve have any points" - which is the one the 2026-09-29 report is
// about: the panel's frame, its axes and its whole statistics table were there
// and ONLY the curves were gone. A table full of correct numbers over an empty
// plot is precisely the defect, so the assertion has to be about the PAINT -
// the shape --verify-selftest V29 uses for the Files rows
// (g_filesStackRowProbe): the drawing records what it handed the draw list.
//
// It records, and changes nothing that is shown.
struct ProjCurveProbe {
    std::string side;        // "A", "B", ... - the position, as ProjSide names it
    std::string plane;       // "R", "Gr", "Gb", "B", "ch0", ...
    bool horizontal = false; // which of the two profiles
    int points = 0;          // points handed to AddPolyline, over every stroke
    int strokes = 0;         // separate polylines: a break in the curve adds one
    int lattice = 0;         // positions this plane has AT ALL (0 = the pass
                             // never landed on it in this region)
    int finite = 0;          // ...of which this many hold a finite sample
    int stride = 0;          // decimation, over this plane's OWN samples
    // The DATA x of the first and last point drawn - a column or row number,
    // never a packed index. This is what "the x axis is not compressed" means
    // as a measurement: an RGGB Gr curve starts at column 1, not at 0.
    int xFirst = -1, xLast = -1;
    int sideIdx = -1;        // this side's place in the panel's side list, so a
                             // notice about the curve can reach the side's own
                             // region size rather than A's
    int seriesIdx = -1;      // ...and the plane's slot ON THAT SIDE, so the same
                             // notice can ask whether THIS PLANE has numbers.
                             // Looking the name up again where it is needed is
                             // the re-derivation ARCHITECTURE.md forbids, and
                             // the side's own properties are the wrong answer:
                             // a measured side still has planes with nothing.
    float px0 = 0, px1 = 0, py0 = 0, py1 = 0;   // the plot rect, in screen px
    float xmin = 0, xmax = 0;                   // ...and the axis it carries, so
                                                // a test can aim at a column
};
static std::vector<ProjCurveProbe> g_projCurveProbe;
// ...and the hover readout, as it was BUILT. What the panel says at a column
// where a plane has no sample is a sentence, and a sentence nothing asserts is
// a sentence that drifts.
static std::string g_projHoverProbe;
// ...and the "no profile" notices, one per refused side, joined by '|'. The
// LETTERS alone are not enough to assert: the defect this catches was the
// reason being read from sides[1] whatever side it was about, which printed an
// empty string for C and later and is invisible in a list of letters.
static std::string g_projUnavailProbe;
// ...and the "no curve" sentence, per axis, as it was BUILT. Same reason: the
// letters say WHICH plane was left off and the sentence says why, and the why
// is the part that was making claims about the sensor that were not true.
static std::string g_projNoCurveProbe;
// ...and the p-p ("in view") lines, as PRINTED, in print order, joined by '|'
// and each prefixed with its axis and the side it is about ("H@B R in view [0
// .. 15]: p-p 28 ..."). They used to be A's lines whichever pane they were
// under, and absent from every other pane (#286): the count alone cannot say
// WHOSE numbers a pane printed, and the sentence can.
static std::string g_projSpreadProbe;
// ...the pooled-row footnote, which has to name every side it is about, and the
// x axis titles, which have to name the side whose grid they are warning about.
// Both were sentences standing on A alone.
static std::string g_projFootProbe;
static std::string g_projXAxisProbe;
// ...and the off-plot slot notice, which carries the same two clauses the
// per-plot one does ("their numbers are below", "pick ONE plane above") and had
// no gate on either, and the dimensions line, whose "(ROI)" was A's answer for
// every side's row.
static std::string g_projOffProbe;
static std::string g_projDimsProbe;
// ...the y axis title, whose dtype clause is about THE SIDES THIS PLOT CARRIES
// and was built from A and B on every pane, and the plane-count notice, whose
// set is "every side with fewer planes than the most" and which printed ONE
// global minimum for the whole set. Both are sentences whose operands were not
// what they were printed about, which no count of letters can show.
static std::string g_projYAxisProbe;
static std::string g_projMismatchProbe;

// Does series `s` carry a sample at profile index `i` AT ALL? The mosaic's
// answer, not the data's: for a Bayer plane every other index is a position the
// plane does not exist at, which is a different statement from "the value there
// is NaN". The phase words are recorded by the projection pass out of
// cfaChannelAt itself (core/app/state.h, ProjState::hPhase), so this is the one
// spelling of the phase on this side of the panel.
static bool projHasSample(const App::ProjState& S, int s, bool horizontal, int i) {
    if (s < 0 || s >= 5) return false;
    const uint32_t ph = (horizontal ? S.hPhase : S.vPhase)[s];
    if (!ph) return false;             // the pass never landed on this plane at
                                       // all: it has NO position here (below)
    const int cell = std::max(1, S.cell);
    return ((ph >> (i % cell)) & 1u) != 0;
}
// Did the pass land on this plane at ALL? An empty phase word used to be read
// as "no constraint - walk every position", and on a mosaic that is exactly
// backwards. The plane loop is `lo = cfaChannelAt(x, y); hi = lo + 1`, so a
// pass only ever visits the ONE plane each pixel belongs to - and a region the
// pass cannot reach a plane in leaves that plane's word at zero.
//
// A 1 px high ROI does it: the H pass runs `for (dy = 0; dy < cell && y + dy <
// rh; dy++)`, so at rh == 1 only dy == 0 runs, only even rows are seen, and an
// RGGB frame's Gb and B never enter the loop. Read as "no constraint" they then
// claimed every column of the region - "Gb@A: 16 of column 16" in the same
// sentence as "fewer samples than two" - and the hover said "no finite pixel in
// column 6", which is a statement about the sensor and is not true. A 1 px band
// is a supported gesture (see canvas.inc on the old 3px rule), and quad Bayer
// reaches this at 1-2 px on either axis.
//
// Three different facts, three different answers, and this is what tells the
// first from the other two:
//   never visited   - this region holds no position of this plane
//   visited, NaN    - it holds positions and no measurement at them
//   visited, finite - it holds samples (and then only adjacency can refuse)
static bool projPhaseSeen(const App::ProjState& S, int s, bool horizontal) {
    if (s < 0 || s >= 5) return false;
    return (horizontal ? S.hPhase : S.vPhase)[s] != 0;
}
// ...and how many of them a profile of `n` entries holds, which is what the
// decimation has to be computed against: a plane's OWN sample count, not the
// image's column count. n/cell of them for Bayer, and - because a quad Bayer
// plane is two columns wide - 2n/cell there, which is why this counts the bits
// instead of dividing by the cell.
static int projSampleCount(const App::ProjState& S, int s, bool horizontal, int n) {
    if (s < 0 || s >= 5 || n <= 0) return 0;
    const uint32_t ph = (horizontal ? S.hPhase : S.vPhase)[s];
    if (!ph) return 0;                 // no position at all - see projPhaseSeen
    const int cell = std::max(1, S.cell);
    int c = 0;
    for (int p = 0; p < cell && p < 32; p++)
        if ((ph >> p) & 1u) c += (n - p + cell - 1) / cell;
    return c;
}

// Both clipboard surfaces use these same values and availability statements.
// H/V here name the direction of the BANDING, not the profile's plot axis.
static std::string projNoiseStatus(const App::ProjState& P, int plane) {
    if (plane < 0 || plane >= P.nSeries || plane >= 4)
        return "unavailable: pooled planes";
    const auto& n = P.noise[(size_t)plane];
    if (!n.valid()) return n.reason();
    std::string s = n.ratioValid() ? "ok" : "unavailable: RN = 0";
    if (n.clamped()) {
        s += "; negative variance clamped:";
        if (n.pClamped) s += " pixel";
        if (n.rowClamped) s += " row";
        if (n.colClamped) s += " column";
    }
    s += "; " + std::to_string(n.width) + "x" + std::to_string(n.height) +
         " plane pixels, full ROI";
    return s;
}

// The clipboard spelling. The table spells the same value through
// projNoiseCell and its column (issue #313), so there is no display mode here.
static std::string projNoiseValue(const App::ProjState& P, int plane, bool row) {
    if (plane < 0 || plane >= P.nSeries || plane >= 4) return "-";
    const auto& n = P.noise[(size_t)plane];
    if (!n.ratioValid()) return "-";
    char buf[80];
    snprintf(buf, sizeof buf, "%.9g", row ? n.rowRatio() : n.colRatio());
    return buf;
}

static void projNoiseTooltip(const App::ProjState& P, int plane, bool row) {
    ImGui::SetTooltip("%s = %s / pixel residual sigma. Dimensionless.\n"
                      "One-frame spatial estimate for a flat field, NOT a separation\n"
                      "of fixed pattern and temporal/read noise. H/V vendor names vary.\n"
                      "Computed from full ROI means, even when plot reduce is max/min.\n%s",
                      row ? "HFPN/RN" : "VFPN/RN",
                      row ? "row (horizontal banding) sigma" : "column (vertical banding) sigma",
                      projNoiseStatus(P, plane).c_str());
}

// One side of the Projection panel: A, B, or a lettered slot. Built ONCE, above
// everything, and the plots, the legend, the mismatch notices and the statistics
// table all walk this one list - so the table can never give a letter numbers
// that the plots have no opinion about. This is the histogram's HistSide, and
// it is the same list for the same reason.
struct ProjSide {
    const App::ProjState* S;
    std::string name;                 // "A", "B", "C", ... - the POSITION
    std::string label;                // the stack this side is looking at
    bool stale = false;
    ImU32 ink = 0;
};

// The region EVERY side was measured over, as the TSV header says it. A
// function because it is the one sentence in this panel that is both exported
// and unreachable from a selftest - the clipboard is built inside a button -
// and because `roiUsed` is per side: recomputeProjectionIfNeeded clamps the
// selected rectangle into each side's own frame and drops it when the clamp
// leaves nothing, so a side the ROI falls outside of is measured over its whole
// image while A is not. One sentence naming A's region labelled every other
// side's rows with a region they were not measured over.
static std::string projRegionSaid(const std::vector<ProjSide>& sides) {
    std::string out;
    for (const ProjSide& sd : sides) {
        char r[128];
        if (sd.S->roiUsed)
            snprintf(r, sizeof r, "; %s ROI (%d,%d) %dx%d", sd.name.c_str(),
                     sd.S->rx, sd.S->ry, sd.S->rw, sd.S->rh);
        else
            snprintf(r, sizeof r, "; %s whole image %dx%d", sd.name.c_str(),
                     sd.S->rw, sd.S->rh);
        out += r;
    }
    return out;
}

// The word a frame-statistics cell carries while its full-pixel pass is still
// running (issue #283, ProjState::fPending). ASCII on purpose: it is drawn with
// the panel font and pasted into TSV readers, and both take "..." as it is.
static const char* const PROJ_FRAME_PENDING = "computing...";

// ONE row of the "Copy table (TSV)" text, for one side and one series. A
// function rather than inline in the button so --projframe-selftest can read
// the exact bytes the clipboard gets: the claim under test is that a pending
// side's frame cells say "computing..." and never the previous region's number.
// Column order is the header's in drawPanelProjection.
static std::string projTsvRow(const App::ProjState& S, const char* side, bool stale, int i) {
    const App::ProjState::Stats& f = S.fStat[i];
    const App::ProjState::Stats& vv = S.vStat[i];
    const App::ProjState::Stats& hh = S.hStat[i];
    // Retain an all-invalid plane: the noise cells explain why
    // the measurement is unavailable instead of hiding its row.
    auto n6 = [](const App::ProjState::Stats& st, double v, char* out, size_t cap) {
        if (st.valid) snprintf(out, cap, "%.9g", v);
        else          snprintf(out, cap, "-");
    };
    // the frame cells: a number, "-", or - while the pass runs - the word
    auto nf = [&](double v, char* out, size_t cap) {
        if (S.fPending) snprintf(out, cap, "%s", PROJ_FRAME_PENDING);
        else            n6(f, v, out, cap);
    };
    char b[640];
    char m[40], sf[40], sv[40], sh[40], pf[40], pv2[40], ph[40], qf[40], qv[40], qh[40],
         nfr[40];
    nf(f.mean, m, sizeof m);
    nf(f.sd, sf, sizeof sf);  n6(vv, vv.sd, sv, sizeof sv);  n6(hh, hh.sd, sh, sizeof sh);
    nf(f.pct, qf, sizeof qf); n6(vv, vv.pct, qv, sizeof qv); n6(hh, hh.pct, qh, sizeof qh);
    nf(f.pp, pf, sizeof pf);  n6(vv, vv.pp, pv2, sizeof pv2); n6(hh, hh.pp, ph, sizeof ph);
    // n_frame: how many samples the frame columns are over - every finite
    // pixel of this plane in the region, which is the evidence that they are
    if (S.fPending)   snprintf(nfr, sizeof nfr, "%s", PROJ_FRAME_PENDING);
    else if (f.valid) snprintf(nfr, sizeof nfr, "%zu", f.n);
    else              snprintf(nfr, sizeof nfr, "-");
    // a stale side's numbers carry the caveat INTO the paste - a
    // dimmed pixel does not survive the clipboard, the word does
    snprintf(b, sizeof b, "%s%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s",
             side, stale ? " (stale)" : "",
             S.seriesNames[i], m, sf, sv, sh, qf, qv, qh, pf, pv2, ph, nfr);
    return std::string(b) + "\t" + projNoiseValue(S, i, true) + "\t" +
           projNoiseValue(S, i, false) + "\t" + projNoiseStatus(S, i) + "\n";
}

// One value cell of the statistics tables: a number, "-", or the pending word.
// Decided for every row before the table is drawn, so a column can take its
// decimals and its point x from all of them (issue #313).
struct ProjCell {
    enum Kind : unsigned char { Dash, Pending, Num };
    Kind kind = Dash;
    double v = 0;
    bool clamped = false;      // the HFPN/RN "*": a negative variance was clamped
    signed char noise = -1;    // 1: an HFPN/RN cell, 0: VFPN/RN - it has their tooltip
};
static ProjCell projCellNum(double v) {
    ProjCell c;
    c.kind = ProjCell::Num;
    c.v = v;
    return c;
}
static ProjCell projCellPending() {
    ProjCell c;
    c.kind = ProjCell::Pending;
    return c;
}
static const char* projCellWord(const ProjCell& c) {
    return c.kind == ProjCell::Pending ? PROJ_FRAME_PENDING : "-";
}
// projNoiseValue's cases, as a cell: "-" exactly where it says "-", and the
// unrounded ratio otherwise - the column decides how it is spelled
static ProjCell projNoiseCell(const App::ProjState& P, int plane, bool row) {
    ProjCell c;
    c.noise = row ? 1 : 0;
    if (plane < 0 || plane >= P.nSeries || plane >= 4) return c;
    const auto& n = P.noise[(size_t)plane];
    if (!n.ratioValid()) return c;
    c.kind = ProjCell::Num;
    c.v = row ? n.rowRatio() : n.colRatio();
    c.clamped = n.clamped();
    return c;
}
struct ProjTableRow {
    const App::ProjState* S = nullptr;
    std::string side, plane;
    int i = -1;                // the series, or < 0 for a plane this side has not got
    bool horizontal = false;   // the per-axis table's axis
    bool stale = false;
    std::vector<ProjCell> c;
};
// The two tables' columns between frames, by table and header ("w/HFPN/RN",
// "a/mean (axis)"); NumColState's own key says which comparison it is for.
static std::map<std::string, NumColState> g_projNumCols;
static void drawProjCell(const ProjCell& c, const NumCol& col, const App::ProjState* S, int plane) {
    if (c.kind == ProjCell::Num) textNumAligned(col, c.v, c.clamped ? "*" : "");
    else                         ImGui::TextDisabled("%s", projCellWord(c));
    if (S && c.noise >= 0 && ImGui::IsItemHovered()) projNoiseTooltip(*S, plane, c.noise == 1);
}

static void drawPanelProjection() {
    drawDecodedVideoBanner();   // values that are not DN say so first (#335)
    g_projSideProbe.clear();
    g_numAlignProbe.clear();
    g_projCurveProbe.clear();
    g_projHoverProbe.clear();
    g_projUnavailProbe.clear();
    g_projNoCurveProbe.clear();
    g_projSpreadProbe.clear();
    g_projFootProbe.clear();
    g_projXAxisProbe.clear();
    g_projYAxisProbe.clear();
    g_projMismatchProbe.clear();
    g_projOffProbe.clear();
    g_projDimsProbe.clear();
    ImageDoc* im = cur();
    if (!im || im->w < 1 || im->h < 1) { ImGui::TextDisabled("no image"); return; }
    const char* modes[3] = { "mean", "max", "min" };
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
    if (ImGui::BeginCombo("reduce", modes[std::clamp(app.projMode, 0, 2)])) {
        for (int i = 0; i < 3; i++)
            if (ImGui::Selectable(modes[i], app.projMode == i)) app.projMode = i;
        ImGui::EndCombo();
    }
    ImGui::SameLine(); ImGui::Checkbox("H", &app.showProjH);
    ImGui::SameLine(); ImGui::Checkbox("V", &app.showProjV);
    ImageDoc* Bim = abStatsB();
    pumpCompareSlotRestore();
    // The slots resolve exactly as B does - follow-frame included - and the
    // cache is per SLOT, indexed by the letter (= position in cmpExtra), so a
    // followed sibling recomputes into ITS slot and a slot A stands on keeps
    // its cache. A slot that is also B keeps its own column: see the histogram.
    std::vector<ResolvedSlot> xslots = resolveSlots();
    app.projExtra.resize(app.cmpExtra.size());
    recomputeProjectionIfNeeded(im, app.proj[0]);
    // The extras follow B's rule exactly: skipped while frames are being
    // stepped, so N slots cannot turn a held arrow key into N recomputes.
    if (!abStepBusy())
        for (const ResolvedSlot& rs : xslots)
            if (rs.idx < app.projExtra.size())
                recomputeProjectionIfNeeded(rs.doc, app.projExtra[rs.idx]);
    // skipped while frames are being stepped (see abStepBusy), except on the
    // first fill - an empty B plot would be worse than a stale one
    if (Bim && (!abStepBusy() || app.proj[1].uid == 0))
        recomputeProjectionIfNeeded(Bim, app.proj[1]);
    const App::ProjState& P = app.proj[0];
    const App::ProjState& PB = app.proj[1];
    const bool bStale = Bim && (PB.uid != Bim->uid || g_abFollowDiverged);
    const std::string bLabel = Bim ? abDocLabel(Bim) : std::string();
    // ---- the sides, once. Order is slot order (A, B, C...) and nothing below
    // re-sorts it: arming a letter must not move the panes already on screen.
    // A lagging side may lag as long as it is VISIBLY not current (ruling A4),
    // so `stale` is the whole of that - the follow diverged, the cache is a
    // different document, or the step throttle is holding the recompute back -
    // and it drives the band, the legend and the table's dimming alike.
    std::vector<ProjSide> sides;
    sides.push_back({ &P, "A", abDocLabel(im), false, slotInk(0) });
    if (Bim) sides.push_back({ &PB, "B", bLabel,
                               bStale || (abStepBusy() && app.proj[1].uid != 0),
                               slotInk(1) });
    for (const ResolvedSlot& rs : xslots)
        if (rs.idx < app.projExtra.size())
            sides.push_back({ &app.projExtra[rs.idx], slotName(rs.idx), abDocLabel(rs.doc),
                              slotFollowDiverged(rs.idx) || abStepBusy(),
                              slotInk(rs.idx + 2) });
    const size_t nSides = sides.size();
    ImGui::SameLine();
    {   // the sampled region of EVERY side, not of A and B: "A 512x512 B 512x512"
        // was the two-image spelling, and a third slot of another size was the
        // one thing this line existed to make visible.
        // ...and WHOSE region is an ROI, per side. roiUsed is NOT a property
        // of the selection: recomputeProjectionIfNeeded clamps the rectangle
        // into each side's own frame and drops it when the clamp leaves nothing
        // (`cw > 0 && chh > 0`), so a side smaller than the ROI, or one the ROI
        // falls outside of, is measured over its WHOLE IMAGE while A is not.
        // Printing A's answer for the row made this line call those sides' full
        // frames an ROI - and the sizes beside it are exactly where a reader
        // would go looking for the discrepancy.
        std::string dims;
        for (const ProjSide& sd : sides) {
            if (!dims.empty()) dims += "  ";
            dims += sd.name + " " + std::to_string(sd.S->rw) + "x" +
                    std::to_string(sd.S->rh) + (sd.S->roiUsed ? " ROI" : " whole");
        }
        g_projDimsProbe = dims;
        if (nSides > 1) ImGui::TextDisabled("%s", dims.c_str());
        else            ImGui::TextDisabled("%s  %dx%d", P.roiUsed ? "ROI" : "whole image",
                                            P.rw, P.rh);
    }

    // ---- the sides with no profile at all, and WHY (ProjState::unavail) ---
    // The decimated remote preview of a mosaic: the phase is gone, so there is
    // nothing to draw for THAT SIDE that would not be one plane's values under
    // another's name.
    //
    // PER SIDE, and the panel goes on. Returning here because A is a preview
    // took B's and C's curves and their whole statistics table with it, and
    // said nothing about having done so - a slot that was measured perfectly
    // well, blanked because a different slot is a preview. And the reason is
    // read from THE SIDE IT IS ABOUT: taking it from sides[1] printed an empty
    // string whenever the refused side was C or later.
    {
        std::string un;
        for (const ProjSide& sd : sides) {
            if (sd.S->unavail.empty()) continue;
            if (!un.empty()) un += ",";
            un += sd.name;
            if (!g_projUnavailProbe.empty()) g_projUnavailProbe += "|";
            g_projUnavailProbe += sd.name + ": no profile - " + sd.S->unavail;
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(AB_AMBER, "%s: no profile - %s", sd.name.c_str(),
                               sd.S->unavail.c_str());
            ImGui::PopTextWrapPos();
        }
        if (!un.empty()) g_projSideProbe += "unavail=" + un + ";";
    }

    // value axis: a rescaling y axis makes profiles impossible to compare
    const char* ymodes[3] = { "auto", "display range", "fixed" };
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
    if (ImGui::BeginCombo("value axis", ymodes[std::clamp(app.projYMode, 0, 2)])) {
        for (int i = 0; i < 3; i++)
            if (ImGui::Selectable(ymodes[i], app.projYMode == i)) {
                if (i == 2 && app.projYMode != 2) {   // seed 'fixed' from what is shown
                    app.projYLo = std::min(P.hMin, P.vMin);
                    app.projYHi = std::max(P.hMax, P.vMax);
                }
                app.projYMode = i;
            }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("auto: fits the data (H and V share one scale)\n"
                          "display range: the black/white points - link those across images\n"
                          "and every image's profile lands on the same axis\n"
                          "fixed: whatever you type below");
    if (app.projYMode == 2) {
        ImGui::SameLine();
        // shadow buffer: committing per keystroke would re-project the image on
        // every digit typed
        static float pv[2] = {};
        static bool pvEditing = false;
        if (!pvEditing) { pv[0] = app.projYLo; pv[1] = app.projYHi; }
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11);
        ImGui::InputFloat2("##projy", pv, "%.5g");
        pvEditing = ImGui::IsItemActive();
        if (ImGui::IsItemDeactivatedAfterEdit() && pv[1] > pv[0]) {
            app.projYLo = pv[0]; app.projYHi = pv[1];
        }
    }

    static const ImU32 CFA_COLS[4] = { IM_COL32(255, 92, 92, 220), IM_COL32(120, 230, 120, 220),
                                       IM_COL32(60, 180, 140, 220), IM_COL32(92, 155, 255, 220) };
    static const ImU32 RGB_COLS[3] = { IM_COL32(255, 92, 92, 210), IM_COL32(79, 221, 107, 210),
                                       IM_COL32(92, 155, 255, 210) };
    // A series only ONE side has never gets a plane hue - a plane hue means
    // "A's plane of this name", and lending it to a plane A does not have is
    // the mixing the canon forbids. But ONE neutral colour for all of them is
    // no better: with A mono (or RGB) and B a mosaic, B's R, Gr, Gb and B were
    // four curves in one grey, overlaid and impossible to tell apart. Four
    // neutral tones, separated by LUMINANCE rather than by hue so they still
    // read as "not a plane colour", and named in the plane legend below.
    static const ImU32 ODD_COLS[4] = { IM_COL32(232, 236, 241, 215),
                                       IM_COL32(176, 184, 194, 212),
                                       IM_COL32(126, 135, 147, 212),
                                       IM_COL32(86, 94, 106, 220) };
    bool cfa = im->ch == 1 && im->cfa != 0;
    int plots = (app.showProjH ? 1 : 0) + (app.showProjV ? 1 : 0);
    if (!plots) { ImGui::TextDisabled("enable H or V"); return; }

    // ---- plane selector, and it is the HISTOGRAM'S (ruling 2 on #60,
    // 2026-08-14: 「ヒストグラムと共有」). Narrowing to one plane is a statement
    // about what is being compared, not about which panel is being read - two
    // panels quietly holding two different planes would put one comparison on
    // screen twice with two different subjects. It is also what unblocked the
    // N overlay below: four planes times five slots times two axes is forty
    // curves, so slots share an axis only when ONE plane is on it, and until
    // this panel had a way to say which plane, there was no way to get there.
    // Like the histogram's, it filters only what is DRAWN: every plane is
    // computed either way and the table below keeps all of them.
    app.histPlane = std::clamp(app.histPlane, -1, std::max(P.nSeries - 1, -1));
    if (P.nSeries > 1) {
        ImGui::SameLine();
        const char* selName = app.histPlane < 0 ? "all" : P.seriesNames[app.histPlane];
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5);
        if (ImGui::BeginCombo("plane##proj", selName)) {
            if (ImGui::Selectable("all", app.histPlane < 0)) app.histPlane = -1;
            for (int s = 0; s < P.nSeries; s++)
                if (ImGui::Selectable(P.seriesNames[s], app.histPlane == s)) app.histPlane = s;
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Which plane the curves show - the SAME choice as the\n"
                              "Statistics panel's, because it is one comparison.\n"
                              "The profiles are computed for every plane either way;\n"
                              "this chooses what is drawn, and one plane on the axis\n"
                              "is what lets slots past B share it.");
    }
    auto drawn = [&](int s) { return app.histPlane < 0 || app.histPlane == s; };
    int nDrawn = 0;
    for (int s = 0; s < P.nSeries; s++) if (drawn(s)) nDrawn++;
    // WHERE side `si` keeps A's series of the same NAME, or -1 for a series only
    // this side has. One spelling, because the stroke, the hover readout and the
    // legend all have to agree about which curve is which plane - and a legend
    // that names a different plane than the stroke drew is worse than none.
    auto matchA = [&](size_t si, int s) {
        return si == 0 ? s
                       : abSeriesMatch(P.seriesNames, P.nSeries,
                                       sides[si].S->seriesNames[s]);
    };

    // Overlay is only honest when the profiles are the SAME axis: same length
    // and same origin. Different lengths cannot be aligned without knowing the
    // physical mapping between the captures, and stretching one to fit another
    // would invent a correspondence that does not exist. So: fall back to side
    // by side and say why - which now holds every side, not two, so no side
    // loses its curve to a mismatch the way it would if the odd one were simply
    // dropped. Asked of A against EVERY side, because any one of them can be
    // the odd size.
    std::string mismatch;                 // the letters whose axis is not A's
    for (size_t i = 1; i < nSides; i++)
        if (!abProjOverlayable(P, *sides[i].S)) {
            if (!mismatch.empty()) mismatch += ", ";
            mismatch += sides[i].name;
        }
    const bool canOverlay = mismatch.empty();
    const float minSide = AB_MIN_SIDE * app.uiScale;
    bool side = nSides > 1 && (abSideBySide() || !canOverlay);
    // Side by side holds ONE PANE PER SIDE at any N (ruling 1: 「splitの場合は
    // 横並び(A, B, Cなら3つならぶ)」), equal widths, slot order. At large N the
    // panes shrink (ruling 3) and below the minimum the panel says so and
    // retreats to the overlay - except that the narrow fallback yields to
    // correctness: mismatched profiles are never overlaid, however little room
    // there is.
    const float paneW = (ImGui::GetContentRegionAvail().x -
                         ImGui::GetStyle().ItemSpacing.x * (float)(nSides - 1))
                      / (float)std::max<size_t>(nSides, 1);
    bool tooNarrow = side && canOverlay && paneW < minSide;
    if (tooNarrow) side = false;

    // ---- how many sides the SHARED axis can take, by exactly the histogram's
    // two spoken limits: one plane on the axis, and one ink per letter. Neither
    // applies side by side, where a pane holds one side under its own name band
    // and the plane hues mean planes again.
    size_t nPlot;
    const char* offWhy = nullptr;
    if (side) {
        nPlot = nSides;                    // one pane each: nothing is left off
    } else if (nSides > 2 && nDrawn > 1) {
        nPlot = Bim ? 2 : 1;               // the A|B pair the two-image modes mean
        offWhy = "pick ONE plane above and every slot overlays on it";
    } else if (nSides > slotInkCount()) {
        nPlot = slotInkCount();
        offWhy = "the palette runs out - these would repeat a colour already on "
                 "the plot, and two slots in one ink is not a comparison";
    } else {
        nPlot = nSides;
    }
    // ...and the letters that get no curve, SPLIT BY WHY. A slot with no
    // profile of its own is not off the plot because the palette ran out or
    // because four planes are on the axis - it would have nothing to draw
    // either way - so offering it "pick ONE plane above" offers a remedy that
    // cannot work, and promising its numbers promises a row of dashes. Both
    // sentences are the ones the no-curve notice under each plot had to grow
    // gates for; this is the same two gates, in the one other place the panel
    // says it.
    std::string offPlot, offNone, offMsg;
    int nOffPlot = 0, nOffNone = 0;
    for (size_t i = nPlot; i < nSides; i++) {
        const bool noProfile = !sides[i].S->unavail.empty();
        std::string& into = noProfile ? offNone : offPlot;
        (noProfile ? nOffNone : nOffPlot)++;
        if (!into.empty()) into += ", ";
        into += sides[i].name;
    }
    if (!offPlot.empty()) {
        // which of the letters the plot left off actually HAS numbers - asked
        // of the side here, because a side is what this sentence is about
        std::string offNums;
        for (size_t i = nPlot; i < nSides; i++) {
            if (!sides[i].S->unavail.empty()) continue;
            bool any = false;
            for (int k = 0; k < 5 && !any; k++)
                any = sides[i].S->fStat[k].valid || sides[i].S->hStat[k].valid ||
                      sides[i].S->vStat[k].valid;
            if (!any) continue;
            if (!offNums.empty()) offNums += ", ";
            offNums += sides[i].name;
        }
        // "slot"/"slots" off the COUNT of letters in the list, not off a comma
        // in a string: this sentence is printed for a set and said "slot C, D".
        offMsg = std::string(nOffPlot > 1 ? "slots " : "slot ") + offPlot +
                 ": no curve - " + offWhy + ".";
        if (!offNums.empty())
            // "C's" and "C, D's" are BOTH right - English attaches a coordinate
            // possessive to the last element of the list - so there is no rule
            // here to branch on, and the branch printed "C, D' numbers are"
            // with the apostrophe dangling. The has/have choice in the per-plot
            // notice was REUSED from projSayPlaneMismatch (see its comment);
            // this rule was rebuilt on the spot, and the rebuilt one was wrong.
            offMsg += "  " + offNums + "'s numbers are in the table below.";
    }
    if (!offNone.empty()) {
        if (!offMsg.empty()) offMsg += "  ";
        offMsg += std::string(nOffNone > 1 ? "slots " : "slot ") + offNone +
                  ": no curve - no profile at all (see above); "
                  "the plot's limits are not what is keeping it off.";
    }
    g_projOffProbe = offMsg;
    // Which side the image is showing this instant, drawn HEAVY so the overlay
    // says it too (ruling 1: 「表示中のスロットが分かる状態にする(太線等)」).
    // Only on a shared axis: a pane already wears its letter in a band.
    // ...and only while the list really is A, B, ...: blinkSideIndex() counts
    // in the canvas's seats, so with no measurable B its "1" would name C.
    const int emphIdx = side || !Bim ? -1 : abEmphSide();
    const bool emphOn = emphIdx >= 0 && (size_t)emphIdx < nPlot && nSides > 1;
    // Once SLOTS share one axis the colour has to say which SLOT, and it says
    // it with slotInk - the same ink the letter wears on the tiles, in the
    // statistics rows and on the Temporal chart. A and B alone keep exactly the
    // colours they had: A's planes in the plane hues, B lifted from the same
    // hue so R stays R.
    const bool bySlotInk = !side && nPlot > 2;

    // "ch, then side" pairs planes BY NAME, never by index (board 265 /
    // docs/background/project/todo-open.md §24). A is a mosaic with R, Gr, Gb, B and
    // B is a plain 1-channel image with ch0; the old walk ran `for i < maxSeries`
    // and put whatever each side held at index i on consecutive lines, so R:A was
    // followed by ch0:B and the whole point of the order - "R:A directly above
    // R:B, for comparing ONE plane across sides" - said the opposite of the
    // truth. ch0 is not R, and the canon's iron rule is that CFA planes are
    // never mixed; two rows the reader is invited to compare ARE mixed planes.
    //
    // So the row axis is the union of the plane NAMES, in first-appearance order
    // across the sides (arming a letter must not reorder what is already on
    // screen, exactly as for the sides themselves), and abSeriesMatch - the
    // matching predicate everything else in the panel already uses - answers
    // where each side keeps that name. A plane a side does not have gets a row
    // with its name and "-" in every value: dropping it would slide the next
    // plane's numbers onto this side's line, which is the defect restated.
    //
    // `i` is that side's series slot, or -1 for "not on this side"; `plane` is
    // the name the row is about, and is the only thing a -1 row has.
    auto projForEachRow = [&](const std::function<void(const App::ProjState&, const char*,
                                                      int, const char*)>& row) {
        if (app.projStatOrder == 0) {
            for (const auto& sr : sides) {
                for (int i = 0; i < sr.S->nSeries; i++)
                    row(*sr.S, sr.name.c_str(), i, sr.S->seriesNames[i]);
                if (sr.S->allRow) row(*sr.S, sr.name.c_str(), 4, sr.S->seriesNames[4]);
            }
        } else {
            std::vector<const char*> planes;     // the union, in the sides' order
            for (const auto& sr : sides)
                for (int i = 0; i < sr.S->nSeries; i++) {
                    const char* nm = sr.S->seriesNames[i];
                    if (!nm) continue;
                    if (abSeriesMatch(planes.data(), (int)planes.size(), nm) < 0)
                        planes.push_back(nm);
                }
            for (const char* nm : planes)
                for (const auto& sr : sides)
                    row(*sr.S, sr.name.c_str(),
                        abSeriesMatch(sr.S->seriesNames, sr.S->nSeries, nm), nm);
            // the pooled row is always last of its group - it is not a plane,
            // and sorting it among them would invite reading it as one
            for (const auto& sr : sides)
                if (sr.S->allRow) row(*sr.S, sr.name.c_str(), 4, sr.S->seriesNames[4]);
        }
    };
    // reserve the statistics table first: the plots must not push it off-panel.
    //
    // THE ROW COUNT COMES FROM THE WALK, never from a sum of the sides' plane
    // counts. In "ch, then side" the row axis is the UNION OF THE PLANE NAMES
    // times the sides, so A as a mosaic (R, Gr, Gb, B) against a B that was
    // never told it is one (ch0) is five names x two sides = TEN rows, while
    // `P.nSeries + PB.nSeries` said five. The table then hung half its rows
    // below the visible panel - on the very pair the "-" rows exist to make
    // readable. One spelling of the row set, walked twice.
    int tableRowsWalked = 0;
    projForEachRow([&](const App::ProjState&, const char*, int, const char*) {
        ++tableRowsWalked;
    });
    float lineH = ImGui::GetTextLineHeightWithSpacing();
    // wide draws one row per PLANE per side; per-axis draws one per axis too
    const bool wideGuess = app.projStatLayout == 1 ||
                           (app.projStatLayout == 0 &&
                            ImGui::GetContentRegionAvail().x >=
                                ImGui::GetFontSize() * (Bim ? 4.0f : 2.4f) + numColW() * 12 +
                                ImGui::GetStyle().CellPadding.x * 28);
    const int statRows = wideGuess ? tableRowsWalked : tableRowsWalked * plots;
    float statsH = ImGui::GetFrameHeightWithSpacing()      // "profile statistics" separator
                 + ImGui::GetFrameHeightWithSpacing()      // the layout combo
                 + lineH * (statRows + 1)                  // header + one row per axis/channel
                 + lineH * 3;                              // statistics + ratio caveats
    if (!canOverlay) statsH += lineH;                      // the mismatch notice
    if (tooNarrow) statsH += abNarrowNoteH();
    if (!offMsg.empty())
        statsH += ImGui::CalcTextSize(offMsg.c_str(), nullptr, false,
                                      ImGui::GetContentRegionAvail().x).y +
                  ImGui::GetStyle().ItemSpacing.y;
    // ...and the COLOUR rule, once, for the same reason. `a` is matchA's answer.
    auto seriesInk = [&](size_t si, int s, int a, bool tint) -> ImU32 {
        const bool mono = !cfa && P.nSeries == 1;
        ImU32 col = a < 0 ? ODD_COLS[s & 3]
                  : (cfa ? CFA_COLS[a]
                         : (mono ? IM_COL32(215, 220, 225, 230) : RGB_COLS[a]));
        // B on A's plot: keep the plane hue and lift it toward white, so R
        // still reads as R and the pair still separates at a glance. A dash
        // pattern did that job before and lost against a dense profile - the
        // curve simply looked broken. The mono case has no hue to keep (A is
        // already near-white), so B takes the blue the legend flies.
        if (tint && a >= 0) col = mono ? AB_B_INK : abLiftInk(col, 0.45f);
        // ...and past two sides the hue belongs to the LETTER: with one plane
        // on the axis the plane is fixed and named on it, so nothing is lost,
        // and the letter gains the colour it already wears everywhere else in
        // the application.
        if (bySlotInk) col = sides[si].ink;
        return col;
    };
    // The PLANE legend for the sides on one plot. Four planes were overlaid in
    // four hues with nothing on screen naming them: Gr and Gb are a light and a
    // slightly darker green, and no reader can tell which curve is which - on
    // the panel whose whole purpose with a mosaic is comparing the planes.
    // Built from matchA and seriesInk, so it cannot name a colour the stroke
    // did not use. Empty when the colour does NOT mean the plane (bySlotInk) or
    // when only one plane is on the axis and the selector already names it.
    auto planeLegend = [&](const std::vector<size_t>& which, bool tintOn) {
        std::vector<SlotLegendEntry> pl;
        if (bySlotInk) return pl;
        std::vector<std::string> seen;
        for (size_t si : which) {
            const App::ProjState& S = *sides[si].S;
            for (int s = 0; s < S.nSeries; s++) {
                const int a = matchA(si, s);
                if (a >= 0 ? !drawn(a) : app.histPlane >= 0) continue;
                const char* nm = S.seriesNames[s];
                if (!nm) continue;
                // A plane both sides have is ONE entry - the hue says the
                // plane, and both sides wear it (B lifted, which the side
                // legend already accounts for). A plane only this side has
                // wears its own neutral ink and carries the letter, because
                // that ink means "this side's series" and nothing else.
                std::string txt = a >= 0 ? std::string(nm)
                                         : std::string(nm) + " (" + sides[si].name + " only)";
                bool dup = false;
                for (const std::string& t : seen) if (t == txt) dup = true;
                if (dup) continue;
                seen.push_back(txt);
                pl.push_back({ txt, seriesInk(si, s, a, tintOn && si > 0) });
            }
        }
        if (pl.size() < 2) pl.clear();   // one name is what the selector says
        return pl;
    };
    // One legend row under each overlaid plot, reserved before they are sized.
    // Two sides keep the fixed A/B row; three or more fly the wrapping N-slot
    // legend, because C/D/E push a single row off the panel - the histogram's
    // rule, so the two panels' legends are the same object at the same N.
    const std::string aLabel = abDocLabel(im);
    std::vector<SlotLegendEntry> leg;
    if (bySlotInk)
        for (size_t i = 0; i < nPlot; i++)
            leg.push_back({ abLegendText(sides[i].name.c_str(), sides[i].label) +
                            (sides[i].stale ? std::string("  ") + AB_STALE_TOKEN
                                            : std::string()),
                            sides[i].ink });
    float legendH = !leg.empty() ? slotLegendRow(leg, false)
                  : (Bim && !side ? abLegendH(aLabel, bLabel, bStale) : 0.0f);
    {   // ...and the PLANE legend's row, which is a second row under each plot
        // whenever the hues mean planes. Measured over the widest set a plot
        // can carry - the overlay's - so a pane cannot be sized short of it.
        std::vector<size_t> everySide;
        for (size_t i = 0; i < nPlot; i++) everySide.push_back(i);
        const std::vector<SlotLegendEntry> pl0 = planeLegend(everySide, nPlot > 1);
        // ...measured at the width it will be DRAWN at. Side by side that is a
        // pane, a fraction of the panel, and a row that fits the panel on one
        // line can need two in the pane; the pane is sized to this number, so
        // it has to be the pane's (#286).
        if (!pl0.empty()) legendH += slotLegendRow(pl0, false, side ? paneW : 0.0f);
    }
    float avail = ImGui::GetContentRegionAvail().y - statsH - legendH * plots;
    if (side) avail -= abBandH();                                      // heading band
    // One p-p ("in view") line PER SERIES under each plot, not one line per
    // plot: a mosaic draws four, a 3-channel frame with the pooled row draws
    // four as well, and the budget of one pushed the statistics table below the
    // visible panel exactly where the numbers are read. nFill is how many the
    // spread loop will draw for a side - the slots that got a PROFILE - so the
    // two cannot drift, and on a mosaic that correctly excludes the pooled row,
    // which has no profile to take a p-p of.
    //
    // ...and PER SIDE, because every side prints its own lines (#286). This
    // was A's count, and A's lines were the only ones printed - under A's pane
    // alone, side by side. Side by side the reservation is the LARGEST side's:
    // the panes share one height and each pads its spread block up to this, so
    // the plot under it starts at the same y in every pane (onePlot). Overlaid
    // it is the SUM over the sides the plot carries, which all speak under the
    // one plot.
    int ppRows = 0;
    for (size_t i = 0; i < nPlot; i++)
        ppRows = side ? std::max(ppRows, sides[i].S->nFill) : ppRows + sides[i].S->nFill;
    ppRows = std::max(1, ppRows);
    float each = std::max((avail - lineH * (float)ppRows * plots) / plots
                          - (ImGui::GetFontSize() * 3 + 12 * app.uiScale), 60.0f * app.uiScale);

    // ---- the value axis, AFTER the plane selector AND after nPlot, because it
    // depends on both.
    // ProjState::hMin/hMax are over every plane the pass computed, so
    // narrowing the selector to one plane left the axis sized for four - and on
    // a mosaic the planes sit at different LEVELS, which is what a colour
    // filter array does. A lens-shading tilt of a few percent inside one plane
    // was then flattened into a straight line by three other planes' levels,
    // on the axis whose "auto" is there to make the shape readable. It is also
    // the canon's own rule (planes are not mixed) applied to the axis.
    // ...and only over the sides the plots actually CARRY. A side a spoken
    // limit keeps off the axis still set the axis, so arming a fifth slot with
    // four planes on the axis - which puts C, D and E off the plot by name -
    // moved the scale of the two curves that are on it.
    auto drawnRange = [&](bool horizontal, float& lo, float& hi) {
        lo = FLT_MAX; hi = -FLT_MAX;
        for (size_t si = 0; si < sides.size() && si < nPlot; si++) {
            const App::ProjState& S = *sides[si].S;
            const std::vector<float>* series = horizontal ? S.h : S.v;
            for (int s = 0; s < S.nSeries; s++) {
                const int a = matchA(si, s);
                if (a >= 0 ? !drawn(a) : app.histPlane >= 0) continue;
                for (float v : series[s])
                    if (std::isfinite(v)) { lo = std::min(lo, v); hi = std::max(hi, v); }
            }
        }
    };
    float yLo, yHi;
    if (app.projYMode == 1) { yLo = effBlack(*im); yHi = effWhite(*im); }
    else if (app.projYMode == 2) { yLo = app.projYLo; yHi = app.projYHi; }
    else {                       // shared across H, V - and across EVERY side,
                                 // so no pane and no curve is rescaled to fit
        float hl, hh, vl, vh;
        drawnRange(true, hl, hh);
        drawnRange(false, vl, vh);
        yLo = std::min(hl, vl); yHi = std::max(hh, vh);
        // ...and if the selector has left nothing measurable on the axis, the
        // whole-image range rather than an inverted one
        if (!(yLo < yHi)) {
            yLo = FLT_MAX; yHi = -FLT_MAX;
            for (const ProjSide& sd : sides) {
                yLo = std::min(yLo, std::min(sd.S->hMin, sd.S->vMin));
                yHi = std::max(yHi, std::max(sd.S->hMax, sd.S->vMax));
            }
        }
        if (!(yLo < yHi)) { yLo = std::min(P.hMin, P.vMin); yHi = std::max(P.hMax, P.vMax); }
    }

    // x range: the UNION of every side's sample range, so every plot (side by
    // side or overlaid) carries the same axis and none is rescaled to fit.
    auto xRange = [&](bool horizontal, float& x0, float& x1) {
        x0 = FLT_MAX; x1 = -FLT_MAX;
        for (const ProjSide& sd : sides) {
            int o = horizontal ? sd.S->rx : sd.S->ry, n = horizontal ? sd.S->rw : sd.S->rh;
            x0 = std::min(x0, (float)o);
            x1 = std::max(x1, (float)(o + std::max(n - 1, 1)));
        }
    };
    // Stroke ONE side's profiles, named by its index in `sides` so that the
    // colour rule, the plane filter and the emphasis all read the same list the
    // table does. tint = A and B are sharing one plot, so B needs to separate
    // from A; drawn in its own pane there is nothing to tell apart inside the
    // plot and every side is stroked exactly like A, so the panes can be read
    // against each other. bars = the min-max range of a decimated bucket -
    // suppressed only when overlaid, where N sets of range bars is noise.
    auto stroke = [&](const PlotRect& pr, size_t si, bool horizontal,
                      bool tint, bool bars) {
        const App::ProjState& S = *sides[si].S;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const std::vector<float>* series = horizontal ? S.h : S.v;
        int origin = horizontal ? S.rx : S.ry;
        // the emphasised side is drawn HEAVY; everything else keeps the 1.2 px
        // the profiles have always been stroked at
        const float w = abCurveW(1.2f, emphOn && (int)si == emphIdx);
        for (int s = 0; s < S.nSeries; s++) {
            // colour follows A's series OF THE SAME NAME (R is always R); a
            // series only one side has gets a neutral stroke, never a plane hue
            const int a = matchA(si, s);
            // the plane selector filters by A's plane index, so a series only
            // this side has is drawn only when every plane is on the axis
            if (a >= 0 ? !drawn(a) : app.histPlane >= 0) continue;
            const ImU32 col = seriesInk(si, s, a, tint);
            const std::vector<float>& d = series[s];
            ProjCurveProbe cp;
            cp.side = sides[si].name;
            cp.sideIdx = (int)si;
            cp.seriesIdx = s;
            cp.plane = S.seriesNames[s] ? S.seriesNames[s] : "?";
            cp.horizontal = horizontal;
            cp.px0 = pr.p0.x; cp.px1 = pr.p1.x; cp.py0 = pr.p0.y; cp.py1 = pr.p1.y;
            cp.xmin = pr.xmin; cp.xmax = pr.xmax;
            // WALK THIS PLANE'S OWN SAMPLES. A mosaic plane lives on its own
            // offsets of the cell, so an RGGB R profile is a sample, a hole, a
            // sample - and both the bucketing and the decimation below are over
            // the SAMPLES, never over the holes.
            //
            // The x axis stays the sensor's column number, and the reason is
            // docs/features/analysis/stats-taxonomy.md §10: five places are
            // already built on absolute columns and packing each plane into a
            // dense array of its own breaks all five at once.
            //
            // Walking every entry instead put one sample in each bucket the
            // moment `stride` came out 1, every other bucket was then a single
            // hole, the run was flushed before it held the two points a
            // polyline needs, and NOT ONE SEGMENT WAS DRAWN: the panel's frame,
            // its axes and its whole statistics table over two empty plots
            // (user report 2026-09-29). `stride` is 1 whenever the plot is at
            // least as wide in pixels as the region is in columns - a small
            // frame, a widened panel, and above all an ROI.
            //
            // What is NOT done here: skipping every NaN alike. A NaN at an
            // offset this plane owns is a column no finite pixel was found in,
            // and the line has to BREAK at it or the plot bridges missing data
            // in silence. projHasSample tells the two apart, out of the phase
            // the pass recorded from cfaChannelAt.
            const int n = (int)d.size();
            const int nOwn = projSampleCount(S, s, horizontal, n);
            cp.lattice = nOwn;
            // decimate to the plot's pixel width: 4000 samples into 400 px was
            // 4000 line segments per series per frame. Over nOwn, because that
            // is how many points this curve can have - taking it over n gave a
            // mosaic plane a stride TWICE what it needed and threw away half of
            // every plane's resolution. Twice, not `cell` times: a Bayer plane
            // owns one column of every two and a quad-Bayer plane owns two of
            // every four, so nOwn is rw/2 either way and the ratio does not
            // depend on the cell. (That is also why projSampleCount counts the
            // phase bits instead of dividing by the cell.)
            int px = std::max(1, (int)(pr.p1.x - pr.p0.x));
            int stride = std::max(1, nOwn / px);
            cp.stride = stride;
            std::vector<ImVec2> run;
            std::vector<int> runX;            // the data x of each point in `run`
            auto flush = [&]() {
                if (run.size() >= 2) {
                    dl->AddPolyline(run.data(), (int)run.size(), col, 0, w);
                    cp.points += (int)run.size();
                    cp.strokes++;
                    if (cp.xFirst < 0) cp.xFirst = runX.front();
                    cp.xLast = runX.back();
                }
                run.clear();
                runX.clear();
            };
            // One bucket = `stride` of THIS PLANE'S samples, plotted at the
            // first of them - so the x stays the image's column (or row)
            // number, four planes can still be read against each other on one
            // axis, and the hover's "column x" and the table's x go on meaning
            // the same thing. Packing each plane into a dense array of its own
            // would draw the same four curves and destroy all of that.
            int bAt = 0, bN = 0;
            float lo = FLT_MAX, hi = -FLT_MAX;
            auto closeBucket = [&]() {
                if (!bN) return;
                bN = 0;
                if (lo > hi) { flush(); return; }   // every sample in it is NaN:
                                                    // a REAL gap, and the curve
                                                    // breaks here, mosaic or not
                if (bars && stride > 1) {
                    ImVec2 a2 = pr.at((float)(origin + bAt), lo),
                           b2 = pr.at((float)(origin + bAt), hi);
                    if (b2.y != a2.y) dl->AddLine(a2, b2, col, w);   // min-max bar
                }
                run.push_back(pr.at((float)(origin + bAt), (lo + hi) * 0.5f));
                runX.push_back(origin + bAt);
            };
            for (int i = 0; i < n; i++) {
                if (!projHasSample(S, s, horizontal, i)) continue;   // not a hole:
                                                                    // not a position
                if (!bN) { bAt = i; lo = FLT_MAX; hi = -FLT_MAX; }
                if (std::isfinite(d[i])) {
                    lo = std::min(lo, d[i]); hi = std::max(hi, d[i]);
                    cp.finite++;
                }
                if (++bN >= stride) closeBucket();
            }
            closeBucket();
            flush();
            g_projCurveProbe.push_back(std::move(cp));
        }
    };
    // "There is a spike - WHICH column is it?" The readout answers with the
    // exact index and the values under the cursor, without decimation: the
    // marker snaps to the true sample, not to the plotted min-max bucket.
    //
    // ...and on a MOSAIC it answers about the CELL, not about the column. Two
    // of an RGGB frame's four planes have no sample at any given column, and
    // the reason to have this panel on a mosaic at all is to compare the four
    // planes AT THE SAME PLACE - so naming one column and then going silent
    // about half the planes is the worst of the three available answers
    // (silence, "no sample", or the cell). The heading therefore says
    // "column x 1000-1001" and every plane gets a line, with the column its
    // own sample came from. The heading MEANS something different from the
    // mono/RGB case, which is why it says so on the line itself.
    auto hoverReadout = [&](const PlotRect& pr, bool horizontal,
                            const std::vector<size_t>& which) {
        if (!ImGui::IsMouseHoveringRect(pr.p0, pr.p1)) return;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float mx = ImGui::GetMousePos().x;
        float t = (mx - pr.p0.x) / std::max(pr.p1.x - pr.p0.x, 1.0f);
        const int at = (int)(pr.xmin + t * (pr.xmax - pr.xmin) + 0.5f);
        // the widest cell on this plot: A can be a mosaic while B is not, and
        // then the reading is still about A's cell, which contains B's column
        int cellW = 1;
        for (size_t si : which) cellW = std::max(cellW, sides[si].S->cell);
        const int cellAt = at - ((at % cellW) + cellW) % cellW;   // cell-aligned
        if (cellW > 1) {   // the cell, faintly, so the heading has something to point at
            const ImVec2 c0 = pr.at((float)cellAt - 0.5f, pr.ymin);
            const ImVec2 c1 = pr.at((float)(cellAt + cellW - 1) + 0.5f, pr.ymax);
            dl->AddRectFilled(ImVec2(c0.x, c1.y), ImVec2(c1.x, c0.y),
                              IM_COL32(230, 200, 90, 30));
        }
        dl->AddLine(pr.at((float)at, pr.ymin), pr.at((float)at, pr.ymax),
                    IM_COL32(230, 200, 90, 140), 1.0f);
        // A string rather than a char[768] and an `off` that was added to
        // without being checked: four planes across five sides is twenty lines
        // now that every plane gets one, and `sizeof tip - off` underflows into
        // a huge size_t the moment off passes the end of the buffer.
        std::string tip = std::string(horizontal ? "column x " : "row y ") +
                          std::to_string(cellAt);
        if (cellW > 1)
            tip += "-" + std::to_string(cellAt + cellW - 1) +
                   " (one mosaic cell - each plane's own sample in it)";
        auto say = [&](const std::string& line) {
            if (tip.size() < 3000) tip += line;      // a tooltip, not a report
        };
        // ...for every side ON THIS PLOT, and only the plane(s) drawn: a
        // readout that quotes a curve the plot does not carry is a value with
        // no line to point at.
        for (size_t si : which) {
            const App::ProjState& S = *sides[si].S;
            const std::string dt = abValueUnit(S.img ? S.img->dtype : im->dtype);
            const std::string pre = nSides > 1 ? sides[si].name + " " : std::string();
            const std::vector<float>* series = horizontal ? S.h : S.v;
            const int origin = horizontal ? S.rx : S.ry;
            for (int s2 = 0; s2 < S.nSeries; s2++) {
                const int a = matchA(si, s2);
                if (a >= 0 ? !drawn(a) : app.histPlane >= 0) continue;
                const char* nm = S.nSeries == 1 ? "" : S.seriesNames[s2];
                const std::string head = "\n" + pre + nm + (*nm ? ": " : "");
                // this plane's OWN sample inside the cell, the one nearest the
                // cursor when the cell holds two of them (quad Bayer)
                int best = -1;
                for (int k = 0; k < cellW; k++) {
                    const int i = cellAt - origin + k;
                    if (i < 0 || i >= (int)series[s2].size()) continue;
                    if (!projHasSample(S, s2, horizontal, i)) continue;
                    if (best < 0 || abs(origin + i - at) < abs(origin + best - at)) best = i;
                }
                if (best < 0) {
                    // Not silence, and not a claim about the sensor. A plane the
                    // pass never landed on has no position ANYWHERE in this
                    // region (a 1 px band on a mosaic does that to two of the
                    // four planes) - which is a different fact from a cell this
                    // side's region does not reach, and neither is "no finite
                    // pixel in column 6", which is what a phase word of zero
                    // read as "no constraint" used to make it say.
                    if (!S.unavail.empty())
                        // the same false claim the no-curve sentence had to stop
                        // making: no profile was computed, the region's
                        // positions are not in question
                        say(head + "no profile on this side - see the notice above");
                    else if (!projPhaseSeen(S, s2, horizontal))
                        say(head + "no sample - this plane has no position in this region");
                    else
                        say(head + std::string("no sample in this ") +
                            (cellW > 1 ? "cell" : (horizontal ? "column" : "row")));
                    continue;
                }
                const int atCol = origin + best;
                if (!std::isfinite(series[s2][best])) {
                    // ...and a hole in the DATA, which is the other fact and
                    // has to read differently: this plane owns the position and
                    // no finite pixel was found there.
                    say(head + "no data (no finite pixel in " +
                        std::string(horizontal ? "column " : "row ") +
                        std::to_string(atCol) + ")");
                    continue;
                }
                char b[96];
                snprintf(b, sizeof b, "%.6g %s", series[s2][best], dt.c_str());
                say(head + b + (cellW > 1 ? (horizontal ? " at column " : " at row ") +
                                                std::to_string(atCol)
                                          : std::string()));
                dl->AddCircleFilled(pr.at((float)atCol, series[s2][best]), 3.0f,
                                    IM_COL32(230, 200, 90, 230));
            }
        }
        g_projHoverProbe = tip;
        ImGui::SetTooltip("%s", tip.c_str());
    };
    // One plot, carrying the sides in `which` - one of them in a pane, all of
    // them on the shared axis. There is no wantA/wantB any more: two booleans
    // were the shape that could not say "C".
    auto onePlot = [&](bool horizontal, const std::vector<size_t>& which) {
        float x0, x1;
        xRange(horizontal, x0, x1);
        // "display range" is effBlack/effWhite, which with compare on is the A/B
        // range - so say which one, exactly as the histogram's x axis does
        char yr[80] = "";
        if (app.projYMode == 1)
            snprintf(yr, sizeof yr, ", %s", abRangeSaid(Bim != nullptr));
        // ...and WHOSE dtype. The clause was `if (Bim && Bim->dtype != im->dtype)`,
        // built from A and B alone, and `onePlot` runs ONCE PER PANE: pane C's y
        // axis read "A u16 / B f32, DTYPE MISMATCH" about two sides that pane is
        // not showing, a third dtype was never named, and a frame where A and B
        // agree and only C differs was never reported at all.
        //
        // The `yr` clause just above is NOT the same thing and is left exactly
        // as it is: the display range really IS the A/B range, so naming A and B
        // there is the true answer. The subject of `yr` is the RANGE; the subject
        // of this one is the pane.
        //
        // So: the sides THIS plot carries, each with its own dtype, and then
        // every other compared side that disagrees with all of them - the clause
        // is then true of the axis it is printed on, and the mismatch is still
        // reported wherever the odd dtype sits. A std::string, because the list
        // grows with the slots and a char[176] would truncate it in silence.
        //
        // A side whose state holds no document yet is not named at all rather
        // than lent A's answer: "unknown" is not a dtype to compare against.
        //
        // Naming a side the plot does NOT carry is right here and wrong in the x
        // axis note below, and the two are not in conflict. That note is a claim
        // about what the x NUMBERS on this axis mean, so a side with no sample on
        // the axis has no business annotating it. This one is a list of letters
        // each paired with its OWN dtype plus the word MISMATCH, which is true of
        // every letter in it - and dropping the sides off the plot would silence
        // the warning entirely side by side, where every pane carries one side
        // and the panes are exactly what the reader is comparing.
        auto sideDtype = [&](size_t si) -> const std::string* {
            return sides[si].S->img ? &sides[si].S->img->dtype : nullptr;
        };
        std::string dtHere, dtElse;
        const std::string* dtFirst = nullptr;
        bool dtDiffer = false;
        for (size_t si : which) {
            const std::string* d = sideDtype(si);
            if (!d) continue;
            if (!dtFirst) dtFirst = d;
            else if (*d != *dtFirst) dtDiffer = true;
            if (!dtHere.empty()) dtHere += " / ";
            dtHere += sides[si].name + " " + *d;
        }
        for (size_t si = 0; dtFirst && si < sides.size(); si++) {
            const std::string* d = sideDtype(si);
            bool onThisPlot = false, same = false;
            for (size_t sj : which) {
                if (sj == si) onThisPlot = true;
                const std::string* dj = sideDtype(sj);
                if (d && dj && *dj == *d) same = true;
            }
            if (!d || onThisPlot || same) continue;
            if (!dtElse.empty()) dtElse += " / ";
            dtElse += sides[si].name + " " + *d;
            dtDiffer = true;
        }
        std::string ylS = std::string(modes[std::clamp(app.projMode, 0, 2)]) + " value (" +
                          abValueUnit(dtFirst ? *dtFirst : im->dtype) + yr + ")";
        if (dtDiffer)
            ylS += "  -  " + dtHere + (dtElse.empty() ? std::string() : " / " + dtElse) +
                   ", DTYPE MISMATCH";
        const char* yl = ylS.c_str();
        // A decimated preview's columns are every Nth column OF THE SENSOR, so
        // "column x (px)" names a sensor coordinate these samples do not have -
        // and this panel's whole x-axis ruling is that x IS the sensor's column
        // (docs/features/analysis/stats-taxonomy.md §10). A MOSAIC preview is
        // refused outright (the phase is gone); a mono or RGB one is still an
        // honest profile, of the preview's own grid, and says so.
        char xl[176];
        // Which SIDE is on a preview grid, by name - the note used to fire for
        // any side on the plot, including a refused one that draws no curve at
        // all, and never said whose grid it was talking about. A side with no
        // profile is not on this axis, so it does not get to annotate it.
        std::string prevSides;
        for (size_t si : which) {
            const App::ProjState& S = *sides[si].S;
            if (!S.img || S.img->src->remoteStep <= 1) continue;
            // Does this side put any sample ON THIS AXIS? `S.h[0].empty()` was
            // the wrong question twice over: it asks about slot 0 whichever
            // plane is selected, it asks about H on both axes, and a side whose
            // only drawn plane has no position here contributes nothing to the
            // axis the note is about. Asked of the DRAWN planes, over the phase
            // words the pass recorded - not of the side.
            //
            // "Contributes a sample", not "drew a line": the note is about what
            // the x NUMBERS mean, and a side with one sample and no line has
            // still put that sample on this axis at a preview coordinate.
            bool onAxis = false;
            for (int sx = 0; sx < S.nSeries && !onAxis; sx++) {
                const int a = matchA(si, sx);
                if (a >= 0 ? !drawn(a) : app.histPlane >= 0) continue;
                const std::vector<float>* ser = horizontal ? S.h : S.v;
                if (projSampleCount(S, sx, horizontal, (int)ser[sx].size()) > 0)
                    onAxis = true;
            }
            if (!onAxis) continue;
            if (!prevSides.empty()) prevSides += ", ";
            prevSides += sides[si].name;
        }
        snprintf(xl, sizeof xl, "%s%s%s%s", horizontal ? "column x (px)" : "row y (px)",
                 prevSides.empty() ? "" : "  -  ", prevSides.c_str(),
                 prevSides.empty() ? ""
                                   : ": PREVIEW grid, every Nth sensor line, not sensor x");
        if (!g_projXAxisProbe.empty()) g_projXAxisProbe += "|";
        g_projXAxisProbe += xl;
        if (!g_projYAxisProbe.empty()) g_projYAxisProbe += "|";
        g_projYAxisProbe += ylS;
        PlotRect pr = beginPlot(xl, yl, x0, x1, yLo, yHi, true, false, each);
        if (!pr.ok) return;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PushClipRect(pr.p0, pr.p1, true);
        // overlaid = more than one side on this plot: they separate by ink and
        // give up the range bars, which N times over is noise. Alone in its own
        // pane a side is stroked exactly like A, bars and all.
        const bool overlaid = which.size() > 1;
        const size_t probe0 = g_projCurveProbe.size();
        for (size_t si : which)
            stroke(pr, si, horizontal, overlaid && si > 0 && !bySlotInk, !overlaid);
        dl->PopClipRect();
        hoverReadout(pr, horizontal, which);
        // ---- NEVER GO QUIET, about PLANES as well as about sides ----------
        // This panel keeps that discipline for the letters - a slot the plots
        // cannot carry is named under them in amber, which is the whole of the
        // #60 fix - and kept none of it for the planes. A plane whose curve
        // came out with fewer than two points was simply absent: no line, no
        // word, and a full row of numbers for it in the table below. That is
        // the same silence one level down, and it is what the 2026-09-29
        // report was looking at.
        //
        // '@' rather than ':' between the plane and the side, for planerows'
        // reason: a CFA plane is called "B" and so is a side. The axis is in
        // the KEY, as it is for spreadH/spreadV, because a plot says this once
        // per axis and a probe field is found by its first occurrence.
        {
            std::string drew, quiet, why;
            // ...and WHICH of the silent planes has numbers in the table, as a
            // list rather than as a flag.
            //
            // Asked of the PLANE, not of the side: a refused side's rows are all
            // dashes, but so are the rows of a plane the pass never landed on ON
            // A MEASURED SIDE - fStat is invalid because its sample count is
            // zero, the profile is all NaN, and hStat/vStat are invalid at
            // n < 2. Pointing a reader at a row of dashes is pointing at
            // nothing, whichever fact emptied it.
            //
            // And asked of EACH of them, not of the set. A bool set by any one
            // plane put "Their numbers are in the table below" under a sentence
            // naming four, two of which had twelve dashes - the 1 px band's V
            // axis is exactly that mixture, and it was the fixture the flag was
            // supposed to be justified by. The subject of the clause and the
            // set that satisfies it have to be the same set, so the clause
            // NAMES them: the quantifier is in the sentence instead of in a
            // boolean that cannot carry one.
            std::string withNumbers;
            for (size_t k = probe0; k < g_projCurveProbe.size(); k++) {
                const ProjCurveProbe& c = g_projCurveProbe[k];
                std::string& into = c.points >= 2 ? drew : quiet;
                if (!into.empty()) into += ",";
                into += c.plane + "@" + c.side;
                if (c.points >= 2) continue;
                // THE SENTENCE PRINTS THE NUMBER IT IS REASONING ABOUT, and
                // three numbers are in play: the positions the pass visited for
                // this plane, how many of them hold a finite sample, and
                // whether any two of THOSE are neighbours - which is the one
                // that decides whether a line can exist. Printing the first
                // while reasoning about the third produced a sentence its own
                // figure contradicted ("16 positions" beside "fewer than two"),
                // so each branch below names only the quantity that failed.
                //
                // Per plane and per SIDE: one reason built from A's rw applied
                // it to every side's planes and told a mono frame about the
                // mosaic.
                const App::ProjState* CS = c.sideIdx >= 0 &&
                                           (size_t)c.sideIdx < sides.size()
                                         ? sides[c.sideIdx].S : nullptr;
                char nb[208];
                if (CS && !CS->unavail.empty()) {
                    // A REFUSED SIDE HAS NO PROFILE, which is not the same fact
                    // as "the region holds no position of this plane" - the
                    // region holds them, nothing was computed over it. Saying
                    // the second about the first is a claim about the REGION
                    // that is false, and the side's own notice above already
                    // carries the true one.
                    snprintf(nb, sizeof nb, "no profile on this side - see the notice above");
                } else if (c.lattice == 0) {
                    snprintf(nb, sizeof nb, "no sample position in this region");
                } else if (c.finite == 0) {
                    snprintf(nb, sizeof nb,
                             "no finite sample at any of its %d position(s)", c.lattice);
                } else if (c.finite == 1) {
                    snprintf(nb, sizeof nb,
                             "1 finite sample of %d position(s), and a line needs two",
                             c.lattice);
                } else if (c.stride <= 1) {
                    snprintf(nb, sizeof nb,
                             "%d of %d position(s) hold a finite sample, but no two of "
                             "them next to each other", c.finite, c.lattice);
                } else {
                    // ...and with the plot decimating, ADJACENCY IS BETWEEN
                    // BUCKETS, not between positions: a run breaks at a bucket
                    // with nothing finite in it, and a bucket is `stride`
                    // positions. "No two positions next to each other" is then a
                    // claim about the data that the data does not make.
                    snprintf(nb, sizeof nb,
                             "%d of %d position(s) hold a finite sample, but with the "
                             "plot decimating %d positions to a point, no two "
                             "neighbouring groups both do",
                             c.finite, c.lattice, c.stride);
                }
                why += (why.empty() ? "" : "; ") + (c.plane + "@" + c.side + " - ") + nb;
                // THE TABLE ROW, asked of this plane on this side.
                if (CS && c.seriesIdx >= 0 && c.seriesIdx < 5 &&
                    (CS->fStat[c.seriesIdx].valid || CS->hStat[c.seriesIdx].valid ||
                     CS->vStat[c.seriesIdx].valid))
                    withNumbers += (withNumbers.empty() ? "" : ", ") +
                                   (c.plane + "@" + c.side);
            }
            g_projSideProbe += std::string(horizontal ? "drewH=" : "drewV=") + drew + ";";
            if (!quiet.empty()) {
                g_projSideProbe += std::string(horizontal ? "said-no-curve-planeH="
                                                          : "said-no-curve-planeV=") +
                                   quiet + ";";
                // A std::string, measured by nothing: A|B overlaid with four
                // planes each needs about 800 characters and the char[768] this
                // was written as truncated in silence - the same shape this
                // file had just taken out of hoverReadout for the same reason.
                //
                // "has"/"have" by the comma, as projSayPlaneMismatch does it a
                // few hundred lines down - one spelling of that choice in this
                // file, and the sentence reads for one plane and for four.
                std::string line = "no curve for: " + why + ".";
                if (!withNumbers.empty())
                    line += "  " + withNumbers +
                            (withNumbers.find(',') == std::string::npos ? " has" : " have") +
                            " numbers in the table below.";
                if (!g_projNoCurveProbe.empty()) g_projNoCurveProbe += "|";
                g_projNoCurveProbe += std::string(horizontal ? "H " : "V ") + line;
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextColored(AB_AMBER, "%s", line.c_str());
                ImGui::PopTextWrapPos();
            }
        }
        // ...and WHICH HUE IS WHICH PLANE. Four planes were overlaid in four
        // hues with nothing naming them: Gr and Gb are two greens, and this is
        // the panel whose purpose with a mosaic is to compare the planes.
        float legendDrewH = 0.0f;   // ...and how tall it was, for the pad below
        {
            const std::vector<SlotLegendEntry> pl = planeLegend(which, overlaid);
            if (!pl.empty()) {
                std::string names;
                for (const SlotLegendEntry& e : pl) {
                    if (!names.empty()) names += ",";
                    names += e.text;
                }
                g_projSideProbe += std::string(horizontal ? "planelegH=" : "planelegV=") +
                                   names + ";";
                legendDrewH = slotLegendRow(pl, true);
            }
        }
        // How flat is what I am looking at? Per SERIES, because the canon
        // forbids mixing CFA planes inside one statistic - four planes of a
        // mosaic have four answers and one pooled number would be the
        // inter-plane level difference wearing the profile's name. Over the
        // VISIBLE x range, and it says so: the number moves when the window
        // does, so the window is part of the statement.
        //
        // PER SIDE, of the sides THIS PLOT carries (#286). This ran for pane A
        // only and read A's profiles, on the grounds that a spread line had no
        // room for a letter and the table below held every side's numbers.
        // Neither held. Side by side onePlot runs once per pane, so B's and
        // C's panes printed nothing and A's V plot started four lines lower
        // than theirs - the layout defect the report is about - and the
        // table's p-p is over the whole ROI while this one is over the visible
        // window, so a zoomed B had its window p-p nowhere on the panel. The
        // letter goes where this file already puts it for the same ambiguity -
        // "R@B", the no-curve clause's spelling - and only when sides share
        // the plot: side by side the pane's band names the side, so the line
        // carries the plane alone.
        //
        // The operands are the SIDE'S: its profiles, its ROI origin (the ROI is
        // clamped into each side's own frame, so B's rx need not be A's), its
        // fill list and its series names.
        int nSpreadPane = 0;   // every side's lines under this plot, for the pad
        for (size_t si : which) {
            const App::ProjState& S = *sides[si].S;
            const std::vector<float>* srcs = horizontal ? S.h : S.v;
            const int origin0 = horizontal ? S.rx : S.ry;
            // BY SLOT, never by count. The pooled row is slot 4 whatever
            // nSeries is - that is the whole point of it not being a fifth
            // plane - so `k < nSeries + allRow` read slot 3 on a 3-plane RGB
            // image with "all" ticked: "ch3", a vector this pass never fills
            // and that a previously open mosaic can have left data in. The
            // pooled line never appeared, and a stale plane could appear under
            // that name. Exactly the count/slot confusion
            // recomputeProjectionIfNeeded carries a paragraph about - which is
            // why the list it built is now in the state and walked from here
            // (ProjState::fill) rather than re-derived.
            int nSpread = 0;
            for (int k = 0; k < S.nFill && k < 5; k++) {
                const int sl = S.fill[k];
                // ...and the window in the PROFILE'S OWN index space. pr.xmin
                // is a column number - rx..rx+rw-1 under an ROI - while the
                // series is indexed from 0, so an ROI at x=1000 put every
                // sample outside the window and the line said NOTHING. It
                // failed silently, because a PlotSpread that is not ok draws
                // nothing: the probe measured no H line against four V lines
                // on the same frame, the V axis being at origin 0 and therefore
                // accidentally right. (Not an xs vector: that is one allocation
                // per series per plot per frame for a window this maps exactly.)
                PlotSpread sp = plotSpreadIn({}, srcs[sl], pr.xmin - (float)origin0,
                                             pr.xmax - (float)origin0);
                if (!sp.ok) continue;
                sp.x0 = pr.xmin; sp.x1 = pr.xmax;   // ...spoken as the plot's axis
                const char* nm = S.seriesNames[sl] ? S.seriesNames[sl] : "value";
                const std::string what = overlaid ? std::string(nm) + "@" + sides[si].name
                                                  : std::string(nm);
                // the string that is printed is the string that is recorded
                const std::string line = plotSpreadText(sp, what.c_str());
                ImGui::TextDisabled("%s", line.c_str());
                if (!g_projSpreadProbe.empty()) g_projSpreadProbe += "|";
                g_projSpreadProbe += std::string(horizontal ? "H@" : "V@") + sides[si].name +
                                     " " + line;
                nSpread++;
            }
            // how many of them SPOKE, in the probe's own grammar and PER SIDE
            // ("spreadH@B=4"): a spread line that quietly declines to appear is
            // the failure mode this number exists to catch, and one "spreadH="
            // for the plot was read by its first occurrence - A's - which is
            // how B's zero stayed green for as long as it did.
            g_projSideProbe += std::string(horizontal ? "spreadH@" : "spreadV@") +
                               sides[si].name + "=" + std::to_string(nSpread) + ";";
            nSpreadPane += nSpread;
        }
        // Side by side, what follows every pane's plot is the SAME height -
        // the legend row and the spread block as budgeted for the widest side
        // (legendH, ppRows) - whatever this side printed: a mono B beside a
        // mosaic A has no legend row and one line against A's four, and
        // without the pad its V plot would start a row and three lines higher
        // than A's. The panes exist to be read against each other, so their
        // rows start level (#286). The pad is the rows not printed, consumed
        // exactly as they would have been - one Dummy per missing line, a text
        // line tall, because ImGui truncates the cursor after every item and
        // one Dummy of the difference lands a pixel off at a fractional scale.
        if (side) {
            if (legendH > legendDrewH + 0.5f)
                ImGui::Dummy(ImVec2(0.0f, std::max(legendH - legendDrewH -
                                                   ImGui::GetStyle().ItemSpacing.y, 1.0f)));
            for (int k = nSpreadPane; k < ppRows; k++)
                ImGui::Dummy(ImVec2(0.0f, ImGui::GetTextLineHeight()));
        }
        if (overlaid) {
            // ...and the fixed A/B row only when B is really the second side:
            // drawABLegendRow spells "B" into its own text, so with no
            // measurable B it would label a slot's curve with B's name. The
            // histogram guards the same call the same way.
            if (!leg.empty()) slotLegendRow(leg, true);
            else if (Bim)     drawABLegendRow(abDocLabel(im), bLabel, bStale);
        }
    };

    if (!side) {
        std::vector<size_t> which;
        for (size_t i = 0; i < nPlot; i++) which.push_back(i);
        if (app.showProjH) onePlot(true, which);
        if (app.showProjV) onePlot(false, which);
    } else {
        // equal widths, slot order, A first (docs/features/compare/ab-stats-plan.md 3 at N):
        // arming a letter appends a pane and moves nobody.
        //
        // The height is what a pane HOLDS, term by term, because the child is
        // NoScrollbar: whatever the fixed height does not cover is clipped in
        // silence. It covered the band and the plot frames and nothing under
        // them, so the spread lines - A's four, in A's pane alone (#286) - ran
        // off the end. The band (drawABBand's own Dummy), then per plot: the
        // frame beginPlot consumes (the body, the y title above it, the x ticks
        // and title below it), the plane legend row and the spread block, both
        // of which every pane pads to (onePlot). One ItemSpacing follows the
        // band and each plot frame; lineH and legendH carry their own.
        const float itemSp = ImGui::GetStyle().ItemSpacing.y;
        const float childH = abBandH() + itemSp
                           + plots * (each + plotMarginT() + plotMarginB() + itemSp
                                      + legendH + lineH * (float)ppRows);
        {
            char b[48];
            snprintf(b, sizeof b, "paneH=%.1f;", childH);
            g_projSideProbe += b;
        }
        for (size_t i = 0; i < nSides; i++) {
            if (i) ImGui::SameLine();
            ImGui::BeginChild(("##projSide" + sides[i].name).c_str(),
                              ImVec2(paneW, childH), false,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            drawABBand(sides[i].name.c_str(), sides[i].label, sides[i].stale);
            if (app.showProjH) onePlot(true, { i });
            if (app.showProjV) onePlot(false, { i });
            {   // ...and what the pane DID hold, so the two can be asserted
                // against each other: the cursor after the last item is that
                // item's bottom plus one ItemSpacing.
                char b[64];
                snprintf(b, sizeof b, "paneUsed@%s=%.1f;", sides[i].name.c_str(),
                         ImGui::GetCursorPosY() - itemSp);
                g_projSideProbe += b;
            }
            ImGui::EndChild();
        }
    }
    if (!canOverlay) {
        // WHICH letters diverge and by how much, so the reader can see whether
        // it is the ROI clamping against a smaller frame or two unrelated
        // captures. Every side is still drawn - in its own pane, on its own
        // axis - because the alternative is dropping a curve for a reason the
        // reader cannot act on.
        std::string dims;
        for (const ProjSide& sd : sides) {
            if (!dims.empty()) dims += "; ";
            dims += sd.name + " x " + std::to_string(sd.S->rx) + ".." +
                    std::to_string(sd.S->rx + sd.S->rw - 1) + ", y " +
                    std::to_string(sd.S->ry) + ".." +
                    std::to_string(sd.S->ry + sd.S->rh - 1) + " px";
        }
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(AB_AMBER,
                           "%s: no shared axis with A (%s): shown side by side, "
                           "never stretched", mismatch.c_str(), dims.c_str());
        ImGui::PopTextWrapPos();
    }
    if (tooNarrow) abNarrowNote();
    {   // What the plots took and what they left, as the panel says it - the
        // silence issue #60 caught here was slots getting table rows while the
        // plots drew A and B and said NOTHING about the letters they left off.
        // The plots now take every side the shared axis can carry (the N
        // overlay, docs/features/compare/compare-n-design.md D5); what a spoken limit keeps off
        // is named right here, under the plot that does not have it, in the
        // same wording shape and the same amber as the histogram's.
        std::string got, off;
        for (size_t i = 0; i < nSides; i++)
            (i < nPlot ? got : off) += sides[i].name;
        g_projSideProbe += "curves=" + got + ";";
        if (!off.empty()) g_projSideProbe += "said-no-curve=" + off + ";";
        if (emphOn) g_projSideProbe += "emph=" + sides[emphIdx].name + ";";
        g_projSideProbe += std::string("plane=") +
                           (app.histPlane < 0 ? "all" : P.seriesNames[app.histPlane]) + ";";
        g_projSideProbe += std::string("layout=") + (side ? "side" : "overlay") + ";";
        {   // the value axis the curves were drawn on, and the number of table
            // rows the plots were sized around. Both are decisions with no
            // other printed form: "auto" that ignores the plane selector, and a
            // row budget that is half the rows, are silent failures otherwise.
            char b[96];
            snprintf(b, sizeof b, "y=%.9g..%.9g;statrows=%d;pprows=%d;",
                     (double)yLo, (double)yHi, tableRowsWalked, ppRows);
            g_projSideProbe += b;
        }
        if (!offMsg.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(AB_AMBER, "%s", offMsg.c_str());
            ImGui::PopTextWrapPos();
        }
    }

    // numbers to go with the curves
    ImGui::SeparatorText("profile statistics");
    // "side" exists as a column the moment there is more than one side, which
    // is B or any extra slot
    const bool anySide = nSides > 1;
    // Every row of both tables comes from the ONE side list built at the top of
    // the panel - the same list the plots, the legend and the mismatch notice
    // walk - so the two layouts can never disagree about which rows exist or
    // what order they are in, and the table can never name a side the plots
    // have no opinion about. Side major keeps one capture's planes together;
    // channel major puts R:A directly above R:B, which is what comparing ONE
    // plane across sides wants. The pooled "all" row is always last of its
    // group - it is not a plane, and sorting it among them would invite
    // reading it as one.
    // CFA interpretation is a property of an IMAGE, not of the sensor: A can be
    // set to Bayer in the Inspector while B, loaded another way, is still plain
    // 1-channel. Then A gets four rows and B gets one, and nothing on screen
    // says why - the reader concludes B has no planes rather than that B was
    // never told it is a mosaic. Say it.
    //
    // The table takes EVERY side and every plane, whatever the plane selector
    // is showing and whatever the plot could carry: a chart has readability
    // limits and a column of numbers does not.
    using SideRef = ProjSide;
    // every side the table is about to give numbers to, for the equation
    for (const SideRef& sr : sides) g_projSideProbe += "row" + sr.name + ";";
    {   // a diverged slot's rows are the last frame its stack had - say so with
        // the same sentence the B side gets (g_abFollowDiverged, above)
        std::string div;
        int nDiv = 0;
        for (const ResolvedSlot& rs : xslots)
            if (rs.diverged) {
                if (!div.empty()) div += ", ";
                div += slotName(rs.idx);
                nDiv++;
            }
        if (!div.empty())
            // ...agreeing with HOW MANY slots diverged. This sentence is also
            // built from a list of names, and said "slot 1, 2 ... its rows ...
            // it had" - the frame number is A's by definition (that is what
            // follow-frame means, and the clause says so), but the slot is not
            // one slot. Counted, not looked for in the string.
            ImGui::TextColored(ImVec4(0.98f, 0.76f, 0.35f, 1),
                               "follow-frame: %s %s: no frame %d in that stack - %s "
                               "rows show the last frame %s had, not A's partner",
                               nDiv > 1 ? "slots" : "slot", div.c_str(), im->seqIndex,
                               nDiv > 1 ? "their" : "its", nDiv > 1 ? "they" : "it");
    }
    int maxSeries = 0, minSeries = 99;
    for (const auto& sr : sides) {
        maxSeries = std::max(maxSeries, sr.S->nSeries);
        minSeries = std::min(minSeries, sr.S->nSeries);
    }
    auto projSayPlaneMismatch = [&]() {
        if (sides.size() < 2 || minSeries == maxSeries) return;
        // EVERY side with fewer planes than the most, EACH WITH ITS OWN COUNT.
        // The set is {nSeries < maxSeries} and the number printed was the global
        // `minSeries` - one number for the whole set - so A Bayer (4), B RGB (3),
        // C mono (1) read "B, C have 1 plane(s), not 4" and B has three. `its`
        // was singular over a list of names in the same sentence.
        //
        // The SUBJECT is the right set (Interpret has to be set on every one of
        // them), so the quantifier goes on the MEMBERS rather than narrowing the
        // subject. The rule is this branch's own canon - the clause's subject and
        // the set that satisfies it must be the same set
        // (docs/features/analysis/stats-taxonomy.md) - and a clause naming three
        // sides with one side's number is exactly what it forbids.
        //
        // Per member this also ends the comma-driven verb HERE: "B has 3 planes"
        // has one subject however long the list is, the plural is spelled off a
        // number this code is holding, and the only agreement left - its/their -
        // is taken from the COUNT of named sides, not from a comma in a string.
        // (The per-plot no-curve notice still borrows the has/have spelling from
        // this function; what it borrows is unchanged - one subject, one verb.)
        std::string few;
        int nFew = 0;
        for (const auto& sr : sides)
            if (sr.S->nSeries < maxSeries) {
                if (!few.empty()) few += ", ";
                few += sr.name + " has " + std::to_string(sr.S->nSeries) +
                       (sr.S->nSeries == 1 ? " plane" : " planes");
                nFew++;
            }
        const std::string mism = few + ", not " + std::to_string(maxSeries) + ": " +
                                 (nFew > 1 ? "their" : "its") +
                                 " CFA interpretation differs";
        g_projMismatchProbe = mism;
        ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.35f, 1), "%s", mism.c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("\"Bayer\" is set per IMAGE (Inspector > Interpret), not per\n"
                              "sensor. A side loaded without it stays one plane, so the\n"
                              "rows are not comparable until both are told the same thing.");
    };
    auto sideIsStale = [&](const char* name) {
        for (const auto& sr : sides) if (sr.name == name) return sr.stale;
        return false;
    };
    // The row walk, as a string, for --abstats-selftest: "R@A,R@B-,Gr@A,Gr@B-,..."
    // where a trailing '-' is a plane that side does not have. The row ORDER is
    // the entire content of the "ch, then side" ruling and it had no printing
    // path whatever, which is how matching by index survived being read: on a
    // pair of images with the same plane count the two walks agree exactly.
    // '@' rather than ':' because a CFA plane is called "B" and so is a side.
    {
        std::string pr;
        projForEachRow([&](const App::ProjState&, const char* side, int i,
                           const char* plane) {
            pr += std::string(plane ? plane : "?") + "@" + side + (i < 0 ? "-" : "") + ",";
        });
        if (!pr.empty()) pr.pop_back();
        g_projSideProbe += "planerows=" + pr + ";";
    }
    // WIDE puts a plane's three sigmas on one line (region, row means, column
    // means) and spends the row axis on the SIDES instead of the axes. That is
    // the axis that has to grow: A and B are two rows today, and more slots or
    // more frames are more rows - whereas the quantities per plane are a fixed
    // twelve. Auto falls back to the per-axis rows when the twelve number columns
    // would not fit, because a table that scrolls sideways is not a table.
    const float wideNeed = ImGui::GetFontSize() * (Bim ? 1.6f : 0.0f) +
                           ImGui::GetFontSize() * 2.4f + numColW() * 12 +
                           ImGui::GetStyle().CellPadding.x * 28;
    bool wide = app.projStatLayout == 1 ||
                (app.projStatLayout == 0 && ImGui::GetContentRegionAvail().x >= wideNeed);
    {
        const char* modes[3] = { "auto", "wide", "per axis" };
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5.5f);
        if (ImGui::BeginCombo("layout##projstat", modes[std::clamp(app.projStatLayout, 0, 2)])) {
            for (int i = 0; i < 3; i++)
                if (ImGui::Selectable(modes[i], app.projStatLayout == i)) {
                    app.projStatLayout = i;
                    app.prefsDirty = true;
                }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("wide: one row per plane - region, row-mean and column-mean\n"
                              "sigma side by side, so a plane reads on one line.\n"
                              "per axis: one row per axis, as before.\n"
                              "auto: wide whenever the columns fit.");
        ImGui::SameLine();
        ImGui::TextDisabled("%s", wide ? "wide" : "per axis");
        ImGui::SameLine();
        static const char* DP[8] = { "auto", "0", "1", "2", "3", "4", "5", "6" };
        int dpIdx = app.projDecimals < 0 ? 0 : app.projDecimals + 1;
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0f);
        if (ImGui::BeginCombo("decimals##projstat", DP[std::clamp(dpIdx, 0, 7)])) {
            for (int i = 0; i < 8; i++)
                if (ImGui::Selectable(DP[i], dpIdx == i)) {
                    app.projDecimals = i == 0 ? -1 : i - 1;
                    app.prefsDirty = true;
                }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("every column prints ONE number of decimals and lines up\n"
                              "on the point, every side and plane in it included.\n"
                              "auto: the decimals that give the column's largest value\n"
                              "four significant digits and every other nonzero value\n"
                              "two (at most 6), kept when a frame step would make it\n"
                              "one fewer. 0-6: every column uses that many. A nonzero\n"
                              "value too small for them is written like 3.0e-07.\n"
                              "Copy table (TSV) is full precision either way.");
        ImGui::SameLine();
        if (ImGui::Checkbox("all", &app.projAllRow)) app.prefsDirty = true;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("adds one row over EVERY pixel of the ROI, planes mixed.\n"
                              "It is a different measurement from the per-plane rows,\n"
                              "not a fifth plane - mixing planes inside a per-plane\n"
                              "figure is the thing the plane split exists to prevent.");
        if (anySide) {
            ImGui::SameLine();
            static const char* ORD[2] = { "side, then ch", "ch, then side" };
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
            if (ImGui::BeginCombo("order##projstat", ORD[std::clamp(app.projStatOrder, 0, 1)])) {
                for (int i = 0; i < 2; i++)
                    if (ImGui::Selectable(ORD[i], app.projStatOrder == i)) {
                        app.projStatOrder = i;
                        app.prefsDirty = true;
                    }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("\"ch, then side\" puts R:A directly above R:B, which is\n"
                                  "what you want when comparing ONE plane across sides.");
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Copy table (TSV)##projstat")) {
            // The SAME walk both layouts draw from, so the clipboard can never
            // disagree with the screen about which rows exist or their order.
            // Full precision regardless of the display decimals: the display
            // setting is about scanning columns, the clipboard is about
            // reproducing numbers.
            std::string tsv = "# projection profile statistics";
            tsv += projRegionSaid(sides);     // every side's region, not A's
            const char* pmodes[3] = { "mean", "max", "min" };
            tsv += std::string("; reduce=") + pmodes[std::clamp(app.projMode, 0, 2)] + "; DN\n";
            // Provenance (docs/features/analysis/stats-taxonomy.md §8 判断5). This is the ONE export
            // surface that could not say which build produced it, and it is
            // also the surface whose sigma_row / sigma_col change meaning with
            // this release (ddof 0 -> 1). A number in a report has to be
            // traceable to the convention it was computed under; the app
            // version is what carries that. Temporal already had this form.
            {
                char ts[32] = "";
                time_t now = time(nullptr);
                if (struct tm* lt = localtime(&now))
                    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", lt);
                tsv += std::string("# app: viewer ") + viewerVersion() +
                       "  |  generated: " + ts + "\n";
            }
            // Every sigma column names its own ddof (判断4). Two conventions now
            // stand side by side in this very row - sigma_frame is the region's
            // own pixels (ddof=0, a settled value) and sigma_row / sigma_col are
            // the sigma of the row and column MEANS (ddof=1, a part of an
            // estimator) - and without the declaration the reader has no way to
            // tell them apart. It goes in the COLUMN NAME rather than a comment
            // because the documented way to read these files is pandas with
            // comment='#', which would drop exactly this line.
            tsv += "side\tch\tmean\tsigma_frame(ddof=0)\tsigma_row(ddof=1)\tsigma_col(ddof=1)\t"
                   "sigma_frame_pct(ddof=0)\tsigma_row_pct(ddof=1)\tsigma_col_pct(ddof=1)\t"
                   "pp_frame\tpp_row\tpp_col\tn_frame\tHFPN/RN(one-frame)\tVFPN/RN(one-frame)\t"
                   "noise_status\n";
            tsv += "# HFPN/RN=row/pixel; VFPN/RN=column/pixel. Full ROI mean-based spatial "
                   "estimates for a flat field, not separated fixed/temporal noise. "
                   "H/V vendor names vary; ratios are dimensionless.\n";
            int nRows = 0, nPending = 0;
            projForEachRow([&](const App::ProjState& S, const char* side, int i,
                               const char* plane) {
                if (i < 0) {   // a plane the other side has and this one does not
                    tsv += std::string(side) + (sideIsStale(side) ? " (stale)" : "") +
                           "\t" + (plane ? plane : "?");
                    for (int k = 0; k < 13; k++) tsv += "\t-";   // 10 values, n, 2 ratios
                    tsv += "\tunavailable: no such plane on this side\n";
                    nRows++;
                    return;
                }
                tsv += projTsvRow(S, side, sideIsStale(side), i);
                if (S.fPending) nPending++;
                nRows++;
            });
            ImGui::SetClipboardText(tsv.c_str());
            // ...and the toast says so when a frame column went out as words:
            // a paste is read later, away from the panel that was computing
            toast("copied " + std::to_string(nRows) + " row(s) (TSV)" +
                  (nPending ? std::string(" - frame statistics still computing on ") +
                              std::to_string(nPending) + " row(s)" : std::string()));
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("the table as tab-separated text, one row per side/plane,\n"
                              "with a provenance line. Full precision - the decimals\n"
                              "setting only affects the display.");
    }
    // Before the scrolling table: a footer after it can sit below the visible
    // panel, hiding the single-frame limitation exactly where numbers are read.
    ImGui::TextWrapped("HFPN/RN = row/pixel; VFPN/RN = column/pixel. One-frame spatial "
                       "estimates for a flat field, not temporal RN. * = clamped; hover for details.");
    std::string pooledMosaic;      // the sides whose "all" row is a mosaic's
    for (const ProjSide& sd : sides)
        // ...and only where THE ROW THIS SENTENCE IS ABOUT really has numbers.
        // `cell`, `allRow` and `unavail` are all properties of the SIDE; what the
        // sentence promises is that the pooled region statistics stand, and that
        // is `fStat[4].valid` - a property of the ROW. The refused side was
        // accounted for (no profile, so dashes, and its own notice explains it)
        // and "not refused, but this row has no numbers" was not: an ROI whose
        // every pixel is non-finite leaves slot 4 invalid, and the side was then
        // named under a sentence saying its mean and sigma stand.
        //
        // This opens no silence. put(4) runs on exactly the pixels put(s) runs
        // on (recomputeProjectionIfNeeded, panel_histogram.inc), so an invalid
        // slot 4 means every plane's region statistics are invalid too - and the
        // per-plane no-curve notice above is already saying "no finite sample at
        // any of its N position(s)" for each of them.
        // (A PENDING slot 4 counts: its numbers are on their way, and a
        // sentence that vanished for the length of the pass and came back
        // would move every line under it twice - issue #283.)
        if (sd.S->cell > 1 && sd.S->allRow && sd.S->unavail.empty() &&
            (sd.S->fStat[4].valid || sd.S->fPending)) {
            if (!pooledMosaic.empty()) pooledMosaic += ", ";
            pooledMosaic += sd.name;
        }
    if (!pooledMosaic.empty()) g_projFootProbe = "pooled-mosaic=" + pooledMosaic;
    if (!pooledMosaic.empty())
        // WHAT "all" HAS ON A MOSAIC, and it is a shorter list than the panel's
        // other rows. It has the pooled REGION statistics - the mean and sigma
        // over the region's pixels, planes mixed, which is what the row was
        // added for - and it has nothing along either axis: no curve, no p-p
        // line under the plots, and mean (axis), sigma (axis), its % and its
        // p-p all "-" in the table and in the TSV.
        //
        // The reason is one sentence: a column mean taken ACROSS the mosaic is
        // the planes' level difference, not the column's. Every column carries
        // the same mix of planes, so the profile is dense and perfectly
        // plottable and means the inter-plane offset - measured on a 16x16 RGGB
        // frame, p-p 415 DN of which 400 is the step between the planes and 15
        // is all the column structure there is. The earlier wording named only
        // sigma (row), sigma (col) and their p-p, which left mean (axis) out
        // and did not match what the table showed.
        // Asked of EVERY side, not of A. A B or a C that is the mosaic put
        // dashes in its own rows with no sentence anywhere on the panel, which
        // is the silence this notice exists to stop.
        ImGui::TextWrapped("\"all\" on a mosaic (%s): pooled REGION statistics only - "
                           "the mean and " SIGMA " (frame) over the region's pixels, "
                           "planes mixed. No curve, no p-p line, and no axis-direction "
                           "numbers (mean (axis), " SIGMA " (axis), %% and p-p are "
                           "\"-\"): unavailable: pooled planes. A column mean taken "
                           "across the mosaic is the planes' LEVEL DIFFERENCE, not the "
                           "column's.", pooledMosaic.c_str());
    // every row the walk will draw, the "-" ones included: they take a line too.
    // The same number the height budget above reserved for, counted once.
    const int tablePlanes = tableRowsWalked;
    const int tableRows = wide ? tablePlanes : tablePlanes * (int(app.showProjH) + int(app.showProjV));
    // ScrollX's default height is the REMAINING window space. At a larger UI
    // scale that can be zero, so scrolling the panel never reveals its rows.
    // Give the table its content height; the containing panel scrolls vertically.
    const float tableH = (ImGui::GetTextLineHeight() + 2 * ImGui::GetStyle().CellPadding.y) *
                         (tableRows + 1) + ImGui::GetStyle().ScrollbarSize + 2;
    // ---- the cells, decided before the table is drawn (issue #313) ----------
    // A column's decimals and its point x come from EVERY row of it - every
    // side, every plane - so the rows are gathered first and the table is drawn
    // from what was gathered. The TSV above reads the same ProjState through
    // projTsvRow and is untouched by any of this: this is how the screen
    // spells a number, not which number it is.
    //
    // The key a column's shape is remembered under: which sides, looking at
    // which stack, split into how many planes. A different comparison starts
    // its columns again; the next frame of the same one is held to them.
    std::string numKey;
    for (const ProjSide& sd : sides)
        numKey += sd.name + "=" + sd.label + "#" + std::to_string(sd.S->nSeries) + "/" +
                  std::to_string(sd.S->cell) + ";";
    numKey += "plane=" + std::to_string(app.histPlane);
    auto shapeCols = [&](const char* table, const std::vector<ProjTableRow>& rows,
                         const char* const* heads, int nNum) {
        const NumMetrics m = numMetricsNow();
        std::vector<NumCol> out;
        for (int k = 0; k < nNum; k++) {
            std::vector<double> vals;
            float markW = 0, wordW = 0;
            bool pending = false;   // a side's every-pixel pass has not landed yet
            for (const ProjTableRow& r : rows) {
                const ProjCell& c = r.c[(size_t)k];
                if (c.kind == ProjCell::Num) {
                    vals.push_back(c.v);
                    if (c.clamped) markW = std::max(markW, m.textW("*"));
                } else {
                    wordW = std::max(wordW, m.textW(projCellWord(c)));
                    pending |= c.kind == ProjCell::Pending;
                }
            }
            NumColState& st = g_projNumCols[std::string(table) + "/" + heads[k]];
            NumCol col = numColDecide(st, numKey, vals, app.projDecimals, markW, wordW,
                                      m.textW(heads[k]), m, pending);
            col.probe = heads[k];
            out.push_back(col);
        }
        return out;
    };
    // the row's own columns (side, axis, ch), then its numbers
    auto drawRows = [&](const std::vector<ProjTableRow>& rows, const std::vector<NumCol>& cols,
                        bool axisCol) {
        for (const ProjTableRow& r : rows) {
            if (r.stale) ImGui::PushStyleColor(ImGuiCol_Text,
                                               ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
            ImGui::TableNextRow();
            if (anySide) { ImGui::TableNextColumn(); ImGui::TextDisabled("%s", r.side.c_str()); }
            if (axisCol) {
                ImGui::TableNextColumn();
                ImGui::TextDisabled(r.horizontal ? "H (col)" : "V (row)");
            }
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", r.plane.c_str());
            for (size_t k = 0; k < r.c.size(); k++) {
                ImGui::TableNextColumn();
                drawProjCell(r.c[k], cols[k], r.S, r.i);
            }
            if (r.stale) ImGui::PopStyleColor();
        }
    };
    if (wide) {
        // sigma_f = the REGION's own sigma (how much the pixels differ)
        // sigma_v = sigma of the row means    (horizontal banding / row FPN)
        // sigma_h = sigma of the column means (vertical striping / column FPN)
        // ONE mean, not three - and the one printed is the REGION's,
        // over every pixel of it (issue #283). Where the H pass also
        // covers every pixel (step == cell) the mean of the column
        // means is the same number twice, and --precision-selftest P7c
        // holds them to it; once it strides (step > cell: mono from 4 Mpx, Bayer from 3 Mpx, quad Bayer from 2.5 Mpx)
        // the column and row means are
        // each over a stride of the region and differ from it - the V pass
        // by ~0.04 DN on a 4000x3000 frame. Which is why this table prints
        // fStat and not an axis: it says "the region", and every row of it
        // means the same thing.
        // the literal is split after each escape: "\xcf\x83f" would be read
        // as \xcf followed by the 3-digit escape \x83f, which is not a byte
        // Spelled out rather than initialled. "sigma-f" needs the footnote
        // to be read at all; "sigma (frame)" is read on sight, and these
        // are numbers people copy into a report where the header travels
        // with them.
        static const char* WH[12] = { "mean",
                                      SIGMA " (frame)", SIGMA " (row)", SIGMA " (col)",
                                      SIGMA " (frame) %", SIGMA " (row) %", SIGMA " (col) %",
                                      "p-p frame", "p-p row", "p-p col",
                                      "HFPN/RN", "VFPN/RN" };
        std::vector<ProjTableRow> rows;
        projForEachRow([&](const App::ProjState& S, const char* side, int i,
                           const char* plane) {
            ProjTableRow r;
            r.S = &S; r.side = side; r.i = i; r.stale = sideIsStale(side);
            if (i < 0) {
                // ...a plane this side does not have: the name, then nothing.
                // The row is KEPT so that the line under R:A is still about R.
                r.plane = plane ? plane : "?";
                r.c.assign(12, ProjCell{});
                rows.push_back(std::move(r));
                return;
            }
            r.plane = S.seriesNames[i] ? S.seriesNames[i] : "?";
            const App::ProjState::Stats& f = S.fStat[i];
            const App::ProjState::Stats& hh = S.hStat[i];
            const App::ProjState::Stats& vv = S.vStat[i];
            // PENDING before the fallback: the column mean is a
            // different number (every step-th row), and printing it in
            // the region's column while the region's is computing is
            // the stale-number failure by another route (issue #283)
            if (f.valid)          r.c.push_back(projCellNum(f.mean));
            else if (S.fPending)  r.c.push_back(projCellPending());
            else if (hh.valid)    r.c.push_back(projCellNum(hh.mean));
            else                  r.c.push_back(ProjCell{});
            const App::ProjState::Stats* trio[3] = { &f, &vv, &hh };
            // k == 0 is the frame column of each triple
            auto cell3 = [&](int k, double v) {
                if (k == 0 && S.fPending) r.c.push_back(projCellPending());
                else if (trio[k]->valid)  r.c.push_back(projCellNum(v));
                else                      r.c.push_back(ProjCell{});
            };
            for (int k = 0; k < 3; k++) cell3(k, trio[k]->sd);
            for (int k = 0; k < 3; k++) cell3(k, trio[k]->pct);
            for (int k = 0; k < 3; k++) cell3(k, trio[k]->pp);
            r.c.push_back(projNoiseCell(S, i, true));
            r.c.push_back(projNoiseCell(S, i, false));
            rows.push_back(std::move(r));
        });
        const std::vector<NumCol> cols = shapeCols("w", rows, WH, 12);
        // side? + ch + the twelve value columns - keep this equal to the
        // number of TableSetupColumn calls or ImGui asserts and the table is
        // drawn wrong. It went out of step when "mean" was added back.
        int wCols = (anySide ? 1 : 0) + 1 + 12;
        if (ImGui::BeginTable("projstatw", wCols, ImGuiTableFlags_SizingFixedFit |
                                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX,
                              ImVec2(0, tableH))) {
            if (anySide)
                ImGui::TableSetupColumn("side", ImGuiTableColumnFlags_WidthFixed,
                                        ImGui::GetFontSize() * 1.6f);
            ImGui::TableSetupColumn("ch", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 2.4f);
            // the width each column's numbers decided, not one for all: the
            // table is not resizable, so ImGui takes it as the column's width
            for (int c = 0; c < 12; c++)
                ImGui::TableSetupColumn(WH[c], ImGuiTableColumnFlags_WidthFixed, cols[(size_t)c].width);
            ImGui::TableHeadersRow();
            // the header abbreviations are not self-evident, and this table is
            // the one people will read numbers off into a report
            if (ImGui::TableGetHoveredColumn() >= (anySide ? 2 : 1) &&
                ImGui::TableGetHoveredColumn() < (anySide ? 12 : 11))
                ImGui::SetTooltip("f = the whole region, every pixel     v = the row means (horizontal banding)\n"
                                  "h = the column means (vertical striping)\n"
                                  "%% is sigma / mean.  p-p is max - min.  All values in DN.\n"
                                  "\"%s\": a large region's every-pixel pass is still running.",
                                  PROJ_FRAME_PENDING);
            drawRows(rows, cols, false);
            ImGui::EndTable();
        }
        ImGui::TextDisabled("frame = the whole region, every pixel; row = the row means (banding); "
                            "col = the column means (striping). DN");
        projSayPlaneMismatch();
    } else
    {
    // one row per (side, axis, plane). The table's axis is the QUANTITY, so
    // A and B cannot be a column pair here - they are rows, and the side
    // column says which is which (docs/features/compare/ab-stats-plan.md 4).
    //
    // sigma-f rides next to the mean on every row: the profile sigma beside
    // it is a spread of MEANS, and without the region's own sigma there is
    // nothing to judge it against. The axis column already says which
    // profile the bare sigma belongs to, so it needs no letter of its own -
    // naming it "sigma h,v" would say both when each row is only one.
    // "(axis)", like the three columns below it, because this mean is the
    // mean OF THE PROFILE named in the axis column - not the region's.
    //
    // The two are different measurements over different sample sets, and
    // saying so is the whole fix (issue #145). The region moments are
    // over every pixel (issue #283). The H pass visits every column of
    // every step-th ROW, so while step == cell its mean IS the region
    // mean (--precision-selftest P7c asserts it) and once it strides
    // (step > cell: mono from 4 Mpx, Bayer from 3 Mpx, quad Bayer from 2.5 Mpx) it is
    // a stride of it (P7e). The V pass visits every row of every step-th
    // COLUMN - different pixels again - and measured on a 4000x3000 frame
    // at ~3000 DN the two axis means differ by 12 ppm. That is
    // larger than the float-accumulator defect PR #144 removed (4.9 ppm)
    // and it survives at %.6g on screen and %.9g in the TSV.
    //
    // Nothing was computed wrongly. Two honest numbers were sharing one
    // header, and which one you read depended on the layout the panel
    // happened to be in - the failure the WIDE table's own comment names
    // ("a number that differs by where it is shown"). The wide table keeps
    // its one region mean; this one now says whose mean it prints.
    //
    // A bare sigma here means "of the means named in the axis column", and
    // nothing on the header said so. Each row IS one axis, so the header
    // cannot name a single one - it points at the axis column instead, and
    // matches the two columns after it rather than reading "this axis".
    static const char* AH[7] = { "mean (axis)", SIGMA " (frame)", SIGMA " (axis)",
                                 SIGMA " (axis) %", "p-p (axis)", "HFPN/RN", "VFPN/RN" };
    std::vector<ProjTableRow> rows;
    auto rows1 = [&](const App::ProjState& S, const char* side, int s, const char* plane,
                     bool horizontal) {
        ProjTableRow r;
        r.S = &S; r.side = side; r.i = s; r.horizontal = horizontal;
        r.stale = sideIsStale(side);
        if (s < 0) {   // the same "-" row as the wide table's, one per axis here
            r.plane = plane ? plane : "?";
            r.c.assign(7, ProjCell{});
            rows.push_back(std::move(r));
            return;
        }
        r.plane = S.seriesNames[s] ? S.seriesNames[s] : "?";
        const App::ProjState::Stats& st = horizontal ? S.hStat[s] : S.vStat[s];
        r.c.push_back(st.valid ? projCellNum(st.mean) : ProjCell{});
        if (S.fStat[s].valid)  r.c.push_back(projCellNum(S.fStat[s].sd));
        else if (S.fPending)   r.c.push_back(projCellPending());
        else                   r.c.push_back(ProjCell{});
        r.c.push_back(st.valid ? projCellNum(st.sd) : ProjCell{});
        r.c.push_back(st.valid ? projCellNum(st.pct) : ProjCell{});
        r.c.push_back(st.valid ? projCellNum(st.pp) : ProjCell{});
        r.c.push_back(projNoiseCell(S, s, true));
        r.c.push_back(projNoiseCell(S, s, false));
        rows.push_back(std::move(r));
    };
    if (app.showProjH)
        projForEachRow([&](const App::ProjState& S, const char* side, int i,
                           const char* plane) { rows1(S, side, i, plane, true); });
    if (app.showProjV)
        projForEachRow([&](const App::ProjState& S, const char* side, int i,
                           const char* plane) { rows1(S, side, i, plane, false); });
    const std::vector<NumCol> cols = shapeCols("a", rows, AH, 7);
    int nCols = (anySide ? 3 : 2) + 7;
    if (ImGui::BeginTable("projstats", nCols, ImGuiTableFlags_SizingFixedFit |
                                              ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX,
                          ImVec2(0, tableH))) {
        if (anySide)
            ImGui::TableSetupColumn("side", ImGuiTableColumnFlags_WidthFixed,
                                    ImGui::GetFontSize() * 1.6f);
        ImGui::TableSetupColumn("axis", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 3);
        ImGui::TableSetupColumn("ch", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 2.4f);
        for (int c = 0; c < 7; c++)
            ImGui::TableSetupColumn(AH[c], ImGuiTableColumnFlags_WidthFixed, cols[(size_t)c].width);
        ImGui::TableHeadersRow();
        drawRows(rows, cols, true);
        ImGui::EndTable();
    }
    ImGui::TextDisabled(SIGMA " (frame) = the whole region, every pixel.  " SIGMA " (axis) = of the means "
                        "in the axis column:\n"
                        "column means = column FPN, row means = row FPN. DN");
    projSayPlaneMismatch();
    }
}

// ---- linearity ---------------------------------------------------------------
// The folder structure IS the experiment: each stack was captured at one
// exposure level, so level comes from the stack (auto-read from its name,
// editable), the response comes from the frames, and the fit answers the two
// questions a sensor evaluation starts with - is the response linear, and what
// is the conversion gain. CFA planes stay separate throughout: mixing them
// turns channel sensitivity differences into fake nonlinearity.

// "100lx/frame_###.npy" -> 100; "00/f_###" -> 0; "run42_200ms.npy [remote]" -> 42.
// Rule: the first number in the FOLDER part when there is one, else in the whole
// name. Deliberately simple - this is only a SUGGESTION a human confirms, and
// srcOut reports the text it was read out of so the modal can show its work.
// (the default for srcOut is on the forward declaration, with the model.)
static double extractLevelFromName(const std::string& name, std::string* srcOut) {
    std::string part = name;
    size_t slash = part.find_last_of('/');
    if (slash != std::string::npos && slash > 0) part = part.substr(0, slash);
    else {
        // No folder qualifier (a stack opened straight out of its own folder):
        // the FILE part is all there is, and its frame-axis extent is a frame
        // count, never an illuminance. Cut the extent run out before reading -
        // "0000..0003.npy" must stay "no level here", exactly as "????.npy"
        // did before the extent replaced the wildcard.
        size_t d = part.find("\xE2\x80\xA5");
        if (d != std::string::npos) {
            size_t a = d, b = d + 3;
            while (a > 0 && isdigit((unsigned char)part[a - 1])) a--;
            while (b < part.size() && isdigit((unsigned char)part[b])) b++;
            part.erase(a, b - a);
        }
    }
    if (srcOut) srcOut->clear();
    for (size_t i = 0; i < part.size(); i++) {
        if (isdigit((unsigned char)part[i])) {
            // avoid the "###" pattern placeholder and sizes like 640x480
            if (srcOut) *srcOut = part;
            return atof(part.c_str() + i);
        }
    }
    return std::numeric_limits<double>::quiet_NaN();
}

struct StackStats {
    bool valid = false;
    int frames = 0, nPl = 1;
    double mean[4] = {}, sigmaT[4] = {};
    uint64_t nonFinite = 0;       // samples EXCLUDED, reported not hidden
    size_t dropped = 0;           // pixels with fewer than 2 valid frames
    size_t unknown = 0;           // samples with NO valid frame: the mean does not exist
    // Per-sample valid-count extremes over the region. Equal = every sample
    // folded the same number of frames; unequal is exactly what the SUM fold
    // must declare (docs/analysis-layers.md §3.2: sums over different counts
    // are different quantities pixel to pixel).
    uint32_t cntMin = 0, cntMax = 0;
    std::string err;
};

// Per-plane mean and temporal sigma of one stack's resident frames, over the
// given ROI. The same statistic the server aggregate computes, evaluated on
// whatever is local - which covers NAS data and fully fetched remote stacks.
//
// foldOut (optional): the PER-PIXEL temporal fold over the ROI, interleaved
// exactly like a frame's pixels (rw*rh*C floats) - the mean by default, the
// sum when `fold` says so (docs/analysis-layers.md §3.2: the fold is a
// choice, and both come off ONE accumulator). This is the picture "Open frame
// average" / "Open frame sum" opens, and it comes out of THIS accumulator on
// purpose - the mean drawn on screen and the mean printed in the Temporal
// table are then the same number by construction, not by two functions
// agreeing today. (Doing it twice is the defect this codebase keeps finding:
// PRNU twice, naturalLess versus compare, the channel rule in three places.)
// A sample no frame had a finite value for is NaN there - unknown, and said
// so, rather than 0, which would be a measurement.
static StackStats computeStackStats(int seqId, int rx, int ry, int rw, int rh,
                                    std::vector<float>* foldOut = nullptr,
                                    int fold = FOLD_MEAN) {
    StackStats out;
    std::vector<int> fr = framesOfSeq(seqId);
    const ImageDoc* first = nullptr;
    std::vector<const ImageDoc*> use;
    for (int idx : fr) {
        const ImageDoc* d = app.images[idx].get();
        if (d->src->remoteStep > 1 || d->px().empty()) continue;   // previews lie
        if (!first) first = d;
        if (d->w != first->w || d->h != first->h || d->ch != first->ch) continue;
        use.push_back(d);
    }
    if (use.size() < 2) { out.err = "needs >= 2 loaded frames"; return out; }
    int W = first->w, H = first->h, C = first->ch;
    rx = std::clamp(rx, 0, W - 1); ry = std::clamp(ry, 0, H - 1);
    rw = rw <= 0 ? W - rx : std::min(rw, W - rx);
    rh = rh <= 0 ? H - ry : std::min(rh, H - ry);
    size_t samples = (size_t)rw * rh * C;
    if (samples > (size_t)32 << 20) { out.err = "ROI too large (max 32M samples)"; return out; }
    // Per-sample valid counts. A NaN must be EXCLUDED, not folded in: skipping
    // it in the accumulator while keeping N as the divisor pulls the mean
    // toward 0 by (N-k)/N and corrupts the variance in the same direction -
    // understated noise that looks perfectly plausible. serve.cpp has done it
    // this way since it was written ("Silent optimism is the worst failure");
    // this is the same arithmetic, so the two sides now agree in VALUE and in
    // what they state.
    std::vector<double> sum(samples, 0.0), sum2(samples, 0.0);
    std::vector<uint32_t> cnt(samples, 0);
    for (const ImageDoc* d : use)
        for (int y = 0; y < rh; y++) {
            const float* row = &d->px()[((size_t)(ry + y) * W + rx) * C];
            double* s1 = &sum[(size_t)y * rw * C];
            double* s2 = &sum2[(size_t)y * rw * C];
            uint32_t* cn = &cnt[(size_t)y * rw * C];
            for (size_t i = 0; i < (size_t)rw * C; i++) {
                double v = row[i];
                if (!std::isfinite(v)) { out.nonFinite++; continue; }
                s1[i] += v; s2[i] += v * v; cn[i]++;
            }
        }
    if (foldOut) {
        // float32 out, DOUBLE all the way in. sum[] is double for exactly this
        // reason: adding hundreds of float32 samples in float32 loses low bits
        // at up to half a ULP per add, and a dark-current map IS its low bits -
        // the whole point of averaging N frames is to see what one frame's noise
        // buries. A pixel no frame had a finite value for comes out NaN, which
        // every panel already reads as "not measured"; 0 would be a measurement.
        // The sum is the same accumulator without the divide - which is why it
        // shares the mean's precision and the mean's NaN discipline for free.
        foldOut->resize(samples);
        for (size_t i = 0; i < samples; i++)
            (*foldOut)[i] = cnt[i]
                ? (float)(fold == FOLD_SUM ? sum[i] : sum[i] / (double)cnt[i])
                : std::numeric_limits<float>::quiet_NaN();
    }
    out.nPl = first->cfa ? 4 : 1;
    double plM[4] = {}, plV[4] = {};
    size_t plC[4] = {};
    uint32_t cmin = std::numeric_limits<uint32_t>::max(), cmax = 0;
    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++) {
            int p = first->cfa ? cfaChannelAt(*first, rx + x, ry + y) : 0;
            for (int c = 0; c < C; c++) {
                size_t i = ((size_t)y * rw + x) * C + c;
                cmin = std::min(cmin, cnt[i]); cmax = std::max(cmax, cnt[i]);
                double nI = (double)cnt[i];
                if (nI < 1) out.unknown++;                 // and no mean either
                if (nI < 2) { out.dropped++; continue; }   // no variance to speak of
                double m = sum[i] / nI;
                double var = std::max(0.0, sum2[i] / nI - m * m) * (nI / (nI - 1.0));
                plM[p] += m; plV[p] += var; plC[p]++;
            }
        }
    for (int p = 0; p < out.nPl; p++) {
        if (!plC[p]) continue;
        out.mean[p] = plM[p] / (double)plC[p];
        out.sigmaT[p] = sqrt(plV[p] / (double)plC[p]);
    }
    out.cntMin = cmin == std::numeric_limits<uint32_t>::max() ? 0 : cmin;
    out.cntMax = cmax;
    out.frames = (int)use.size();
    out.valid = true;
    return out;
}

// The FRAME member's response (docs/analysis-layers.md §3.3): the spatial mean
// per plane of ONE standalone frame over the ROI, in the same StackStats
// vessel so a mixed member table has one shape. frames = 1, sigmaT stays 0 and
// the row that carries this says hasSigma = false - a single frame has no time
// axis, and the canon forbids dressing anything up as its sigma_t. The plane
// discipline (CFA by position, non-CFA pooled into plane 0) and the per-sample
// NaN exclusion (counted, never folded into a divisor) are computeStackStats'
// own, so a frame member's mean and a stack member's mean are the same
// quantity by construction.
static StackStats computeFrameStats(const ImageDoc* d, int rx, int ry, int rw, int rh) {
    StackStats out;
    if (!d || d->px().empty() || d->src->remoteStep > 1) {
        out.err = "frame not resident";
        return out;
    }
    int W = d->w, H = d->h, C = d->ch;
    rx = std::clamp(rx, 0, W - 1);
    ry = std::clamp(ry, 0, H - 1);
    rw = rw <= 0 ? W - rx : std::min(rw, W - rx);
    rh = rh <= 0 ? H - ry : std::min(rh, H - ry);
    out.nPl = d->cfa ? 4 : 1;
    double sum[4] = {};
    size_t cnt[4] = {};
    for (int y = 0; y < rh; y++) {
        const float* row = &d->px()[((size_t)(ry + y) * W + rx) * C];
        for (int x = 0; x < rw; x++) {
            int p = d->cfa ? cfaChannelAt(*d, rx + x, ry + y) : 0;
            for (int c = 0; c < C; c++) {
                double v = row[(size_t)x * C + c];
                if (!std::isfinite(v)) { out.nonFinite++; continue; }
                sum[p] += v;
                cnt[p]++;
            }
        }
    }
    size_t total = 0;
    for (int p = 0; p < out.nPl; p++) total += cnt[p];
    if (!total) { out.err = "no finite samples in the region"; return out; }
    for (int p = 0; p < out.nPl; p++)
        if (cnt[p]) out.mean[p] = sum[p] / (double)cnt[p];
    out.frames = 1;
    out.cntMin = out.cntMax = 1;
    out.valid = true;
    return out;
}

// ---- frame average / frame sum: a stack's time axis, folded to ONE frame ----
// One tooltip for every door into it: the Browse entry points and the Files
// panel item must not describe the same operation several different ways. (The
// count of those doors is deliberately not written here - a number in a comment
// is a number nobody re-checks; grep AVG_TIP for the list.)
// non-static since P7: the Browse ctx menus show the same tooltip (host.h)
const char* AVG_TIP =
    "Open the stack's PER-PIXEL MEAN across frames as one frame -\n"
    "a dark-current map, a flat field, the level sigma_t is the noise\n"
    "around. Accumulated in double; non-finite samples are excluded\n"
    "per pixel and counted. A mosaic stays a mosaic. The result is a\n"
    "computed frame, not a capture, and says so in its name and note;\n"
    "the stack itself stays open beside it.";
// ...and the sum fold beside it (docs/analysis-layers.md §3.2: the fold is a
// mean / sum CHOICE). Static, unlike AVG_TIP: Browse's doors say "average" and
// keep meaning it - the sum is selected where the open stack lives, in Files.
static const char* SUM_TIP =
    "Open the stack's PER-PIXEL SUM across frames as one frame -\n"
    "the same accumulator as the frame average, without the divide.\n"
    "Accumulated in double; non-finite samples are excluded per pixel\n"
    "and counted, so pixels with NaN frames sum FEWER terms - the\n"
    "note declares the per-pixel count range and a warning names the\n"
    "exclusions. For comparing pixels, prefer the average.";

// A STACK-level operation whose VALUE is a FRAME. docs/terminology.md makes that
// an ordinary frame hanging straight off the source's batch ("単発 frame は stack
// を経由せず batch に直接ぶら下がってよい"), seqId 0 - so Histogram, Projection
// and ROIs work on it because there is nothing here for them to special-case.
// The picture is the point: a dark-current map, a flat field, the thing sigma_t
// is the noise AROUND. Getting it today means opening N frames and leaving.
//
// THE FOLD IS A CHOICE - mean or sum, mean the default (docs/analysis-layers.md
// §3.2, 判断record 3). The original ruling draft banned the sum because NaN
// exclusion gives it a per-pixel population; the user's correction stands: the
// mean has the same varying population, normalization only hides it. So
// honesty is by DECLARATION, for both folds alike - NaN present raises a
// warning, the exclusion count and the valid frame count always travel with
// the result, and the sum additionally declares its per-pixel count range,
// because sums over different counts are different quantities pixel to pixel
// (the per-pixel count MAP has no vessel until #49; the range in the note is
// the declaration this build can already make).
//
// PROVENANCE IS THE HARD PART. This image looks exactly like a capture and will
// end up in a report as one if it does not keep saying otherwise. So it says it
//   - in its NAME, which is what the Files panel and every title bar show,
//   - in its NOTE, which is what the Inspector shows (and the Files tooltip,
//     which now falls back to the note when there is no path to print),
//   - and through a session, by avgOfPath below.
// src->path stays EMPTY - deliberately, and this is the load-bearing line. Give
// it the source file's path, the way materializeDerivedFrame does, and
// isSavedLine writes an ordinary `image` line; the next session then reloads
// frame 0 from disk and presents ONE CAPTURE as the mean, under this name, with
// no note left to contradict it. Empty path means the session cannot save the
// pixels, so it saves the RECIPE instead and takes the mean again.
//
// THE SOURCE STACK STAYS OPEN. Averaging reads every frame to yield one, so
// closing the source afterwards would look like a saving. It is not: the note
// names that stack, and provenance pointing at something the program silently
// destroyed is worth less than the memory. Close stack is one click away in the
// same menu, and there the user can see what they are closing.
// `expect` is a session's generation record (§10.2): compare what we fold
// against what the saved picture was folded from, and SAY when they differ.
// `into` is Recompute (§10.1): fold into this existing reduced frame instead
// of opening a new one - same uid, same batch, same display range; only the
// pixels and the record move, and the stale mark clears because the record is
// now the current key.
static bool stackReduceFrame(int seqId, int fold, std::string& err,
                             const App::PendingAvg* expect = nullptr,
                             ImageDoc* into = nullptr) {
    const bool sumF = fold == FOLD_SUM;
    const char* noun = sumF ? "sum" : "average";   // the fold IS the name
    const App::SeqInfo* si = seqInfo(seqId);
    if (!si) { err = "that stack is not open"; return false; }
    const std::string srcName = si->name;
    const int expected = si->expectedFrames;
    const int srcRev = si->stackRev;   // the §10.1 key, at compute time
    std::vector<int> fr = framesOfSeq(seqId);
    // The reference frame is the first RESIDENT full-resolution one - the same
    // frame computeStackStats measures against, since a remote preview is a
    // decimated stand-in and its pixels are not this stack's pixels.
    const ImageDoc* ref = nullptr;
    for (int idx : fr) {
        const ImageDoc* d = app.images[idx].get();
        if (d->src->remoteStep > 1 || d->px().empty()) continue;
        ref = d;
        break;
    }
    if (!ref) { err = "no frame of \"" + srcName + "\" is loaded yet"; return false; }
    // Everything read off ref or si must be COPIED OUT before addImage: the
    // push_back below can reallocate app.images and both pointers dangle.
    const int W = ref->w, H = ref->h, C = ref->ch;
    const int refCfa = ref->cfa, refCfaPat = ref->cfaPattern, refLut = ref->displayLut;
    const bool refColorize = ref->cfaColorize;
    const float refBlack = ref->black, refWhite = ref->white;
    const int refBatch = ref->batchId;
    // The stack's FIRST frame names it for the session, resident or not - the
    // same key Series members travel by, for the same reason (paths round-trip;
    // ids do not survive a session and names are renameable and not unique).
    const std::string firstPath = app.images[fr.front()]->src->path;
    // ...and WHICH member of that file, when it has members: two 3-D members of
    // one .npz share this path and §6.2's tuple tells them apart by nothing
    // else, so a path-only recipe folded whichever of them came first.
    const std::string firstMember = app.images[fr.front()]->src->member;
    // The INPUT TUPLE record (§10.2 / §6.2): one digest over the identity
    // tuple of every member the fold will read - (path or url, member,
    // fileFrame, remoteFrame, mtime, fsize), each statted at decode time, so
    // the record describes the pixels that actually went in, not whatever the
    // disk holds at some later moment. The member walk is computeStackStats's
    // own `use` selection verbatim (previews and ragged frames excluded), so
    // the digest counts exactly the frames the numbers count.
    uint64_t srcDig = 1469598103934665603ull;      // FNV-1a 64 offset basis
    int srcDigN = 0;
    {
        auto digAdd = [&srcDig](const void* p, size_t n) {
            const uint8_t* b = (const uint8_t*)p;
            for (size_t i = 0; i < n; i++) { srcDig ^= b[i]; srcDig *= 1099511628211ull; }
        };
        const ImageDoc* first = nullptr;
        for (int idx : fr) {
            const ImageDoc* d = app.images[idx].get();
            if (d->src->remoteStep > 1 || d->px().empty()) continue;
            if (!first) first = d;
            if (d->w != first->w || d->h != first->h || d->ch != first->ch) continue;
            const FrameSource& s = *d->src;
            digAdd(s.path.data(), s.path.size());
            digAdd(s.remoteUrl.data(), s.remoteUrl.size());
            digAdd(s.member.data(), s.member.size());
            digAdd(&s.fileFrame, sizeof s.fileFrame);
            digAdd(&s.remoteFrame, sizeof s.remoteFrame);
            digAdd(&s.mtime, sizeof s.mtime);
            digAdd(&s.fsize, sizeof s.fsize);
            srcDigN++;
        }
    }
    char whenTs[32] = "";                          // "computed WHEN" - #82's 4th
    {                                              // question was exactly this
        time_t nowT = time(nullptr);
        if (struct tm* lt = localtime(&nowT))
            strftime(whenTs, sizeof whenTs, "%Y-%m-%d %H:%M:%S", lt);
    }
    std::vector<float> folded;
    // ONE accumulator in the program, for either fold. This is the one the
    // Temporal panel's mean and sigma_t come out of, so the number under the
    // picture and the number in the table cannot disagree - see
    // computeStackStats. The sum is the same pass without the divide.
    StackStats st = computeStackStats(seqId, 0, 0, W, H, &folded, fold);
    if (!st.valid) {
        err = "frame " + std::string(noun) + " of \"" + srcName + "\": " + st.err;
        return false;
    }
    const int n = st.frames;
    const int N = std::max(expected, n);
    const std::string ofN = n < N ? std::to_string(n) + " of " + std::to_string(N)
                                  : std::to_string(n);
    const std::string rName = srcName + "  frame " + noun + " (" + ofN + " frames)";
    // docs/terminology.md, 実装上の不変条件: "部分ロードされた stack の集計は
    // 「何枚中何枚か」を必ず併記する". The canon says STATE the ratio, not refuse
    // the aggregate - every other stack-level statistic in the program (montage,
    // Temporal, the linearity rows) already reads that way, and a mean over 8 of
    // 24 frames is a real measurement of 8 frames. What it must never do is call
    // itself "the average", so the count is in the name, in the note, and in a
    // warning toast; and the count is of frames actually AVERAGED (st.frames),
    // not of frames present, so a ragged or preview frame cannot inflate it.
    std::string note = "frame " + std::string(noun) + " of \"" + srcName +
                       "\": per-pixel " + (sumF ? "sum" : "mean") + " over " +
                       ofN + " frame(s), accumulated in double";
    if (st.nonFinite)
        note += "; " + std::to_string((unsigned long long)st.nonFinite) +
                (sumF ? " non-finite sample(s) EXCLUDED - each pixel sums only "
                        "its own finite frames"
                      : " non-finite sample(s) EXCLUDED - each pixel's own denominator");
    // §3.2's one caution that is the SUM's alone: per-pixel exclusion gives it
    // a per-pixel term count, and two sums over different counts are different
    // quantities. The range is the declaration (the count MAP waits on #49's
    // vessel); the mean needs none, its varying population is already priced
    // into each pixel's own denominator above.
    if (sumF && st.cntMin != st.cntMax)
        note += "; per-pixel valid frame counts vary (" + std::to_string(st.cntMin) +
                ".." + std::to_string(st.cntMax) + " of " + std::to_string(n) +
                ") - sums over different counts are different quantities pixel to pixel";
    if (st.unknown)
        note += "; " + std::to_string((unsigned long long)st.unknown) +
                " sample(s) had no finite frame at all and are NaN here";
    if (n < N)
        note += "; the stack is PARTLY LOADED - this is the " +
                std::string(sumF ? "sum" : "mean") + " of the " +
                std::to_string(n) + " frame(s) present, not of all " + std::to_string(N);
    if (firstPath.empty())
        note += "; no file path behind the source stack, so a session cannot "
                "recompute this frame";
    // WHEN this picture was read off its stack - #82's fourth question was
    // that the note said "N frames of <stack>" but never when. Part of the
    // note, not decoration: this is the date a report will cite.
    note += "; computed " + std::string(whenTs);
    // §10.2, the restore's one comparison: the recipe recomputes from whatever
    // the disk holds today (existing semantics, unchanged) - but if the input
    // tuples no longer match the record the session carried, this is a
    // DIFFERENT picture under the same name, and it says so instead of
    // silently standing in for the one the report cited.
    const bool genChanged = expect && expect->hasGen &&
        (expect->srcDigest != srcDig || expect->srcCount != srcDigN);
    if (genChanged)
        note += "; recomputed from newer files (source changed since " +
                (expect->when.empty() ? std::string("it was saved") : expect->when) + ")";

    if (into) {
        // Recompute (§10.1): the user's one move, into the SAME doc - uid,
        // batch, compare seats and the user's display range stay; the pixels,
        // the provenance and the generation record move. The source is private
        // by construction (path empty, outside the §6.2 registry), so writing
        // it in place cannot reach any other doc.
        FrameSource& S = *into->src;
        projFrameFence(&S);              // replaced in place (#283)
        S.w = W; S.h = H; S.ch = C;
        S.dtype = "f32";
        S.data = std::move(folded);
        into->cfa = refCfa; into->cfaPattern = refCfaPat; into->cfaColorize = refColorize;
        computeMinMax(*into);
        into->syncMirrors();
        into->name = rName;
        into->note = note;
        into->avgOfPath = firstPath;
        into->avgOfMember = firstMember;
        into->avgFold = fold;
        into->avgSeqId = seqId;
        into->avgStackRev = srcRev;
        into->avgSrcDigest = srcDig;
        into->avgSrcCount = srcDigN;
        into->avgWhen = whenTs;
        into->avgStale = false;          // the record IS the current key again
        into->avgGenChanged = false;
        into->dataRev++;                 // hist/proj/ROI/diff keys unlatch
        forgetImage(into);
        into->texDirty = true;
        fprintf(stderr, "frame %s: %s - recomputed, %d of %d frame(s), %dx%d %dch\n",
                noun, srcName.c_str(), n, N, W, H, C);
        toast("frame " + std::string(noun) + " of \"" + srcName +
              "\": recomputed over " + ofN + " frame(s)");
        if (st.nonFinite)
            toast("frame " + std::string(noun) + " of \"" + srcName + "\": NaN present - " +
                  std::to_string((unsigned long long)st.nonFinite) +
                  " non-finite sample(s) excluded per pixel; " + (sumF ? "sum" : "mean") +
                  " over " + ofN + " frame(s)", true);
        return true;
    }

    auto out = std::make_unique<ImageDoc>();
    FrameSource& S = *out->src;
    S.w = W; S.h = H; S.ch = C;
    // NOT the source dtype. The mean of N integers is not an integer, and
    // labelling fractional DN "u16" would misdescribe every number printed off
    // this frame. Same call montageROI makes when its values stop being DN.
    S.dtype = "f32";
    S.data = std::move(folded);
    // The mean is PER PIXEL: nothing moves, nothing resamples, every pixel keeps
    // its coordinate and therefore its Bayer phase. So a Bayer stack's mean IS
    // still Bayer and the declaration travels verbatim - per-plane statistics on
    // the result are the per-plane statistics of the stack, which is the whole
    // reason a mosaic must never be silently dropped here.
    out->cfa = refCfa; out->cfaPattern = refCfaPat; out->cfaColorize = refColorize;
    out->displayLut = refLut;
    out->syncMirrors();
    out->batchId = refBatch;
    out->name = rName;
    out->note = note;
    out->avgOfPath = firstPath;
    out->avgOfMember = firstMember;
    out->avgFold = fold;             // the recipe must round-trip its QUANTITY
    out->avgSeqId = seqId;           // the §10.1 key this doc will be judged by
    out->avgStackRev = srcRev;
    out->avgSrcDigest = srcDig;      // ...and the §10.2 record a session carries
    out->avgSrcCount = srcDigN;
    out->avgWhen = whenTs;
    out->avgGenChanged = genChanged;
    out->texDirty = true;
    fprintf(stderr, "frame %s: %s - %d of %d frame(s), %dx%d %dch, cfa=%d, "
                    "%llu excluded, %llu unknown\n", noun, srcName.c_str(), n, N, W, H,
            C, refCfa, (unsigned long long)st.nonFinite, (unsigned long long)st.unknown);
    addImage(std::move(out));
    // addImage runs defaultRange, which is right for a file just opened and
    // wrong here. Averaging suppresses exactly the spread an auto-range keys
    // off, so the mean would come back stretched to full contrast over its own
    // residue and look nothing like the frames it summarises. It inherits the
    // source's display range instead, and is directly comparable with them.
    ImageDoc* made = app.images.back().get();
    // The sum is the mean's picture at n times the scale, so it inherits the
    // same range times the frames it folded - comparable with its sources the
    // way the mean is, instead of clipping solid white against theirs.
    const float rangeScale = sumF ? (float)std::max(n, 1) : 1.0f;
    made->black = refBlack * rangeScale; made->white = refWhite * rangeScale;
    if (n < N)
        toast("frame " + std::string(noun) + ": " + std::to_string(n) + " of " +
              std::to_string(N) + " frames are loaded - the result says so", true);
    else
        toast("frame " + std::string(noun) + " of \"" + srcName + "\": " +
              std::to_string(n) + " frames");
    // §3.2 (判断record 3): NaN 混入時は Warning. The note above is where the
    // count lives permanently; this is what makes it SEEN at reduction time -
    // exclusion count and valid frame count together, the same declaration the
    // frame average has always written, now impossible to not notice. Fired
    // last, so it is the toast left standing (both land in the Messages log).
    if (st.nonFinite)
        toast("frame " + std::string(noun) + " of \"" + srcName + "\": NaN present - " +
              std::to_string((unsigned long long)st.nonFinite) +
              " non-finite sample(s) excluded per pixel; " + (sumF ? "sum" : "mean") +
              " over " + ofN + " frame(s)", true);
    // The generation statement outranks everything above: a restored picture
    // that is NOT the one the session saved must be the toast left standing
    // (both land in the Messages log). The note carries it permanently.
    if (genChanged)
        toast("frame " + std::string(noun) + " of \"" + srcName +
              "\": recomputed from newer files - the source changed since " +
              (expect->when.empty() ? std::string("it was saved") : expect->when), true);
    return true;
}

// Everything settled: no local loader running, no decoded frame waiting to be
// integrated, no queued open and no remote fetch outstanding anywhere. This is
// the same predicate every selftest's drain loop waits on, and it is the gate a
// parked frame average fires behind - a stack that is still filling has a
// different mean every second, and taking one mid-flight would silently answer
// a question about however many frames happened to have landed.
static bool loadingSettled() {
    return !app.seqRunning && !seqReadyPending() && app.seqQueue.empty() &&
           app.seqRestore.empty() && app.rbOpenQueue.empty() && app.rfPending <= 0;
}

// The ONE door every menu item goes through, so that all of them mean the same
// thing. If everything has landed, the mean is taken now; if anything is still
// arriving, the request waits. That distinction is not about WHERE it was asked
// from - a stack half-open in the Files panel is as unfinished as one Browse has
// only just started fetching, and averaging either of them early would answer a
// question about "however many frames had arrived by the time you clicked".
// n of N therefore appears only when the load really did stop short (the memory
// budget did), which is a fact about the stack rather than about timing.
static void requestStackAverage(int seqId, int fold) {
    if (!seqId) return;
    if (!loadingSettled()) {
        app.pendingAvg.push_back({ seqId, fold, false, 0, 0, {} });
        const App::SeqInfo* si = seqInfo(seqId);
        toast("frame " + std::string(fold == FOLD_SUM ? "sum" : "average") + ": \"" +
              (si ? si->name : std::string("stack")) + "\" will be " +
              (fold == FOLD_SUM ? "summed" : "averaged") + " once its frames are here");
        return;
    }
    std::string err;
    if (!stackReduceFrame(seqId, fold, err)) toast(err, true);
}

// The parked "Open as frame average" / "Open frame sum" requests, from Browse
// and from a session - each carrying its fold, because a parked sum that fired
// as a mean would be the quiet 1/n error the recipe key exists to prevent.
static void pumpStackAverages() {
    if (app.pendingAvg.empty() && app.avgRestore.empty()) return;
    if (!loadingSettled()) return;
    // A session's recipes name their stack by (path, member); resolve them the
    // moment everything is open, exactly as resolvePendingSeries does with
    // members. An empty member is a session written before that key: it matches
    // any member, i.e. resolves exactly as it did then.
    for (const auto& p : app.avgRestore) {
        int found = 0;
        for (const auto& d : app.images)
            if (d->seqId != 0 && d->src->path == p.path &&
                (p.member.empty() || d->src->member == p.member)) { found = d->seqId; break; }
        // the generation record rides to the reduction: the recompute is
        // where the fresh tuples exist to compare against it (§10.2)
        if (found) app.pendingAvg.push_back({ found, p.fold, p.hasGen,
                                              p.srcCount, p.srcDigest, p.when });
        else fprintf(stderr, "session: a frame %s named \"%s\", which is not "
                             "open - not recomputed\n",
                     p.fold == FOLD_SUM ? "sum" : "average", p.path.c_str());
    }
    app.avgRestore.clear();
    std::vector<App::PendingAvg> todo;
    todo.swap(app.pendingAvg);
    for (const auto& id : todo) {
        if (!seqInfo(id.seqId)) continue;        // closed while it was waiting
        std::string err;
        if (!stackReduceFrame(id.seqId, id.fold, err, id.hasGen ? &id : nullptr))
            toast(err, true);
    }
}

// Recompute (§10.1): the user's one move against a stale reduced frame - and
// only the user's. Resolves the source stack by the live seqId first, then by
// the recipe path (a stack reopened after a session has a new id), and folds
// into the SAME doc through the same accumulator every reduction uses.
static bool recomputeStackAverage(ImageDoc* m, std::string& err) {
    if (!m || m->avgOfPath.empty()) { err = "not a computed frame"; return false; }
    int seq = 0;
    if (m->avgSeqId && seqInfo(m->avgSeqId)) seq = m->avgSeqId;
    else
        for (const auto& d : app.images)
            if (d->seqId != 0 && d->src->path == m->avgOfPath &&
                d->src->member == m->avgOfMember) { seq = d->seqId; break; }
    if (!seq) {
        err = "the stack this frame was computed from is not open";
        return false;
    }
    return stackReduceFrame(seq, m->avgFold, err, nullptr, m);
}

// least squares y = a*x + b; returns false with fewer than 2 distinct points
static bool linFit(const std::vector<double>& xs, const std::vector<double>& ys,
                   double& a, double& b, double& r2) {
    size_t n = xs.size();
    if (n < 2) return false;
    double sx = 0, sy = 0, sxx = 0, sxy = 0, syy = 0;
    for (size_t i = 0; i < n; i++) {
        sx += xs[i]; sy += ys[i];
        sxx += xs[i] * xs[i]; sxy += xs[i] * ys[i]; syy += ys[i] * ys[i];
    }
    double d = n * sxx - sx * sx;
    if (fabs(d) < 1e-12) return false;
    a = (n * sxy - sx * sy) / d;
    b = (sy - a * sx) / n;
    double sst = syy - sy * sy / n;
    double ssr = 0;
    for (size_t i = 0; i < n; i++) {
        double e = ys[i] - (a * xs[i] + b);
        ssr += e * e;
    }
    r2 = sst > 1e-12 ? 1.0 - ssr / sst : 1.0;
    return true;
}

// least squares y = a*x + b with per-point weights; r2 is the weighted R^2.
// A sibling of linFit, not a change to it. Born in the Temporal panel's
// interim frame-linearity section and moved here with the analysis (§3.3
// migration): the series fit's rev4-style method is this function, weights
// w_i = 1/y_i^2.
static bool linFitWeighted(const std::vector<double>& xs, const std::vector<double>& ys,
                           const std::vector<double>& ws, double& a, double& b, double& r2) {
    size_t n = xs.size();
    if (n < 2) return false;
    double sw = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (size_t i = 0; i < n; i++) {
        sw += ws[i]; sx += ws[i] * xs[i]; sy += ws[i] * ys[i];
        sxx += ws[i] * xs[i] * xs[i]; sxy += ws[i] * xs[i] * ys[i];
    }
    if (!(sw > 0)) return false;
    double d = sw * sxx - sx * sx;
    // relative degeneracy test: 1/y^2 weights make the ABSOLUTE determinant
    // tiny on perfectly good data
    if (fabs(d) <= 1e-12 * std::max(sw * sxx, sx * sx)) return false;
    a = (sw * sxy - sx * sy) / d;
    b = (sy - a * sx) / sw;
    double ym = sy / sw, sst = 0, ssr = 0;
    for (size_t i = 0; i < n; i++) {
        double e = ys[i] - (a * xs[i] + b);
        ssr += ws[i] * e * e;
        sst += ws[i] * (ys[i] - ym) * (ys[i] - ym);
    }
    r2 = sst > 1e-12 ? 1.0 - ssr / sst : 1.0;
    return true;
}

static const char* LIN_PLANES[4] = { "R", "Gr", "Gb", "B" };
static const ImU32 LIN_COLS[4] = {
    IM_COL32(255, 92, 92, 255), IM_COL32(79, 221, 107, 255),
    IM_COL32(90, 200, 190, 255), IM_COL32(96, 156, 255, 255),
};

// Everything the panel shows, recomputed only when Compute is pressed: this is
// a measurement action over potentially hundreds of frames, not a per-frame UI.
//
// ONE SERIES, not "every open stack". The old walk over app.seqs meant two
// sweeps open at the same time were silently fitted as one curve, and the
// parameter values had nowhere to live but the stacks themselves. The rows are
// the series' members, in the series' order; include and value come straight
// off Series::Member, so a table row IS members[i] and there is nothing to
// carry across a recompute.
static void linRecompute(int seriesId) {
    App::LinState& L = app.lin;
    L.seriesId = seriesId;
    // the ROI is shared with everything else: the selected rect, or whole frame
    int rx = 0, ry = 0, rw = 0, rh = 0;
    L.roiUsed = false;
    if (App::Ann* a = findAnn(app.selectedAnn))
        if (a->type == 0) { rx = a->x; ry = a->y; rw = a->w; rh = a->h; L.roiUsed = true; }
    L.rows.clear();
    L.refusal.clear();
    L.nZero = 0;
    for (int p = 0; p < 4; p++) {
        L.winPlaneLo[p] = L.winPlaneHi[p] = 0;
        L.nFit[p] = 0;
        L.planeFit[p] = false;
    }
    App::Series* S = seriesById(seriesId);
    if (!S) {
        L.fitValid = false;
        L.nPl = 1; L.nPts = 0;
        L.computedRev = ++L.rev;
        return;
    }
    for (const auto& m : S->members) {
        App::LinState::Row r;
        StackStats st;
        if (m.seqId != 0) {             // a stack member: §3.2's mean statistics
            App::SeqInfo* si = seqInfo(m.seqId);
            if (!si) continue;          // seriesAudit says this cannot happen
            r.seqId = m.seqId;
            r.name = si->name;
            r.fold = m.fold;
            st = computeStackStats(m.seqId, rx, ry, rw, rh);
            r.hasSigma = st.valid && st.frames >= 2;
        } else {                        // a frame member IS its own point (§3.3)
            ImageDoc* fd = frameMemberDoc(m.frameUid);
            if (!fd) continue;          // seriesAudit says this cannot happen
            r.uid = m.frameUid;
            r.isFrame = true;
            r.name = fd->name;
            st = computeFrameStats(fd, rx, ry, rw, rh);
        }
        r.level = m.value;
        r.include = m.include;
        r.valid = st.valid;
        r.err = st.err;
        r.frames = st.frames;
        r.nPl = st.nPl;
        r.nonFinite = st.nonFinite;
        for (int p = 0; p < 4; p++) { r.mean[p] = st.mean[p]; r.sigmaT[p] = st.sigmaT[p]; }
        L.rows.push_back(std::move(r));
    }
    // fits, per plane, over rows that have both a value and a measurement
    L.fitValid = false;
    L.nPl = 1;
    for (const auto& r : L.rows) if (r.valid) L.nPl = std::max(L.nPl, r.nPl);
    int fitted = 0;
    // §3.3: the fit takes MEAN statistics only. A sum-standing member is
    // refused BEFORE anything fits - a sum is n x the mean's scale, so with
    // differing n the points are different quantities point to point - and it
    // is refused OUT LOUD, never quietly read as the mean it was not declared
    // to be. The rows above are still measured: mean statistics are honest
    // for both folds, it is only the fit's axis they must not share.
    for (const auto& r : L.rows) {
        if (r.isFrame || r.fold != FOLD_SUM) continue;
        if (!r.include || !std::isfinite(r.level)) continue;
        L.refusal = "fit refused: \"" + r.name + "\" stands as sum - a sum is n x the "
                    "mean's scale, so with differing n the points are different "
                    "quantities. Set it to mean (or exclude it) to fit.";
        break;
    }
    // No unit, no fit - and no fit for a kind these equations do not describe.
    // The per-member MEANS above are DN either way and stay on screen; a
    // sensitivity is DN per SOMETHING measured by a KNOWN law, and inventing
    // either is exactly the assumption the series layer exists to stop.
    if (S->unit[0] == '\0' || !seriesFitKind(*S) || !L.refusal.empty()) {
        L.nPts = 0;
        L.computedRev = ++L.rev;
        return;
    }
    for (int p = 0; p < L.nPl; p++) {
        // candidates: the fit's own inclusion rule; the response is the mean
        int nCand = 0;
        double ymax = -DBL_MAX;
        for (const auto& r : L.rows) {
            if (!r.include || !r.valid || !std::isfinite(r.level)) continue;
            nCand++;
            ymax = std::max(ymax, r.mean[p]);
        }
        L.nPts = nCand;
        // The fit WINDOW (§3.3 migration of the interim frame-linearity):
        // none / auto = 5..95% of THIS plane's max member mean / manual [DN].
        // The applied bounds are recorded per plane so the screen and the
        // export state what was DONE, never only what was set.
        double wlo = -DBL_MAX, whi = DBL_MAX;
        if (L.winMode == 1 && ymax > -DBL_MAX) {
            wlo = 0.05 * ymax;
            whi = 0.95 * ymax;
        } else if (L.winMode == 2) {
            wlo = std::min(L.winLo, L.winHi);
            whi = std::max(L.winLo, L.winHi);
        }
        L.winPlaneLo[p] = L.winMode ? wlo : 0;
        L.winPlaneHi[p] = L.winMode ? whi : 0;
        std::vector<double> lx, ly, lw, pm, pv;
        for (const auto& r : L.rows) {
            if (!r.include || !r.valid || !std::isfinite(r.level)) continue;
            if (L.winMode && (r.mean[p] < wlo || r.mean[p] > whi)) continue;
            // rev4-style weights are 1/y^2: a point at |mean| ~ 0 has no
            // weight to give and is dropped, COUNTED (the interim tool's rule)
            if (L.fitMethod == 1 && fabs(r.mean[p]) < 1e-12) { L.nZero++; continue; }
            lx.push_back(r.level);
            ly.push_back(r.mean[p]);
            lw.push_back(L.fitMethod == 1 ? 1.0 / (r.mean[p] * r.mean[p]) : 1.0);
            // PTC wants sigma_t^2 vs mean - only rows that HAVE a sigma_t
            // (stack members with >= 2 frames; a frame member carries none)
            if (r.hasSigma) {
                pm.push_back(r.mean[p]);
                pv.push_back(r.sigmaT[p] * r.sigmaT[p]);
            }
        }
        L.nFit[p] = (int)lx.size();
        // A WINDOWED fit needs 3 points - 2 fit any line exactly and would
        // report a flawless LE for arbitrarily bent data (the interim tool's
        // rule, migrated). Windowless keeps the panel's historic 2, so no
        // existing series measures differently.
        if (L.winMode != 0 && L.nFit[p] < 3) continue;
        bool fitOk = L.fitMethod == 1
                         ? linFitWeighted(lx, ly, lw, L.slope[p], L.offs[p], L.r2[p])
                         : linFit(lx, ly, L.slope[p], L.offs[p], L.r2[p]);
        if (!fitOk) continue;
        fitted++;
        L.planeFit[p] = true;
        // linearity error: worst deviation from the fit, relative to the fit,
        // over the points the fit USED (out-of-window points stay on the
        // chart, dimmed - they are not this number's business)
        double worst = 0;
        for (size_t i = 0; i < lx.size(); i++) {
            double fit = L.slope[p] * lx[i] + L.offs[p];
            if (fabs(fit) > 1e-9)
                worst = std::max(worst, fabs((ly[i] - fit) / fit) * 100.0);
        }
        L.leMax[p] = worst;
        // photon transfer: sigma_t^2 vs mean; the slope is the system gain K
        double kr2;
        if (!linFit(pm, pv, L.ptcK[p], L.ptcRead2[p], kr2)) { L.ptcK[p] = 0; L.ptcRead2[p] = 0; }
        // Read noise is the noise left at ZERO SIGNAL, and zero signal sits at
        // the black level - not at mean = 0 DN. Extrapolating the PTC to 0 DN
        // lands K*offset below that, which for any sensor with an offset is a
        // large negative number and reads out as "0".
        //
        // Even corrected, the extrapolation is a difference of two large numbers
        // (verified: injecting 3.0 DN of read noise comes back as 0-3.4 DN when
        // the lowest level is already 80 DN above black). So it is only reported
        // as a measurement when there is a DARK stack to measure it in; from a
        // lit-only series it is marked as an extrapolation.
        L.readDN[p] = sqrt(std::max(0.0, L.ptcRead2[p] + L.ptcK[p] * L.offs[p]));
        L.readFromDark = false;
        for (const auto& r : L.rows) {
            if (!r.include || !r.valid || !std::isfinite(r.level)) continue;
            if (fabs(r.level) > 1e-9) continue;             // not a dark member
            // read noise is MEASURED only where there is a sigma_t to measure:
            // a dark FRAME member anchors the black level (its mean is real)
            // but has no time axis, so the read noise stays an extrapolation
            if (!r.hasSigma) continue;
            L.readDN[p] = r.sigmaT[p];                      // measured, not fitted
            L.readFromDark = true;
            break;
        }
    }
    L.fitValid = fitted > 0;
    L.computedRev = ++L.rev;
}

// The SNR curve: the rows linRecompute already measured, presented against the
// noise they carry (docs/features/analysis/stats-taxonomy.md gap #2 - no new measurement, a new
// presentation of the fit's own rows). One point per lit member per CFA plane,
// planes never mixed. x = dark-corrected mean signal [DN], y = x / sigma_t,
// dimensionless. The dark convention is linRecompute's own: a level-0 member is
// a MEASUREMENT and wins (the same rule that decides readFromDark); without one
// the FITTED offset is subtracted and *fromDark tells the caller to say
// "extrapolated". Inclusion is the fit's rule verbatim (include && valid &&
// finite level) - not re-derived - so a point excluded from the fit is excluded
// here by the same test. The dark row itself is no point: zero signal has no
// ratio, and the log axis could not place it anyway. *belowDark counts lit rows
// whose corrected mean came out <= 0 (or whose sigma_t was 0) - they are
// dropped, and the caller must SAY so, not hide them. *noSigma counts lit
// FRAME members (§3.3): no time axis, no sigma_t, no ratio - a different
// reason from belowDark, and the caller states it as its own sentence.
struct LinSnrPt { int seqId; int plane; double x, snr; };
static void linSnrPoints(const App::LinState& L, std::vector<LinSnrPt>& out,
                         bool* fromDark, int* belowDark, int* noSigma = nullptr) {
    out.clear();
    if (noSigma) *noSigma = 0;
    const App::LinState::Row* darkRow = nullptr;
    for (const auto& r : L.rows) {
        if (!r.include || !r.valid || !std::isfinite(r.level)) continue;
        if (fabs(r.level) <= 1e-9) { darkRow = &r; break; }   // linRecompute's dark rule
    }
    if (fromDark) *fromDark = darkRow != nullptr;
    if (belowDark) *belowDark = 0;
    for (const auto& r : L.rows) {
        if (!r.include || !r.valid || !std::isfinite(r.level)) continue;
        if (&r == darkRow) continue;
        // a frame member carries no sigma_t (§3.3), so it has no SNR point -
        // COUNTED, so the caller says "N member(s) without sigma_t" instead
        // of a curve that silently holds fewer points than the table
        if (!r.hasSigma) { if (noSigma) (*noSigma)++; continue; }
        for (int p = 0; p < r.nPl && p < 4; p++) {
            double dark = darkRow ? darkRow->mean[p] : L.offs[p];
            double x = r.mean[p] - dark;
            if (!(x > 0) || !(r.sigmaT[p] > 0)) { if (belowDark) (*belowDark)++; continue; }
            out.push_back({ r.seqId, p, x, x / r.sigmaT[p] });
        }
    }
}

// beginPlot for the SNR curve's LOG axes: x is always log10 (the levels span
// decades by design), y is log10 for the ratio view and stays linear for the dB
// view (a dB is already a log). Bounds arrive LINEAR (x > 0; y > 0 when yLog);
// the returned PlotRect lives in log10-x space, so callers map points with
// at(log10(x), yLog ? log10(y) : ydB). Ticks sit on the 1-2-5 sequence per
// decade with unlabeled minor lines at the remaining integers - log-paper, so
// a slope-1/2 reference line reads as one.
static PlotRect beginPlotLog(const char* xLabel, const char* yLabel,
                             double xlo, double xhi, double ylo, double yhi,
                             bool yLog, float height) {
    xlo = log10(std::max(xlo, 1e-12)); xhi = log10(std::max(xhi, 1e-12));
    if (yLog) { ylo = log10(std::max(ylo, 1e-12)); yhi = log10(std::max(yhi, 1e-12)); }
    // breathing room so the end points sit off the frame, and a span floor so a
    // single level still draws as a plot instead of a degenerate axis
    auto pad = [](double& lo, double& hi, double minSpan, double frac) {
        if (hi < lo) std::swap(lo, hi);
        if (hi - lo < minSpan) { double c = (lo + hi) * 0.5; lo = c - minSpan * 0.5; hi = c + minSpan * 0.5; }
        double span = hi - lo;
        lo -= span * frac; hi += span * frac;
    };
    pad(xlo, xhi, 0.3, 0.05);
    pad(ylo, yhi, yLog ? 0.3 : 1.0, 0.07);
    // 1-2-5 majors (labels + grid) and 3,4,6..9 minors (grid only), in log space
    auto logMajors = [](double lo, double hi, std::vector<double>& out) {
        bool dense = hi - lo <= 3.5;              // decades only once it gets busy
        static const double M[3] = { 1, 2, 5 };
        for (int e = (int)floor(lo) - 1; e <= (int)ceil(hi); e++)
            for (int i = 0; i < (dense ? 3 : 1); i++) {
                double v = e + log10(M[i]);
                if (v >= lo - 1e-9 && v <= hi + 1e-9) out.push_back(v);
            }
    };
    auto logMinors = [](double lo, double hi, std::vector<double>& out) {
        static const double M[6] = { 3, 4, 6, 7, 8, 9 };
        for (int e = (int)floor(lo) - 1; e <= (int)ceil(hi); e++)
            for (double m : M) {
                double v = e + log10(m);
                if (v >= lo - 1e-9 && v <= hi + 1e-9) out.push_back(v);
            }
    };
    std::vector<double> xMaj, xMin, yMaj, yMin;
    logMajors(xlo, xhi, xMaj); logMinors(xlo, xhi, xMin);
    double ystep = 1;
    if (yLog) { logMajors(ylo, yhi, yMaj); logMinors(ylo, yhi, yMin); }
    else {
        ystep = niceStep((float)((yhi - ylo) / 4.0));
        for (double v = ceil(ylo / ystep) * ystep; v <= yhi + 1e-9; v += ystep)
            yMaj.push_back(v);
    }
    PlotRect pr;
    pr.xmin = (float)xlo; pr.xmax = (float)xhi;
    pr.ymin = (float)ylo; pr.ymax = (float)yhi;

    const float s = app.uiScale;
    const float fh = ImGui::GetFontSize();
    char tb[48];
    float wy = 0.0f;                     // measure EVERY y label (see beginPlot)
    for (double v : yMaj) {
        fmtTick(tb, sizeof tb, yLog ? pow(10.0, v) : v, false);
        wy = std::max(wy, ImGui::CalcTextSize(tb).x);
    }
    const float marginL = wy + 9 * s;
    const float marginB = fh * 2 + 6 * s;
    const float marginT = fh + 4 * s;

    float wid = ImGui::GetContentRegionAvail().x;
    ImVec2 org = ImGui::GetCursorScreenPos();
    pr.p0 = ImVec2(org.x + marginL, org.y + marginT);
    pr.p1 = ImVec2(org.x + wid, org.y + marginT + height);
    if (pr.p1.x - pr.p0.x < 20 || height < 20) { ImGui::Dummy(ImVec2(wid, height)); return pr; }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 bg = IM_COL32(12, 14, 16, 255), grid = IM_COL32(46, 52, 58, 255),
          gridMin = IM_COL32(30, 34, 38, 255), txt = IM_COL32(150, 160, 170, 255),
          axis = IM_COL32(90, 100, 110, 255);
    dl->AddRectFilled(pr.p0, pr.p1, bg);
    for (double v : yMin) {              // minors under majors under labels
        float y = pr.at(pr.xmin, (float)v).y;
        dl->AddLine(ImVec2(pr.p0.x, y), ImVec2(pr.p1.x, y), gridMin);
    }
    for (double v : xMin) {
        float x = pr.at((float)v, pr.ymin).x;
        dl->AddLine(ImVec2(x, pr.p0.y), ImVec2(x, pr.p1.y), gridMin);
    }
    for (double v : yMaj) {
        float y = pr.at(pr.xmin, (float)v).y;
        dl->AddLine(ImVec2(pr.p0.x, y), ImVec2(pr.p1.x, y), grid);
        fmtTick(tb, sizeof tb, yLog ? pow(10.0, v) : v, false);
        ImVec2 ts = ImGui::CalcTextSize(tb);
        dl->AddText(ImVec2(pr.p0.x - 5 * s - ts.x, y - fh * 0.5f), txt, tb);
    }
    for (double v : xMaj) {
        float x = pr.at((float)v, pr.ymin).x;
        dl->AddLine(ImVec2(x, pr.p0.y), ImVec2(x, pr.p1.y), grid);
        fmtTick(tb, sizeof tb, pow(10.0, v), false);
        ImVec2 ts = ImGui::CalcTextSize(tb);
        dl->AddText(ImVec2(std::clamp(x - ts.x * 0.5f, pr.p0.x, pr.p1.x - ts.x),
                           pr.p1.y + 2 * s), txt, tb);
    }
    dl->AddRect(pr.p0, pr.p1, axis);
    dl->AddText(ImVec2(org.x, org.y), txt, yLabel ? yLabel : "y");
    {
        const char* xl = xLabel ? xLabel : "x";
        ImVec2 ts = ImGui::CalcTextSize(xl);
        dl->AddText(ImVec2((pr.p0.x + pr.p1.x - ts.x) * 0.5f, pr.p1.y + 2 * s + fh), txt, xl);
    }
    ImGui::Dummy(ImVec2(wid, height + marginT + marginB));
    pr.ok = true;
    return pr;
}

