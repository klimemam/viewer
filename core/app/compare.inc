// core/main.cpp から #include される断片。単独ではコンパイルしない。担当: ImageView/compare
// 先頭の cur() はモデル層の 1 行だが AB/compare 帯の先頭に居る。住所のまま移動(§1)。
static ImageDoc* cur() { return app.current >= 0 && app.current < (int)app.images.size() ? app.images[app.current].get() : nullptr; }

static void promotePreview(ImageDoc* d);   // fwd: preview -> registered open
// A video stack's frame holds pixels only while it is near the one on screen
// (#335); this gives it them. No-op for every other document. core/app/video_stack.inc.
static bool videoEnsure(ImageDoc* d);      // fwd
static bool isVideoFrame(const ImageDoc* d);   // fwd: a frame of such a stack

// Set by resolveB when follow-frame is on, both sides are stacks, and B has no
// frame carrying A's number - B is then the LAST latched frame, which is not
// A's partner any more. The A/B surfaces render it with the [stale] vocabulary
// they already have; silently returning a mismatched pair is the part that had
// to go. (docs/terminology.md: stack-to-stack comparison holds the frame
// NUMBER, and abDocLabel names the STACK, so nothing on screen said otherwise.)
static bool g_abFollowDiverged = false;

// ONE follow-frame rule for every letter past A. The pin (a member uid) names
// the STACK; when both sides are stacks, follow answers the sibling carrying
// A's frame number. A single-image side (a dark frame, a golden sample) has no
// frame axis and stays put; so does a pin into A's OWN stack - that is how one
// frame is compared against another of the same capture. A stack with no frame
// at A's number hands back the pinned frame with `diverged` set: the caller
// must SAY it (the [stale] vocabulary), never show it as a matched pair.
// `a` is the A side the follow is FOR. The screen passes cur(); an export
// passes the frame it is about to write (viewSidesFor, #304), because "B's
// frame k" is a question about frame k, not about whatever is on screen.
static ImageDoc* followFrame(ImageDoc* d, const ImageDoc* a, bool& diverged) {
    diverged = false;
    if (!d || !a || !app.compareFollowFrame) return d;
    if (d->seqId == 0 || a->seqId == 0 || d->seqId == a->seqId ||
        d->seqIndex == a->seqIndex)
        return d;
    for (const auto& q : app.images)
        if (q->seqId == d->seqId && q->seqIndex == a->seqIndex) return q.get();
    // The stack is shorter, or its remote frames have not arrived. Falling
    // through SILENTLY here is what used to hand the difference image, the
    // statistics and the wipe a pair that was no longer a pair.
    diverged = true;
    return d;
}

// The B side of an A/B compare, or null when compare is off / B is gone.
//
// B RESOLVING TO THE SAME DOCUMENT AS A IS NOT A SPECIAL CASE. This used to
// answer null there ("paused"), and every surface downstream - the histogram,
// the projection and temporal panels, the Inspector's B column, the canvas -
// then rendered as if there were no comparison at all. The kindness was
// counterproductive (user report, 2026-08-04: 「A/B比較で，A=Bの時，ヒストグラム
// の表示を切り替えているけど，このケアはかえってみずらい．比較の際に同じもの
// を選んだ時に，同じことを確認できる方がよいので，こういうの全般不要です」):
// putting the same document on both sides is something people do ON PURPOSE,
// to confirm the two sides agree, and a panel that hides B at that moment makes
// the confirmation impossible - "B is identical to A" and "B is not being
// drawn" look the same. So B is B, and two coinciding sides are DRAWN
// coinciding: two curves in their own slotInk, two rows, two labels.
//
// resolveBAt answers for an A side that need not be on screen (#304) and
// records nothing; resolveB is the screen's answer, i.e. resolveBAt(cur()),
// and is the one that writes g_abFollowDiverged - the [stale] marks describe
// the screen, so a video export resolving frame 7 must not repaint them.
static ImageDoc* resolveBAt(const ImageDoc* a, bool& diverged) {
    diverged = false;
    if (app.compareBUid) {
        ImageDoc* b = nullptr;
        for (const auto& d : app.images)
            if (d->uid == app.compareBUid) { b = d.get(); break; }
        if (!b) {
            // B was closed (or replaced without handing its seat on). The name
            // goes too: the fallback below exists for a session's B, which has
            // no uid yet, and left armed here it re-latched B onto the FIRST
            // doc of that name - in a capture series that is a frame of another
            // stack, A's own included, and the union then spanned A with itself
            // until the files were reopened (#321 §6 suspect 4).
            app.compareBUid = 0; app.compareB.clear(); app.compareBSeq = -1;
            return nullptr;
        }
        return followFrame(b, a, diverged);
    }
    if (app.compareB.empty()) return nullptr;
    // session fallback: match the saved name (and frame, for a stack), then latch
    // the uid so navigation cannot re-point B at a different frame
    for (const auto& d : app.images) {
        if (d->name != app.compareB) continue;
        if (app.compareBSeq >= 0 && d->seqId != 0 && d->seqIndex != app.compareBSeq) continue;
        app.compareBUid = d->uid;
        return d.get();
    }
    return nullptr;
}
// A doc replaced IN PLACE (a new uid in the same slot: restore full frame, a
// raw reinterpret) keeps the compare seats it held - B, the remembered B, a
// slot - instead of losing them to the uid change.
static void carryCompareSeats(uint64_t oldUid, uint64_t newUid) {
    if (!oldUid || oldUid == newUid) return;
    if (app.compareBUid == oldUid) app.compareBUid = newUid;
    if (app.lastCompareBUid == oldUid) app.lastCompareBUid = newUid;
    for (uint64_t& u : app.cmpExtra) if (u == oldUid) u = newUid;
}
static ImageDoc* resolveB() {
    bool div = false;
    ImageDoc* b = resolveBAt(cur(), div);
    g_abFollowDiverged = div;
    return b;
}
static ImageDoc* cmpB() { return app.compareMode == App::CmpOff ? nullptr : resolveB(); }

// CAN the difference view compose a difference at all? A difference needs two
// images of one shape, and at a mismatch drawCanvas falls through to drawing A -
// with whatever is painted on it - plus the amber "difference needs A and B to
// be the same size".
//
// ONE SPELLING, because there were two and they disagreed: drawCanvas's
// `diffMode` carried these four terms while histHlBadgeSaid tested the mode
// alone, so at a mismatch the canvas drew A magenta and the badge said the
// highlight was "not shown in difference view" (板 275 DEFECT(2)).
//
// WHAT THIS IS NOT: it is not "what the canvas drew". Hold-B and blink draw B
// in difference mode, and this predicate cannot see that. Only the stamps can
// (histHlShownPanes), and they are what every surface reads to find out what is
// on the screen. This answers the narrower question the CANVAS asks when it
// picks a branch, and supplies the WORDS for "the difference view is what is on
// screen instead of the paint".
static bool cmpDiffComposes() {
    if (app.compareMode != App::CmpDiff) return false;
    const ImageDoc* a = cur();
    const ImageDoc* b = cmpB();
    return a && b && a->w == b->w && a->h == b->h;
}

// fwd: A and B are named by their STACK wherever the two are set against each
// other - two stacks of a series hold identically named frames
static std::string abDocLabel(const ImageDoc* d);
// fwd: the extra compare slots (defined with compareExtras below)
static std::string slotOf(const ImageDoc* d);
static void removeCompareSlot(const ImageDoc* d);
static void toast(const std::string& msg, bool err);

// remember B as an identity, not as a name
static void setCompareB(const ImageDoc* d) {
    // making a preview the B side IS using it: promote before it can vanish
    if (d && d->preview) promotePreview(const_cast<ImageDoc*>(d));
    // One image, one letter: choosing a lettered image as B is a PROMOTION -
    // the slot is released, or the same pixels would hold two panes and two
    // table rows. (The default-B paths in ensureCompareB never reach here for
    // a lettered image; an explicit choice outranks the letter.)
    if (d) {
        std::string held = slotOf(d);
        if (!held.empty()) {
            removeCompareSlot(d);
            toast("slot " + held + " -> B  (" + abDocLabel(d) + ")", false);
        }
    }
    // Remember the last B that was CHOSEN, and keep remembering it after
    // compare is switched off. Turning compare back on should return to the
    // pair you were working with, not to whatever happens to be adjacent.
    if (d) app.lastCompareBUid = d->uid;
    app.compareBUid = d ? d->uid : 0;
    app.compareB = d ? d->name : std::string();
    app.compareBSeq = d && d->seqId != 0 ? d->seqIndex : -1;
}

// The uid holding the B SEAT: the live pin, or the remembered one after an
// exit path cleared it (A9: compare off and on returns to the same B). The
// Files letters are seat assignments, so they key on this - never on cmpB(),
// which answers null while compare is off, and a letter that vanishes there
// reads as the assignment being lost.
static uint64_t bSeatUid() {
    return app.compareBUid ? app.compareBUid : app.lastCompareBUid;
}

// The B side FOR THE STATISTICS PANELS: the compare partner, but only when it
// has pixels to measure - a remote preview placeholder has none.
static ImageDoc* abStatsB() {
    ImageDoc* b = cmpB();
    if (!b || b->w < 1 || b->h < 1 || b->px().empty()) return nullptr;
    return b;
}

// Side by side, or overlaid? One answer for the Histogram and Projection
// panels (App::abStatsLayout) - and the ROI table's layout follows it too.
//
// Auto mirrors the IMAGE, and the ruling on #60 (2026-08-14) is that it keeps
// doing so at any N rather than splitting by panel kind: CmpSplit TILES A, B
// and every armed slot, so the plots tile the same way and there are as many
// panes as there are tiles; wipe / blink / difference collapse to ONE image
// area, so the plots overlay onto one axis. What made the histogram stop at
// two was never this function - it was the panels' side-by-side path having
// exactly two halves nailed into it.
static bool abSideBySide() {
    if (app.abStatsLayout == App::AbOverlay) return false;
    if (app.abStatsLayout == App::AbSide) return true;
    return app.compareMode == App::CmpSplit;
}
// ...except Temporal, which since #320 answers from its own setting
// (App::temporalLayout, overlay by default) and never from the one above.
static bool temporalSideBySide() {
    return app.temporalLayout == App::TlSide;
}

// WHICH side the blink is showing this instant, as a side index: 0 = A,
// 1 = B, 2 + i = the slot at cmpExtra[i]. -1 when nothing is blinking.
//
// `app.flipShowB` is the STATE and stays where it is - the canvas owns it, and
// the timer that flips it. This is the question a READER asks of it, given a
// name once so that a panel following the blink cannot answer it slightly
// differently: the ROI table prints the numbers of whichever frame the canvas
// is painting (the ruling on #76), and the two disagreeing for even one frame
// is a table labelled with the wrong letter.
//
// It also gives N-blink one line to land in. `flipShowB` is a two-image
// spelling - a bool cannot name C - so when the cycle generalises
// (docs/features/compare/compare-n.md 12, "巡回順は A -> B -> C -> ...") the position is computed
// HERE, and every reader follows it without being touched.
static int blinkSideIndex() {
    if (app.compareMode != App::CmpFlip) return -1;
    return app.flipShowB ? 1 : 0;
}

// ...and which side an OVERLAID plot has to make stand out, as the same side
// index. The other half of the 2026-08-14 ruling on #60: collapsed modes put
// every curve on one axis, and "whatever the image is showing right now must
// be the lead on the numeric side too" is then not said by the layout - it has
// to be said by the drawing. Weight says it (a heavier stroke), because hue is
// already spent naming the letter and cannot be borrowed.
//
// This is the chart-side twin of the ROI table following the blink (#76): the
// table shows ONE side because rows cannot be superimposed, the chart shows
// ALL of them because curves can - and both point at the same letter.
//
// -1 = nothing to emphasise, and wipe and difference are that case on purpose:
// they put both sides on screen at the same instant, so no side is "the one
// you are looking at" and inventing a lead there would be a claim the image
// does not make.
static int abEmphSide() { return blinkSideIndex(); }

// The stroke a curve takes on a SHARED axis, and the one the emphasised side
// takes. Twice over is the smallest ratio that survives a dense histogram and
// the profile decimation: at 1.4 vs 1.8 px the difference reads as antialiasing.
static float abCurveW(float base, bool emph) { return emph ? base * 2.2f : base; }

// Can A's and B's profiles be drawn on ONE axis? Only when both sampled the
// same range - same origin and same length. Anything else would have to be
// stretched to line up, and stretching invents a correspondence between two
// captures that nothing in the data supports. False means: side by side, and
// say why (docs/features/compare/ab-stats-plan.md 5).
static bool abProjOverlayable(const App::ProjState& A, const App::ProjState& B) {
    return A.rx == B.rx && A.rw == B.rw && A.ry == B.ry && A.rh == B.rh;
}

// --no-ab-throttle: developer flag, so the cost the throttle removes can be
// measured on the same binary instead of quoted from an older one.
static bool g_abNoThrottle = false;
// True while frames are being stepped continuously. The B slots skip their
// recompute then; whoever draws B must say "stale" (docs/features/compare/ab-stats-plan.md 1).
// Is a frame still owed for the A/B step throttle at time t? Up to the deadline
// the throttle holds B's statistics; a frame AFTER it is the one that refreshes
// them. A frame drawn just before the deadline still finds the throttle on, so
// without the tail the refresh waited for the next mouse move - the Histogram's
// B side stayed on the frame before the union, and "union did nothing" was what
// the panel said (#321 §6 suspect 5).
static constexpr double AB_STEP_TAIL = 0.05;
static bool abStepRefreshOwed(double t) { return t < app.abStepBusyUntil + AB_STEP_TAIL; }
static bool abStepBusy() {
    return !g_abNoThrottle && app.abStepBusyUntil > nowSec();
}

// Slot 1 of every statistics cache belongs to the B side and is filled only
// while a B exists. Called once per frame BEFORE the panels draw: the first
// frame after compare goes off clears it, and every frame after that does
// nothing at all - so compare-off costs exactly what it did before A/B stats.
static void abStatsFrame() {
    if (cmpB()) { app.abSlot1Live = true; return; }
    if (!app.abSlot1Live) return;
    app.hist[1] = App::HistState{};
    app.proj[1] = App::ProjState{};
    app.temporal[1] = App::TemporalState{};
    app.abSlot1Live = false;
}

// Put a line in the Messages panel WITHOUT showing a toast. Everything that
// writes to msgLog goes through here: the cap and the de-duplication are the
// log's rules, and three call sites that pushed straight onto the vector were
// keeping neither.
static void logMsg(const std::string& msg, bool err = false) {
    if (!app.msgLog.empty() && app.msgLog.back().text == msg) return;
    app.msgLog.push_back({ msg, err });
    if (app.msgLog.size() > 300) app.msgLog.erase(app.msgLog.begin());
    app.msgSeq++;
    if (err) app.msgUnreadErr = true;
}

static void toast(const std::string& msg, bool err = false) {
    app.toast = msg; app.toastErr = err;
    // ImGui::GetTime() dereferences the current context, and there are code
    // paths with NO context: the windowless selftests (--remote-selftest and
    // the other NOGL runs) drive real open/close machinery with no ImGui at
    // all, and every one of them was one toast away from a segfault - which is
    // what a selftest exercising openRemote found. The MESSAGE still lands in
    // the log below, so a headless run loses only the fading overlay it has no
    // window to fade in.
    app.toastUntil = ImGui::GetCurrentContext() ? ImGui::GetTime() + (err ? 6.0 : 2.5)
                                                : 0.0;
    // A toast fades after six seconds, which is not long enough to paste it into
    // a bug report. Every message is kept here and shown, selectable, in the
    // Messages panel.
    logMsg(msg, err);
}

// One batch per OPEN ACTION: reopening a folder deliberately makes a fresh
// one - "calling the same folder twice" must give two groupings you can name
// apart, or the second load is invisible.
static std::string uniqueBatchName(std::string base);   // fwd
static int newBatch(const std::string& name, const std::string& srcDir = std::string()) {
    app.batches.push_back({ app.nextBatchId, name.empty() ? "opened" : name, srcDir });
    app.imagesRev++;                      // the Files grouping caches on this
    return app.nextBatchId++;
}
// Loose single-file opens share a batch instead of making one each - the right
// behaviour for "clicked three files in a row". The identity is the source
// DIRECTORY, not its leaf name: two directories that happen to end in the same
// component are different measurements. `dir` empty = match by name, which is
// what session restore does (the session persists batches BY NAME, by design).
static int batchReuse(const std::string& name, const std::string& dir = std::string()) {
    if (!dir.empty()) {
        for (const auto& b : app.batches) if (b.srcDir == dir) return b.id;
        return newBatch(uniqueBatchName(name), dir);
    }
    for (const auto& b : app.batches) if (b.name == name) return b.id;
    return newBatch(name);
}
// Batch names must be UNIQUE (docs/terminology.md): sessions restore batches BY
// NAME (imgbatch -> batchReuse), so two batches sharing one name silently merge
// on the next load. Collisions get " (2)", " (3)", ...
static std::string uniqueBatchName(std::string base) {
    if (base.empty()) base = "opened";
    auto taken = [](const std::string& n) {
        for (const auto& b : app.batches) if (b.name == n) return true;
        return false;
    };
    if (!taken(base)) return base;
    for (int k = 2;; k++) {
        std::string n = base + " (" + std::to_string(k) + ")";
        if (!taken(n)) return n;
    }
}
// The Files header's rename, as a function so it can be tested and so it goes
// through the uniquifier every creation path already uses. It was the ONE
// name-write that did not, and the canon says why that matters: a session
// restores batches by name, so two live batches sharing one MERGE on the next
// load. That used to be cosmetic. With series persisted it is not: two copies
// of the same folder (which the canon blesses) inside the merged batch defeat
// preferBatch, so the second restored series resolves onto the stacks the first
// already holds, takes them, and pruneEmptySeries deletes the emptied first one
// - while the toast still counts it as restored, because `made` was incremented
// before the theft. The next autosave makes it permanent.
static void renameBatch(int batchId, const std::string& want) {
    for (auto& b : app.batches) {
        if (b.id != batchId) continue;
        if (want.empty() || want == b.name) return;
        std::string uniq = uniqueBatchName(want);   // skips names nobody holds
        if (uniq != want)
            toast("batch renamed to \"" + uniq + "\": \"" + want + "\" is taken, and a "
                  "session restores batches by name");
        b.name = uniq;
        app.imagesRev++;                  // the Files grouping caches on this
        return;
    }
}

static void selectImage(int idx);   // fwd (defined with the sequence helpers)

// THE FRAME BOUNDARY for "which document is current" (板 275 R3). A gesture drawn
// partway down the frame - the canvas scrub bar, which sits BELOW the canvas and
// therefore below the canvas's own badge - files its step here instead of
// applying it, and the frame body calls this once after every panel has spoken.
//
// The invariant it buys: WITHIN ONE FRAME THERE IS EXACTLY ONE CURRENT DOCUMENT.
// Without it the scrub bar moved cur() halfway through, so the canvas badge had
// already described the frame being left while the histogram footer below
// described the frame being entered - two statements about one picture, during
// the gesture this feature exists for ("select the tail, step frames, watch
// which pixels enter and leave", #68 §9 / T12). The cost is that a drag lands
// one frame later, which is 16 ms and invisible; the alternative, drawing the
// scrub bar before the canvas, is not available because the bar's rectangle is
// only known once the canvas has been laid out.
static void applyPendingSelect() {
    if (app.pendingSelect < 0) return;
    const int want = app.pendingSelect;
    app.pendingSelect = -1;
    if (want < (int)app.images.size() && want != app.current) selectImage(want);
}

// The extra slots, resolved and pruned in one place. A slot whose image was
// closed simply stops existing - the same rule B follows - and A can never
// occupy one, or a column would compare a thing with itself. The slots resolve
// EXACTLY as B does (resolveB): the uid pins the stack, follow-frame picks the
// sibling carrying A's number, and a stack with no such frame is `diverged`.
// `idx` is the position in cmpExtra - the LETTER - and it travels with the
// resolved document, because after a follow the document is no longer the
// pinned uid and a uid lookup would lose the letter.
struct ResolvedSlot { ImageDoc* doc; size_t idx; bool diverged; };
static std::vector<uint8_t> g_slotDiverged;   // by cmpExtra index, last resolve
// A slot standing on the same document as A resolves like any other: the same
// rule resolveB now follows, for the same reason. Dropping it here made a
// letter's row, curve and pane vanish the moment A walked onto it, which is
// indistinguishable from the slot having been lost.
// resolveSlotsAt follows for an A side that need not be on screen (#304) and
// records nothing but the pruning of closed slots, which is true whoever asks;
// resolveSlots is the screen's answer and writes g_slotDiverged, as resolveB
// writes g_abFollowDiverged.
static std::vector<ResolvedSlot> resolveSlotsAt(const ImageDoc* a) {
    std::vector<ResolvedSlot> out;
    for (size_t i = 0; i < app.cmpExtra.size();) {
        ImageDoc* d = nullptr;
        for (const auto& q : app.images) if (q->uid == app.cmpExtra[i]) { d = q.get(); break; }
        if (!d) {   // closed
            app.cmpExtra.erase(app.cmpExtra.begin() + i);
            continue;
        }
        bool div = false;
        ImageDoc* r = followFrame(d, a, div);
        out.push_back({ r, i, div });
        i++;
    }
    return out;
}
static std::vector<ResolvedSlot> resolveSlots() {
    std::vector<ResolvedSlot> out = resolveSlotsAt(cur());
    g_slotDiverged.assign(app.cmpExtra.size(), 0);
    for (const ResolvedSlot& rs : out) g_slotDiverged[rs.idx] = rs.diverged ? 1 : 0;
    return out;
}

// ---- the sides of a VIEW (#304) ---------------------------------------------
// Who is being compared when A stands on `aAt`: A, B if it resolves, every
// resolved slot - A first, each with its role (0 = A, 1 = B, 2 + i = the slot
// letter SLOT_LETTERS[i]) and whether its follow diverged. The display range
// is a property of THIS, not of a document: one frame is drawn at one range
// as the A of one view and at another as an image nobody compares. The
// screen's view is viewSidesFor(cur()) - comparedSides() in export.inc is that
// and nothing else - and an export asks for the view its pixels would be on
// screen in: frame k of a stack video is drawn in viewSidesFor(frame k), i.e.
// what the screen shows once A is stepped onto frame k, B and the slots
// following it.
//
// A tiled canvas can hold A + C + D with no B at all, so B is optional - what
// is required is that there be someone besides A to compare WITH, and a count
// under 2 is the caller's "no comparison". The slots join only while compare
// is ON - the letters survive compare-off as seats, but a seat is not a
// comparison. A, B and the slots may name the SAME document (resolveB does not
// go quiet there): a union of min/max does not care how many times a side
// appears, and the `rs.doc != b` below is kept only so a duplicate cannot eat
// one of the fixed places.
enum { CMP_SIDES_MAX = 2 + 14 };    // A + B + every slot letter (SLOT_LETTERS)
struct ViewSides {
    ImageDoc* side[CMP_SIDES_MAX] = {};
    int role[CMP_SIDES_MAX] = {};       // 0 = A, 1 = B, 2 + i = slot letter i
    bool diverged[CMP_SIDES_MAX] = {};  // the follow found no frame at A's number
    int n = 0;
    // The PANES the canvas draws for this view, in its order: A, B if it
    // resolves, then EVERY slot letter - one pane per letter, so a slot that
    // resolves onto B's document is a second pane showing the same pixels
    // (side by side is where you SEE that they coincide). side[] above drops
    // that duplicate, which the range union does not care about; the picture
    // does. tileSlots (canvas) and the compare export (#308) both read this.
    ImageDoc* pane[CMP_SIDES_MAX] = {};
    int paneRole[CMP_SIDES_MAX] = {};   // 0 = A, 1 = B, 2 + i = slot letter i
    bool paneStale[CMP_SIDES_MAX] = {};
    int nPane = 0;
};
static ViewSides viewSidesFor(ImageDoc* aAt) {
    ViewSides v;
    if (!aAt) return v;
    // When aAt IS the screen's A the screen's own resolves run: they are what
    // record the [stale] marks, so the screen keeps every side effect it had.
    const bool onScreen = aAt == cur();
    bool bDiv = false;
    ImageDoc* b = nullptr;
    if (app.compareMode != App::CmpOff) {
        if (onScreen) { b = resolveB(); bDiv = g_abFollowDiverged; }
        else b = resolveBAt(aAt, bDiv);
    }
    v.side[v.n] = aAt; v.role[v.n] = 0; v.n++;
    v.pane[v.nPane] = aAt; v.paneRole[v.nPane] = 0; v.nPane++;
    if (b) {
        v.side[v.n] = b; v.role[v.n] = 1; v.diverged[v.n] = bDiv; v.n++;
        v.pane[v.nPane] = b; v.paneRole[v.nPane] = 1; v.paneStale[v.nPane] = bDiv; v.nPane++;
    }
    if (app.compareMode != App::CmpOff && !app.cmpExtra.empty())
        for (const ResolvedSlot& rs : onScreen ? resolveSlots() : resolveSlotsAt(aAt)) {
            if (rs.doc != b && v.n < CMP_SIDES_MAX) {
                v.side[v.n] = rs.doc; v.role[v.n] = 2 + (int)rs.idx;
                v.diverged[v.n] = rs.diverged; v.n++;
            }
            if (v.nPane < CMP_SIDES_MAX) {
                v.pane[v.nPane] = rs.doc; v.paneRole[v.nPane] = 2 + (int)rs.idx;
                v.paneStale[v.nPane] = rs.diverged; v.nPane++;
            }
        }
    return v;
}
static std::vector<ImageDoc*> compareExtras() {
    std::vector<ImageDoc*> out;
    for (const ResolvedSlot& rs : resolveSlots()) out.push_back(rs.doc);
    return out;
}
static const char* SLOT_LETTERS = "CDEFGHIJKLMNOP";
static std::string slotName(size_t i) {
    return std::string(1, i < strlen(SLOT_LETTERS) ? SLOT_LETTERS[i] : '?');
}
// Which letter this image already holds, or "" - so a row can say "remove"
// instead of silently adding the same image twice.
static std::string slotOf(const ImageDoc* d) {
    if (!d) return "";
    for (size_t i = 0; i < app.cmpExtra.size(); i++)
        if (app.cmpExtra[i] == d->uid) return slotName(i);
    return "";
}
static void addCompareSlot(ImageDoc* d) {
    if (!d) return;
    // A is the CURSOR, not a seat, so the image under it may hold a letter like
    // any other - that is how you park the frame you are on as C and go looking
    // for what to set against it. (It used to be refused outright, which is the
    // same "you cannot compare a thing with itself" care resolveB carried.)
    if (d->uid == app.compareBUid) {   // one image, one letter: it is B already
        toast("that image is B - wipe / split / difference compare it already", true);
        return;
    }
    for (uint64_t u : app.cmpExtra) if (u == d->uid) return;
    if (app.cmpExtra.size() >= strlen(SLOT_LETTERS)) {
        toast("no free compare slot", true);
        return;
    }
    app.cmpExtra.push_back(d->uid);
    toast("slot " + slotName(app.cmpExtra.size() - 1) + " = " + abDocLabel(d));
}
static void removeCompareSlot(const ImageDoc* d) {
    if (!d) return;
    for (size_t i = 0; i < app.cmpExtra.size(); i++)
        if (app.cmpExtra[i] == d->uid) { app.cmpExtra.erase(app.cmpExtra.begin() + i); return; }
}

// What the slot item on a Files row OFFERS for this document - and `letter` is
// the letter the offer would name ("Add as compare slot D" / "Remove from
// compare slot C"). Out here rather than in the menu for the same reason
// abRowItem is: so it can be checked without a frame (--abstats-selftest, N5).
// Issue #60 established what that costs when it is skipped: every panel could
// HANDLE letters past B, the selftests proved it - by arming slots with a
// direct call - and whether the one path a user has to arm them still offered
// anything was checked by nobody, over an equation that holds on the empty set.
enum SlotRowItem {
    SlotRowNone,       // no document, or the pinned B: its row's B items say so,
                       // and a slot on top would put one image in two panes
    SlotRowAdd,        // "Add as compare slot <letter>" - the next free letter
    SlotRowRemove,     // "Remove from compare slot <letter>" - the letter held
};
static SlotRowItem slotRowItem(const ImageDoc* pick, std::string& letter) {
    letter.clear();
    if (!pick) return SlotRowNone;
    letter = slotOf(pick);
    if (!letter.empty()) return SlotRowRemove;
    if (pick->uid == app.compareBUid) return SlotRowNone;
    letter = slotName(app.cmpExtra.size());
    return SlotRowAdd;
}

// Did slot i's follow-frame land on nothing the last time the slots resolved?
// The per-slot g_abFollowDiverged (--abstats-selftest S3).
static bool slotFollowDiverged(size_t i) {
    return i < g_slotDiverged.size() && g_slotDiverged[i];
}

// A session names its slots by path (+ frame, for a stack member); the images
// arrive later and asynchronously, so this is retried until it lands or the
// load settles. Same shape as the B fallback below it.
static void pumpCompareSlotRestore() {
    if (app.cmpSlotRestore.empty()) return;
    // A session holds at most one want per letter. A hand-edited one with more
    // `cmpslot` lines than SLOT_LETTERS has letters would push uids no letter
    // names (slotName answers "?") and past ViewSides' fixed places: those
    // wants are dropped, and the drop is SAID, naming each.
    const size_t cap = strlen(SLOT_LETTERS);
    if (app.cmpExtra.size() + app.cmpSlotRestore.size() > cap) {
        const size_t keep = app.cmpExtra.size() >= cap ? 0 : cap - app.cmpExtra.size();
        std::string dropped;
        for (size_t i = keep; i < app.cmpSlotRestore.size(); i++)
            dropped += (dropped.empty() ? "" : ", ") + baseName(app.cmpSlotRestore[i].path) +
                       (app.cmpSlotRestore[i].frame >= 0
                            ? " frame " + std::to_string(app.cmpSlotRestore[i].frame + 1) : std::string());
        app.cmpSlotRestore.resize(keep);
        logMsg("session: more compare slots than letters (" + std::to_string(cap) +
               ", C to P) - not restored: " + dropped, true);
    }
    for (size_t i = 0; i < app.cmpSlotRestore.size();) {
        const auto& w = app.cmpSlotRestore[i];
        ImageDoc* hit = nullptr;
        for (const auto& d : app.images) {
            if (d->src->path != w.path) continue;
            // (path, member): two image members of one .npz are one path, and a
            // slot that latched the first of them pinned the wrong picture -
            // and took the second want down with it on the dup check. An empty
            // want-member is a session written before the key: unconstrained,
            // resolving exactly as it did then.
            if (!w.member.empty() && d->src->member != w.member) continue;
            if (w.frame >= 0 && d->seqId != 0 && d->seqIndex != w.frame) continue;
            hit = d.get(); break;
        }
        if (!hit) { i++; continue; }
        bool dup = false;
        for (uint64_t u : app.cmpExtra) if (u == hit->uid) dup = true;
        if (!dup && app.cmpExtra.size() < cap) app.cmpExtra.push_back(hit->uid);
        app.cmpSlotRestore.erase(app.cmpSlotRestore.begin() + i);
    }
}

// Default B, in the user's own two clauses (2026-07-30, recorded as
// docs/background/project/todo-open.md §25): 「Bが**前のやつあったらそれ，無かったら
// 選択のやつ**」- the B you last chose if there is one, and otherwise the image you
// are looking at. The first clause landed in 6047aab; the second is this
// (board 270). Until now "otherwise" meant the image NEXT to A in the list -
// a partner nobody picked, which with one image open was no partner at all and
// left the compare pane empty.
//
// A == B is not a special case to avoid: §25.1's ruling (a) removed every
// behaviour change that keyed on the two sides resolving to one document,
// precisely so that "compare a thing with itself and see the two agree" is a
// thing you can do. The statistics tables show the same row twice, the plots
// the same curve twice, slotInk keeps them apart, and nothing goes quiet.
static void ensureCompareB() {
    if (resolveB()) return;       // mode-independent: called before the mode changes
    setCompareB(nullptr);
    if (app.images.empty()) return;
    // A DEFAULT B never lands on a lettered image: wipe / difference / blink
    // are strictly A against B, and a B that doubled as C both tiled the same
    // pixels twice and read as an "A,C compare" (defect, 2026-07-30). An
    // explicit choice still may - setCompareB then releases the letter.
    auto free = [](const ImageDoc* d) { return d != cur() && slotOf(d).empty(); };
    // 1. the B you last chose, if it is still open. Coming back to a comparison
    //    should come back to the SAME comparison.
    if (app.lastCompareBUid)
        for (const auto& d : app.images)
            if (d->uid == app.lastCompareBUid && free(d.get())) { setCompareB(d.get()); return; }
    // 2. no remembered B: the image you are looking at, which is the user's
    //    「無かったら選択のやつ」. It is the one candidate that always exists, so
    //    the first compare of a session is never an empty pane - and it is a
    //    statement the reader can check ("these are the same picture") rather
    //    than a partner picked by list position.
    //
    //    slotOf, not `free`: `free` excludes cur() by construction, and it is
    //    kept for the candidates below. The letter test stays, because it is
    //    the whole of the 2026-07-30 defect - a default B wearing C tiled the
    //    same pixels into two panes and read as an "A,C compare" - and since
    //    §25.1 a slot letter may sit on A.
    if (ImageDoc* a = cur())
        if (slotOf(a).empty()) { setCompareB(a); return; }
    // 3. ...and with no current image at all (app.current out of range, i.e.
    //    nothing selected), the one you were last looking at, then the list.
    //    Only reachable in that state: 2 answers whenever there IS an A that
    //    holds no letter.
    // (after Process > demosaic that is the source, not images[0])
    if (app.prevImageUid)
        for (const auto& d : app.images)
            if (d->uid == app.prevImageUid && free(d.get())) { setCompareB(d.get()); return; }
    for (int i = 0; i < (int)app.images.size(); i++) {
        int j = (app.current + 1 + i) % (int)app.images.size();
        if (free(app.images[j].get())) { setCompareB(app.images[j].get()); break; }
    }
}

// Shift+C: bring up the comparison BEYOND B. The slots already show in the
// statistics tables; what this does is put the images on screen next to each
// other, which is the one image layout that means more than two. Wipe,
// difference and blink are left alone - they mean exactly two, and cycling
// into them with four slots open would quietly show two of them.
static void showCompareSlots() {
    if (app.cmpExtra.empty()) {
        toast("no slots past B yet - Files: right-click a row, \"Add as compare slot C\"", true);
        return;
    }
    if (app.compareMode == App::CmpOff) ensureCompareB();
    app.compareMode = App::CmpSplit;      // the side-by-side family
    toast("side by side: A, B and " + std::to_string(app.cmpExtra.size()) + " more");
}

static void cycleCompare() {
    if (app.images.size() < 2) { toast("compare needs a second open image", true); return; }
    ensureCompareB();
    app.compareMode = (app.compareMode + 1) % 5;
    toast(app.compareMode == App::CmpOff   ? "compare off"
        : app.compareMode == App::CmpWipe  ? "compare: wipe  (drag the divider)"
        : app.compareMode == App::CmpSplit ? "compare: side by side"
        : app.compareMode == App::CmpDiff  ? "compare: difference A-B"
                                           : "compare: blink  (B or Space toggles, "
                                             "'auto blink' in Inspector)");
}

// ESC, one step OUTWARD per press, innermost claim first (user report,
// 2026-07-30: 「抜ける方法が自明ではない．ESCボタンでぬける，でよいのは？」):
//   1. an open popup / menu takes it (the ClosePopupsExceptModals pass)
//   2. an active text item takes it (reverts the edit)
//   3. a selected annotation / ROI is deselected, and ONLY that
//   4. an active comparison is switched off, and ONLY that
// Steps 1 and 2 are the gates on the shortcut block that calls this
// (!popupOpen, !io.WantTextInput) - by the time it runs, ESC belongs to the
// canvas state. Steps 3 and 4 live HERE, as one dispatch, so a single press
// can never do two of them at once; the return value is what the press
// consumed, which is how --abstats-selftest proves that ordering.
enum class EscTook { Nothing, RoiDeselected, CompareOff };
// Which layer ACTUALLY took each Escape, one name per press in the order the
// presses arrived: "popup;textedit;roi;compare;nothing;". The four steps above
// are decided in four different places - two of them inside ImGui, where this
// app's state never hears about them - so "one press, one step outward" was
// only ever checkable for the two that end in escapePressed(). A14/A14b assert
// the ROI/compare pair and, separately, that a popup went away; neither can
// say that ONE press did not do two of them, which is the whole rule.
// (E7 in docs/verification/results/20260803-ui.md; this probe answered it in
// docs/verification/results/20260804-ui-probes.md, and docs/verification/ui.md
// §3 now carries its contract.) Recorded at the point each layer acts, so a
// press consumed twice appears as two entries rather than being reasoned away.
static std::string g_escProbe;
static int g_escProbeN = 0;              // entries, so a caller can take a delta
static int g_escProbeFrame = -1;         // the frame the last entry was made in
static void escProbeNote(const char* layer) {
    g_escProbe += std::string(layer) + ";";
    g_escProbeN++;
    if (ImGui::GetCurrentContext()) g_escProbeFrame = ImGui::GetFrameCount();
}
static EscTook escapePressed() {
    if (app.selectedAnn != 0) {          // back to All - the old ESC meaning
        app.selectedAnn = 0;
        escProbeNote("roi");
        return EscTook::RoiDeselected;
    }
    if (app.compareMode != App::CmpOff) {
        // OUT of the comparison, keeping the seats: the B pin survives
        // (compareBUid / lastCompareBUid) and the slot letters stay armed
        // (cmpExtra) - settled A9 behavior, compare off and on returns to
        // the same pair. The toast says so, or leaving reads as losing the
        // setup; the Files letters stay visible too, dimmed (see the badge
        // rule in drawFileList).
        app.compareMode = App::CmpOff;
        toast("comparison off - B/C assignments kept (C to resume)");
        escProbeNote("compare");
        return EscTook::CompareOff;
    }
    escProbeNote("nothing");
    return EscTook::Nothing;
}

// Pin the frame you are looking at as B, then walk A somewhere else: this is how
// you compare frame 12 against frame 13 of one stack, or a source against its
// processed result. Staying put is a comparison too - A and B on one document,
// both sides drawn coinciding - so the toast invites the walk rather than
// instructing it ("move A somewhere else" read as a precondition, back when
// the pair really did stay silent until you did).
static void pinCurrentAsB() {
    if (!cur()) return;
    setCompareB(cur());
    if (app.compareMode == App::CmpOff) app.compareMode = App::CmpWipe;
    toast("B = " + abDocLabel(cur()) + "  (A and B agree - move A to compare)");
}

static void swapCompare() {
    ImageDoc* b = cmpB();
    if (!cur()) return;
    if (!b) {   // silence here reads as "the feature does not exist"
        toast(app.compareMode == App::CmpOff ? "compare is off  (\\ or C turns it on)"
                                             : "no B image  -  View > Compare A/B > B image", true);
        return;
    }
    const ImageDoc* a = cur();
    // Both sides on one document is a legal comparison now, and swapping it
    // moves nothing. Saying "swapped" over an unchanged screen is how a no-op
    // becomes a bug report, so say what actually happened instead.
    if (b == a) {
        toast("A and B are the same image - nothing to swap  (" + abDocLabel(a) + ")");
        return;
    }
    std::string an = abDocLabel(a), bn = abDocLabel(b);
    uint64_t bUid = b->uid;
    setCompareB(a);                       // set B before moving A: cur() changes
    for (int i = 0; i < (int)app.images.size(); i++)
        if (app.images[i]->uid == bUid) { selectImage(i); break; }
    toast("A / B swapped:  A = " + bn + "   B = " + an);
}

// The status-bar compare chip, as one sentence --abstats-selftest can read.
// Returns "" while compare is off - the bar then says nothing about comparing.
static std::string abStatusChipText() {
    if (app.compareMode == App::CmpOff) return "";
    ImageDoc* b = cmpB();
    char buf[320];
    // One silence left, and it means one thing: there is no B. The second
    // sentence here used to be "A = B (paused)" - the chip explaining why the
    // panels had gone quiet while A stood on the pinned B. Nothing goes quiet
    // any more (resolveB), so the chip names the pair like any other.
    if (!b) return "A/B: no B image";
    // §3.1: A and B mapping the SAME source is a true comparison whose
    // difference is all zero - the chip says why. A slot sharing A's source
    // is said the same way. (When A IS B - allowed now - the sentence is
    // still true, and stops pretending otherwise.)
    std::string share;
    if (const ImageDoc* a = cur()) {
        // EVERY side sharing A's pixels, by the letters the panes use: B and
        // the slots, follow-frame-resolved exactly as the panes are
        // (resolveSlots IS that resolution). Testing the pinned uid instead
        // claimed or withheld the share against a frame nobody was comparing -
        // and stopping at the first match hid every sharer past it.
        std::string letters;
        if (a->src == b->src) letters = "B";
        for (const ResolvedSlot& rs : resolveSlots())
            if (rs.doc->src == a->src)
                letters += (letters.empty() ? "" : ", ") + slotName(rs.idx);
        if (!letters.empty())
            share = "  -  A and " + letters + " share the same pixels";
    }
    if (app.compareMode == App::CmpDiff) {
        snprintf(buf, sizeof buf, "%s +-%g  B: %s", app.diffAbs ? "|A-B|" : "A-B",
                 app.diff.gain, abDocLabel(b).c_str());
        return buf + share;
    }
    float fr = app.compareMode == App::CmpSplit ? app.splitFrac : app.wipeFrac;
    snprintf(buf, sizeof buf, "A/B %s %.0f%%  B: %s",
             app.compareMode == App::CmpSplit ? "split" : "wipe", fr * 100,
             abDocLabel(b).c_str());
    return buf + share;
}

// What the A/B item on a Files row offers, for the frame or stack that row
// would hand to B.
//
// EVERY row offers it, the one you are looking at included. That row used to
// offer nothing at all, on the reasoning that it IS A and a thing cannot be
// compared with itself - which is the very care the user threw out (2026-08-04,
// 「比較の際に同じものを選んだ時に，同じことを確認できる方がよい」). Setting
// this row as B is now a legitimate and useful move: both sides show the same
// document, the panels draw two curves and two rows on top of each other, and
// that coincidence is the confirmation you were after.
//
// (It also used to offer "Swap A and B" here, and THAT line really was care
// nobody needed - user report 2026-07-30: 「swapはショートカットキーで対応され
// ているから右クリックメニューでのケアは不要では」. The swap lives on Shift+\ ,
// the View menu and the status-bar button; it is not coming back.)
//
// Out here rather than in the menu so it can be checked without a frame
// (--abstats-selftest, A7).
enum AbRowItem {
    AbSetB,        // this row can become B - and every row can
    AbNone         // reserved: nothing on this row (no image at all)
};
static AbRowItem abRowItem(const ImageDoc* pick) {
    return pick ? AbSetB : AbNone;
}

// K10, and it is ONE function now (board 299,
// docs/background/analysis/measurement-kernel-inventory.md §3 K10 / §4 P22).
// The three conventions are the whole of the kernel and all three are decisions:
// a non-finite sample is not a value and is skipped, an array with NO finite
// sample at all reads 0..1 rather than FLT_MAX..-FLT_MAX, and a flat array is
// widened by one so that black < white and the display has a range to map.
//
// FREE OF ImageDoc on purpose. rfWorker measures a full-resolution remote frame
// on its own thread (core/app/remote_client.inc), where there are pixels and no
// document yet - so it carried a copy of these five lines, and that copy was the
// ONE silent duplicate the kernel inventory found: identical today, undeclared
// on both sides, and "identical today" is exactly the shape every other
// measurement pair in that document drifted through.
//
// A vector rather than a pointer+length: both callers hold one, and the loop
// order is the caller's own order, so the answer is bit-identical to the two
// loops this replaces rather than merely equal.
static void minMaxOf(const std::vector<float>& px, float& vmin, float& vmax) {
    float mn = FLT_MAX, mx = -FLT_MAX;
    for (float v : px) {
        if (std::isfinite(v)) { mn = std::min(mn, v); mx = std::max(mx, v); }
    }
    if (mn > mx) { mn = 0; mx = 1; }
    if (mn == mx) mx = mn + 1;
    vmin = mn; vmax = mx;
}

static void computeMinMax(ImageDoc& im) {
    float mn = 0, mx = 1;
    minMaxOf(im.px(), mn, mx);
    im.src->vmin = mn; im.src->vmax = mx;   // the source's truth...
    im.src->measured = true;
    im.vmin = mn; im.vmax = mx;             // ...and the doc's mirror of it
    // The cached "Auto %" answer was measured from the pixels this just
    // re-measured, so it no longer describes them (#248). Only THIS doc is
    // cleared here; a sibling membership on the same source clears its own
    // through syncMirrors, which is how it learns the new vmin/vmax at all.
    im.pctValid = false;
    im.medValid = false;                    // ...and so does the cached median (#252)
    im.fitValid = false;                    // ...and the own fit built on both (#301)
}
// Effective display range: the shared value when linking is on, the image's own
// otherwise. Linking never overwrites an image's range (defined below with App).
static float effBlack(const ImageDoc& im);
static float effWhite(const ImageDoc& im);
// ...both of which are displayRangeFor(im, comparedSides()): the range `im` is
// drawn at in a VIEW (#304), defined with them in export.inc.
static ViewSides comparedSides();
static void displayRangeFor(const ImageDoc& im, const ViewSides& v, float& lo, float& hi);
static bool rangeReadsView();

// The LOAD-TIME default, and only that. Its two magnets - the 8- and 16-bit
// integer types to their type fullscale, near-[0,1] floats to 0..1 - are
// conventions about what a file that was just opened probably means, not a
// fit to what it contains. Nothing that re-fits an image ALREADY on screen
// may go through here: see autoRange below, and issue #245.
//
// "Fullscale" for i8 and i16 - the signed types that have a branch here - is
// 0 to the type's positive maximum, not its whole range (ruled in issue #293,
// option A): negative pixels start out black, and Auto (min-max or %) or a
// hand-typed black is what shows them. The white is the type's own ceiling -
// i8 is -128..127, so its white is 127 and not u8's 255 - which keeps the
// default inside the values the type can hold at all. i32 and u32 have no
// branch of their own and fall to the float rules below (0..1 magnet, else
// vmin..vmax), so a negative i32 is visible from the start: the ruling was
// about i8 / i16, and a 0..2^31-1 default would mean nothing on screen, so
// none is added. A float holding the same negative pixels as an i16 takes the
// last branch and is visible from the start; that asymmetry is the ruling,
// not an accident, and --range-selftest P16 pins every one of these numbers,
// the i32 fall-through included.
static void defaultRange(ImageDoc& im) {
    if (im.dtype == "u8")                           { im.black = 0; im.white = 255; }
    else if (im.dtype == "i8")                      { im.black = 0; im.white = 127; }
    else if (im.dtype == "u16")                     { im.black = 0; im.white = 65535; }
    else if (im.dtype == "i16")                     { im.black = 0; im.white = 32767; }
    else if (im.vmin >= -0.001f && im.vmax <= 1.2f && im.vmax > 0.005f) { im.black = 0; im.white = 1; }
    else                                            { im.black = im.vmin; im.white = im.vmax; }
}

// "Auto per frame" means what its own tooltip says: this frame's min..max.
// It used to call defaultRange, so the magnets above re-applied on every step
// - a stack of arbitrary-unit floats running 0.3..0.6 snapped back to 0..1 on
// each frame, and the mode looked like it did nothing at all (issue #245).
// computeMinMax guarantees vmin < vmax, so this always leaves a usable range.
static void autoRange(ImageDoc& im) {
    im.black = im.vmin; im.white = im.vmax;
}

// ---- the percentile fit ("Auto %") -----------------------------------------
// "Auto" answers with the true min..max, and one hot pixel or one dead column
// is enough to stretch that to uselessness. "Auto %" answers with the
// 0.1..99.9 percentile of the FINITE pixels, so tails that are defects rather
// than signal fall outside the display range instead of deciding it. Both are
// offered because both are right: min..max is the only answer that shows you
// every pixel you have, and the user asked for exactly these two
// (2026-09-03,「Auto Min~Maxと,Auto 0.1~99.9%の二通り」).
//
// A 65536-bin histogram over [vmin, vmax], not a sort: an exact quantile of a
// 12 Mpx frame costs a 48 MB copy and an O(N log N) pass, and the answer is a
// display range whose bin edge is already finer than the black/white spinner
// prints. One pass, fixed memory - and the same bins can be shared by several
// images, which is what the linked fit below needs.
static const int kPctBins = 65536;

// Add one image's finite pixels to a histogram spanning [rlo, rhi]; returns
// how many were added, so a caller can pool several images onto one grid.
// A wrongly sized (or empty) vector is sized and zeroed here, so the pooling
// caller can just declare `std::vector<uint32_t> bins;` and loop.
static uint64_t accumulatePercentileBins(const ImageDoc& im, float rlo, float rhi,
                                         std::vector<uint32_t>& bins) {
    if (!(rhi > rlo) || !std::isfinite(rlo) || !std::isfinite(rhi)) return 0;
    if (bins.size() != (size_t)kPctBins) bins.assign((size_t)kPctBins, 0u);
    const double scale = (double)kPctBins / ((double)rhi - (double)rlo);
    uint64_t n = 0;
    for (float v : im.px()) {
        if (!std::isfinite(v)) continue;
        // Clamped in DOUBLE, before the narrowing. Every caller passes the
        // measured min/max of the very pixels being binned, so t is in
        // [0, kPctBins] and only vmax itself lands one past the end - but a
        // float is 38 orders of magnitude wide and this is a general helper,
        // and a double that does not fit a long long converts to nothing
        // defined. Clamping after the cast would be clamping a value the
        // conversion was already free to invent.
        const double t = ((double)v - (double)rlo) * scale;
        const int b = t <= 0.0 ? 0
                    : t >= (double)kPctBins ? kPctBins - 1
                    : (int)t;
        bins[(size_t)b]++;
        n++;
    }
    return n;
}

// Pooled bins -> the two cuts. lo is the LOWER edge of the bin where the
// cumulative count first reaches loFrac, hi the UPPER edge of the bin where it
// first reaches hiFrac: the range has to contain the pixels it was measured
// from, so each cut opens outward to its own bin boundary. False when the
// counts cannot answer (nothing finite, or the cuts collapse into one edge) -
// every caller then falls back to plain min..max.
static bool percentileFromBins(const std::vector<uint32_t>& bins, uint64_t n,
                               float rlo, float rhi, float loFrac, float hiFrac,
                               float& lo, float& hi) {
    if (n == 0 || bins.size() != (size_t)kPctBins || !(rhi > rlo)) return false;
    const double binW = ((double)rhi - (double)rlo) / (double)kPctBins;
    const double loTarget = (double)n * (double)loFrac;
    const double hiTarget = (double)n * (double)hiFrac;
    int bLo = 0, bHi = kPctBins - 1;
    bool gotLo = false, gotHi = false;
    uint64_t cum = 0;
    for (int b = 0; b < kPctBins; b++) {
        cum += bins[(size_t)b];
        if (!gotLo && (double)cum >= loTarget) { bLo = b; gotLo = true; }
        if ((double)cum >= hiTarget) { bHi = b; gotHi = true; break; }
    }
    if (!gotLo || !gotHi) return false;
    double l = (double)rlo + (double)bLo * binW;
    double h = (double)rlo + (double)(bHi + 1) * binW;
    if (h > (double)rhi) h = (double)rhi;        // never claim more than the data
    lo = (float)l; hi = (float)h;
    return std::isfinite(lo) && std::isfinite(hi) && hi > lo;
}

// One image's own percentile range. lo/hi are ALWAYS left usable: on any
// degenerate input they hold the min..max this would otherwise refine.
static bool percentileRange(const ImageDoc& im, float loFrac, float hiFrac,
                            float& lo, float& hi) {
    lo = im.vmin; hi = im.vmax;
    std::vector<uint32_t> bins;
    uint64_t n = accumulatePercentileBins(im, im.vmin, im.vmax, bins);
    float a = 0, b = 0;
    if (!percentileFromBins(bins, n, im.vmin, im.vmax, loFrac, hiFrac, a, b)) return false;
    lo = a; hi = b;
    return true;
}

// What the "Auto %" button fits to. Unlinked: this image. Linked: every open
// image pooled onto ONE histogram spanning the shared min..max - the
// percentile counterpart of what plain "Auto" does in the same mode (fit the
// min/max over all of them), and the reason the bins are accumulated rather
// than averaged: a quantile of a union is not the union of quantiles.
//
// The linked branch therefore READS EVERY OPEN PIXEL, where linked "Auto" only
// reads the cached vmin/vmax - a 200-frame sequence costs seconds, not
// milliseconds. Exact and once per press, deliberately: this is a button the
// user asked for by name, not a per-frame path, and a sampled quantile would
// have to answer for its stride (see ensureDiffTexture, where an even one
// silently sampled two of four CFA planes). Bound it if it ever moves onto a
// path that runs while stepping.
static void autoPercentileFit(const ImageDoc& im, float& lo, float& hi) {
    if (!app.linkRange) { percentileRange(im, 0.001f, 0.999f, lo, hi); return; }
    float rlo = im.vmin, rhi = im.vmax;
    for (const auto& d : app.images) { rlo = std::min(rlo, d->vmin); rhi = std::max(rhi, d->vmax); }
    lo = rlo; hi = rhi;                          // the fallback IS Auto's answer
    std::vector<uint32_t> bins;
    uint64_t n = 0;
    if (app.images.empty()) n = accumulatePercentileBins(im, rlo, rhi, bins);
    else for (const auto& d : app.images) n += accumulatePercentileBins(*d, rlo, rhi, bins);
    float a = 0, b = 0;
    if (percentileFromBins(bins, n, rlo, rhi, 0.001f, 0.999f, a, b)) { lo = a; hi = b; }
}

// This image's own "Auto %" answer, computed once and kept (#248's cache).
// The two readers - the row that lights the button and the per-frame re-fit
// that steps through a stack in the pct flavour - both ask on every UI frame
// or every step, and the answer costs a 65536-bin pass. One definition of
// "the cached percentile answer", so the cache cannot be filled two ways.
static void percentileRangeCached(ImageDoc& im, float& lo, float& hi) {
    if (!im.pctValid) {
        // percentileRange leaves lo/hi usable (min..max) even when it returns
        // false, and that fallback is exactly what the button would have set -
        // so the return value is not consulted here any more than
        // autoPercentileFit consults it.
        percentileRange(im, 0.001f, 0.999f, im.pctLo, im.pctHi);
        im.pctValid = true;
    }
    lo = im.pctLo; hi = im.pctHi;
}

// ---- the median fit ("Med": put the median at `target`) --------------------
// The third answer (#252, user 2026-09-04「median 値を target に合わせるモード」).
// Auto and Auto % both answer "what is in this picture"; this one answers
// "where do I want the BULK of it to sit" - the level a photographer sets an
// exposure to, or a reviewer sets so two captures at different light levels
// can be looked at side by side.
//
//   white = black + (median - black) / target
//
// so that the median maps to exactly `target` on the 0..1 display bar. The
// black point is the user's, from three choices (MedBlackMode); the median
// comes from the SAME 65536-bin histogram Auto % already builds, at fraction
// 0.5, because a real median of a 12 Mpx frame is a 48 MB copy and a sort.

// The median from pooled bins: the lower edge of the bin the cumulative count
// reaches half in. percentileFromBins already answers exactly that question -
// asked for the 0.5 cut at BOTH ends it returns that bin's two edges - so the
// median is its `lo`, and the "open outward, never claim more than the data"
// convention is stated once, there.
static bool medianFromBins(const std::vector<uint32_t>& bins, uint64_t n,
                           float rlo, float rhi, float& med) {
    float lo = 0, hi = 0;
    if (!percentileFromBins(bins, n, rlo, rhi, 0.5f, 0.5f, lo, hi)) return false;
    med = lo;
    return std::isfinite(med);
}

// One image's own median, cached on the doc like the percentile answer above
// and dropped in exactly the same two places (computeMinMax / syncMirrors).
// False = the pixels cannot answer (nothing finite, min == max); `med` is then
// untouched and every caller falls back to min..max.
static bool medianValue(ImageDoc& im, float& med) {
    if (im.medValid) { med = im.medVal; return true; }
    std::vector<uint32_t> bins;
    uint64_t n = accumulatePercentileBins(im, im.vmin, im.vmax, bins);
    float m = 0;
    if (!medianFromBins(bins, n, im.vmin, im.vmax, m)) return false;
    im.medVal = m; im.medValid = true;
    med = m;
    return true;
}

// The arithmetic itself, and every way it can refuse. Pulled out because TWO
// places must agree to the last bit: the button that sets the range, and the
// row that decides whether the range in force IS that answer.
//   - target outside the open interval (0, 1): 0 divides, 1 says "white =
//     median" and throws away the brighter half of the picture.
//   - median <= black: the black point is at or above the middle of the data,
//     so there is no positive white to derive - the fit has nothing to say.
static bool medianWhite(float black, float med, float target, float& white) {
    if (!(target > 0.0f) || !(target < 1.0f)) return false;
    if (!std::isfinite(black) || !std::isfinite(med) || !(med > black)) return false;
    const float w = black + (med - black) / target;
    if (!std::isfinite(w) || !(w > black)) return false;
    white = w;
    return true;
}

// Which black point the Med fit uses, for pixels whose min and 0.1% cut are
// `mn` and `p1`. Stated once so the fit and the lighting rule cannot drift.
static float medBlackOf(float mn, float p1) {
    switch (app.medBlackMode) {
        case MB_Min:    return mn;
        case MB_MinPct: return p1;
        default:        return app.medBlackValue;
    }
}

// What the "Med" button fits to. Unlinked: this image (median and 0.1% cut
// both cached on the doc). Linked: every open image pooled onto ONE histogram
// spanning the shared min..max, from which the median, the union min and the
// pooled 0.1% cut all come - the same semantics linked "Auto %" has, and the
// same cost warning applies (it READS EVERY OPEN PIXEL; once per press).
// lo/hi are ALWAYS left usable: on any degenerate input they hold the min..max
// this would otherwise refine, which is the Auto % convention.
static void medianFit(ImageDoc& im, float& lo, float& hi) {
    float rlo = im.vmin, rhi = im.vmax;
    if (app.linkRange)
        for (const auto& d : app.images) { rlo = std::min(rlo, d->vmin); rhi = std::max(rhi, d->vmax); }
    lo = rlo; hi = rhi;                          // the fallback IS Auto's answer

    float med = 0, p1 = rlo;
    if (!app.linkRange) {
        if (!medianValue(im, med)) return;
        // Only paid for when the black point is the one that needs it.
        if (app.medBlackMode == MB_MinPct) { float b = 0; percentileRangeCached(im, p1, b); }
    } else {
        std::vector<uint32_t> bins;
        uint64_t n = 0;
        if (app.images.empty()) n = accumulatePercentileBins(im, rlo, rhi, bins);
        else for (const auto& d : app.images) n += accumulatePercentileBins(*d, rlo, rhi, bins);
        if (!medianFromBins(bins, n, rlo, rhi, med)) return;
        if (app.medBlackMode == MB_MinPct) {
            float a = 0, b = 0;
            if (!percentileFromBins(bins, n, rlo, rhi, 0.001f, 0.999f, a, b)) return;
            p1 = a;
        }
    }
    const float black = medBlackOf(rlo, p1);
    float white = 0;
    if (!medianWhite(black, med, app.medTarget, white)) return;
    lo = black; hi = white;
}

// ONE answer to "what is this frame's fit right now" (#252): min..max, the
// 0.1-99.9% cut or median->target, as app.autoFlavor names. It writes nothing.
// "Each frame fits itself" and "each side fits itself" (#301) both DRAW a frame
// at exactly this fit without touching its black/white (#321 I3: the per-frame
// rule used to write it into every frame it stepped onto), and one function
// answering for both is what keeps the two from disagreeing.
//
// Only ever reached with linkRange OFF (displayRangeFor answers the linked
// pair first), so the pooled linked branches inside the fits below never run
// per frame - which matters: linked Auto % / Med read every open pixel.
static void fitByFlavor(ImageDoc& im, float& lo, float& hi) {
    lo = im.vmin; hi = im.vmax;                  // AF_MinMax, i.e. autoRange
    if (app.autoFlavor == AF_Pct)         percentileRangeCached(im, lo, hi);
    else if (app.autoFlavor == AF_Median) medianFit(im, lo, hi);
}
// fitByFlavor's answer for one doc, kept on the doc (see fitValid in ImageDoc
// for why the caches under it are not enough on their own). Read by
// displayRangeFor for every frame drawn at its fit, on every UI frame. Same
// precondition as fitByFlavor: linkRange OFF, so the pooled linked fits never
// run here.
// Min-max is not cached: it is two cached numbers already, and reading them
// live keeps a vmin/vmax written by hand honest without an invalidation.
static void ownFitCached(ImageDoc& im, float& lo, float& hi) {
    if (app.autoFlavor != AF_Pct && app.autoFlavor != AF_Median) {
        lo = im.vmin; hi = im.vmax;
        return;
    }
    const bool medKeyMoved = app.autoFlavor == AF_Median &&
        (im.fitMedTarget != app.medTarget || im.fitMedBlackMode != app.medBlackMode ||
         im.fitMedBlackValue != app.medBlackValue);
    if (!im.fitValid || im.fitFlavor != app.autoFlavor || medKeyMoved) {
        fitByFlavor(im, im.fitLo, im.fitHi);
        im.fitFlavor = app.autoFlavor;
        im.fitMedTarget = app.medTarget;
        im.fitMedBlackMode = app.medBlackMode;
        im.fitMedBlackValue = app.medBlackValue;
        im.fitValid = true;
    }
    lo = im.fitLo; hi = im.fitHi;
}

// Keep only the most recent textures resident: a 200-frame sequence would
// otherwise pin gigabytes of VRAM. Ordered by USE, not by creation - with A/B
// compare, B is often an old doc that is needed every frame, and an insertion-
// ordered list would evict and re-upload it constantly.
static void touchTex(ImageDoc& im) {
    auto it = std::find(app.texLru.begin(), app.texLru.end(), &im);
    if (it != app.texLru.end()) app.texLru.erase(it);
    app.texLru.push_back(&im);
    const size_t TEX_KEEP = 12;
    for (size_t i = 0; i < app.texLru.size() && app.texLru.size() > TEX_KEEP; ) {
        ImageDoc* old = app.texLru[i];
        if (old == &im || old == cur() || old == cmpB()) { i++; continue; }  // on screen
        if (old->tex) { glDeleteTextures(1, &old->tex); old->tex = 0; old->texDirty = true; }
        app.texLru.erase(app.texLru.begin() + i);
    }
}

// Round up to 1/2/5 x 10^n: a difference scale of "+-2000 DN" is readable, one of
// "+-1873.4 DN" is not (and the axis rule applies to legends too).
static float niceCeil(float v) {
    if (!(v > 0) || !std::isfinite(v)) return 1.0f;
    float e = powf(10.0f, floorf(log10f(v)));
    float m = v / e;
    return (m <= 1.0f ? 1.0f : m <= 2.0f ? 2.0f : m <= 5.0f ? 5.0f : 10.0f) * e;
}

// The difference view's colour ramp, ONE spelling for the image and for the
// colour bar under it (issue #297 item 9): t is the difference over the full
// scale, so -1..1 (0..1 in abs mode). Warm where A is brighter, cool where B
// is, gray magnitude in abs mode, yellow past the scale. The bar promises
// "this colour means this difference", which is only true while both ends of
// the promise are one function.
struct DiffRGB { uint8_t r, g, b; };
static DiffRGB diffRamp(float t, bool absMode) {
    float r, g, bl;
    if (fabsf(t) > 1.0f) {                  // out of scale: unmistakable
        r = 1.0f; g = 1.0f; bl = 0.2f;      // yellow
    } else if (absMode) {
        r = g = bl = fabsf(t);
    } else if (t >= 0) {                    // A brighter: warm
        r = t; g = 0.35f * t; bl = 0.10f * t;
    } else {                                // B brighter: cool
        const float m = -t;
        r = 0.10f * m; g = 0.45f * m; bl = m;
    }
    auto q = [](float v) { return (uint8_t)(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return DiffRGB{ q(r), q(g), q(bl) };
}
// The colour bar's column i of barW: the t it stands for, then diffRamp. The
// mode is app.diffAbs, read here and in renderDiffRGBA - the same flag, not a
// parameter each caller could pass differently.
static DiffRGB diffBarColor(int i, float barW) {
    const bool absMode = app.diffAbs;
    const float t = absMode ? (float)i / barW : (float)i / barW * 2.0f - 1.0f;
    return diffRamp(t, absMode);
}
// A-B -> RGBA over w x h (the overlap), the CPU half of ensureDiffTexture, so a
// windowless test can read the bytes the texture gets. Returns how many pixels
// fell off the scale.
static size_t renderDiffRGBA(const ImageDoc& a, const ImageDoc& b, int w, int h, int ch,
                             float gain, std::vector<uint8_t>& rgba) {
    const bool absMode = app.diffAbs;
    rgba.resize((size_t)w * h * 4);
    const float inv = 1.0f / std::max(gain, 1e-20f);
    size_t clipped = 0;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            float d = 0;
            for (int c = 0; c < ch; c++) {          // the channel that differs most
                float v = a.sample(x, y, c) - b.sample(x, y, c);
                if (fabsf(v) > fabsf(d)) d = v;
            }
            if (!std::isfinite(d)) d = 0;
            const float t = d * inv;
            if (fabsf(t) > 1.0f) clipped++;
            const DiffRGB c = diffRamp(t, absMode);
            const size_t o = ((size_t)y * w + x) * 4;
            rgba[o + 0] = c.r;
            rgba[o + 1] = c.g;
            rgba[o + 2] = c.b;
            rgba[o + 3] = 255;
        }
    }
    return clipped;
}

// The AUTO full scale of A-B: the 99.9th percentile of |A-B|, rounded up by
// niceCeil. A pure function of the pair, so the screen (ensureDiffTexture,
// which caches it in app.diffAutoGain) and an export of a pair that is not on
// screen (composeCompareRGBA, frame k of a compare video, #308) get the same
// number from the same code.
static float diffAutoGainOf(const ImageDoc& a, const ImageDoc& b) {
    const int w = std::min(a.w, b.w), h = std::min(a.h, b.h);
    const int ch = std::min(a.ch, b.ch);
    if (w <= 0 || h <= 0) return 1.0f;
    std::vector<float> mags;
    size_t total = (size_t)w * h;
    size_t step = std::max<size_t>(1, total / 200000);   // bounded sample
    // ...and the step is forced ODD, which is the f35a79e defect in its
    // last hiding place. Striding a one-dimensional index and wrapping
    // it (x = p % w) samples only even columns the moment step and w are
    // both even - and a sensor width essentially always is. On an RGGB
    // frame that leaves R and Gb with samples and Gr and B with none, so
    // this percentile - and with it the whole A/B difference display's
    // scaling - would be decided by half the sensor. An odd step walks
    // every column parity, and every row parity with it, because
    // consecutive samples advance x by an odd amount and wrap.
    if (step % 2 == 0) step++;
    mags.reserve(total / step + 1);
    for (size_t p = 0; p < total; p += step) {
        int x = (int)(p % (size_t)w), y = (int)(p / (size_t)w);
        float m = 0;
        for (int c = 0; c < ch; c++)
            m = std::max(m, fabsf(a.sample(x, y, c) - b.sample(x, y, c)));
        if (std::isfinite(m)) mags.push_back(m);
    }
    float g = 1.0f;
    if (!mags.empty()) {
        size_t k = (size_t)(mags.size() * 0.999);
        if (k >= mags.size()) k = mags.size() - 1;
        std::nth_element(mags.begin(), mags.begin() + k, mags.end());
        g = mags[k];
    }
    return niceCeil(g > 0 ? g : 1.0f);
}

// A-B as a signed image. Rebuilt only when an input, the scale or the mode
// changes: at 12 Mpx this is a ~60 ms pass, not something to do per frame.
static void ensureDiffTexture(const ImageDoc& a, const ImageDoc& b) {
    App::DiffTex& D = app.diff;
    int w = std::min(a.w, b.w), h = std::min(a.h, b.h);
    int ch = std::min(a.ch, b.ch);
    if (w <= 0 || h <= 0) return;

    if (app.diffGain <= 0) {   // auto scale: the 99.9th percentile of |A-B|
        static uint64_t autoKeyA = 0, autoKeyB = 0; static int autoRevA = -1, autoRevB = -1;
        if (autoKeyA != a.uid || autoKeyB != b.uid || autoRevA != a.dataRev || autoRevB != b.dataRev) {
            autoKeyA = a.uid; autoKeyB = b.uid; autoRevA = a.dataRev; autoRevB = b.dataRev;
            app.diffAutoGain = diffAutoGainOf(a, b);
        }
    }
    float gain = app.diffGain > 0 ? app.diffGain : app.diffAutoGain;

    if (D.tex && D.uidA == a.uid && D.uidB == b.uid && D.revA == a.dataRev &&
        D.revB == b.dataRev && D.gain == gain && D.absMode == app.diffAbs &&
        D.w == w && D.h == h)
        return;                                     // cache hit: nothing changed

    double t0 = nowSec();
    static std::vector<uint8_t> rgba;
    const size_t clipped = renderDiffRGBA(a, b, w, h, ch, gain, rgba);
    if (!D.tex) glGenTextures(1, &D.tex);
    glBindTexture(GL_TEXTURE_2D, D.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    D.uidA = a.uid; D.uidB = b.uid; D.revA = a.dataRev; D.revB = b.dataRev;
    D.gain = gain; D.absMode = app.diffAbs; D.w = w; D.h = h;
    D.clipped = (double)clipped / ((double)w * h);
    fprintf(stderr, "diff: %s - %s  full scale +-%g  (%.3f%% off scale, %.0f ms)\n",
            a.name.c_str(), b.name.c_str(), gain, D.clipped * 100,
            (nowSec() - t0) * 1000);
}

// ---- value highlight (#68, docs/features/histogram/histogram-select-design.md) ----------------
// The ink, in ONE constant, because §11 left the colour as the single thing the
// user might want to change after seeing it on a real image.
//
// Magenta, opaque replacement. Nothing the display pipe emits FOR A VALUE is
// magenta - not greyscale, not the CFA tints (pure R/G/B), not the jet/turbo
// falsecolor ramps, not the difference view's warm/cool/yellow - and no sensor
// image carries magenta as a scene colour. The theme ACCENT was rejected on
// purpose: it is one of five colours the user picks between, so Aurora Blue
// would collide with the CFA B tint and Coral with the R tint, and a colour
// over the pixels whose meaning depends on a preference is not a colour that
// means anything. And the colour is never the SIGNAL - a user's own display LUT
// could contain magenta, so the fact is carried by the sentences below and the
// paint only points at where.
static const ImU32 HL_INK = IM_COL32(255, 0, 255, 255);
// ...unpacked once: the paint writes bytes, the plot band draws an ImU32, and
// two spellings of one colour is how they come to disagree.
static const uint8_t HL_RGBA[4] = {
    (uint8_t)((HL_INK >> IM_COL32_R_SHIFT) & 0xFF),
    (uint8_t)((HL_INK >> IM_COL32_G_SHIFT) & 0xFF),
    (uint8_t)((HL_INK >> IM_COL32_B_SHIFT) & 0xFF),
    (uint8_t)((HL_INK >> IM_COL32_A_SHIFT) & 0xFF),
};

static int abSeriesMatch(const char* const* names, int n, const char* want);  // fwd
static std::string abValueUnit(const std::string& dtype);                     // fwd: "DN"

// What the panel footer and the canvas badge ACTUALLY said about the highlight
// on the last frame each of them drew - the g_histSideProbe reasoning exactly:
// this machine cannot screenshot GL, and the defect a highlight can ship with
// is SILENCE (paint on the pixels that nothing on screen explains). Keyed, so
// each writer replaces its own entry whatever order the frame draws in, and an
// empty string erases the key: off, the probe is empty.
static std::string g_histHlProbe;
static void histHlProbeSet(const char* key, const std::string& said) {
    const std::string k = std::string(key) + "=";
    size_t at = g_histHlProbe.find(k);
    if (at != std::string::npos) {
        size_t e = g_histHlProbe.find(';', at);
        g_histHlProbe.erase(at, e == std::string::npos ? std::string::npos
                                                       : e - at + 1);
    }
    if (!said.empty()) g_histHlProbe += k + said + ";";
}

// "" = a drag bound to `plane` may arm on this document; otherwise the sentence
// saying why not. One rule: the highlight is DEFINED only where a pixel has
// exactly one value under the plane filter. A mosaiced frame always does (one
// photosite, one number), a single channel always does, and a chosen channel of
// an RGB frame does - but RGB with "all" selected does not, because "in range"
// would have to mean one of three things and v1 declines to guess.
static std::string histHlRefusalFor(const ImageDoc* im, int plane) {
    if (!im) return "no image";
    const bool cfa = im->ch == 1 && im->cfa != 0;
    if (plane < 0 && !cfa && im->ch > 1)
        return "highlight needs ONE channel - pick it above";
    return {};
}

// Arming, re-dragging and clearing all change what every open document's pixels
// should look like, so every one is marked dirty; the rebuild itself is lazy
// (it happens when a texture is next drawn), which is what makes marking cheap.
// The counts go with it - they were measured for the PREVIOUS interval, and a
// sentence reading them afterwards would answer a question nobody asked.
//
// This is invalidation by INTERVAL, and it is not the whole story: the set of
// panes the canvas draws changes with no arm and no clear (a mode switch, a
// window resize that makes tileLayout change its mind), and a count that is
// still correct about its pixels stops being a statement about the screen.
// App::hlShown answers that half; see histHlShown below.
static void histHlTouchAll() {
    app.hlCount.clear();
    app.hlShown.clear();          // ...and with them, what was on screen for them
    for (auto& d : app.images) d->texDirty = true;
}
static void histHlClear() {
    if (!app.highlight.on) return;
    app.highlight = App::HistHighlight{};
    histHlProbeSet("refused", "");
    histHlTouchAll();
}
static void histHlArm(float lo, float hi, bool loOpen, bool hiOpen,
                      int plane, const char* name) {
    App::HistHighlight& H = app.highlight;
    H.on = true;
    H.lo = lo; H.hi = hi; H.loOpen = loOpen; H.hiOpen = hiOpen;
    H.plane = plane;
    snprintf(H.planeName, sizeof H.planeName, "%s",
             plane >= 0 && name ? name : "");
    histHlProbeSet("refused", "");
    histHlTouchAll();
}

// The plane vocabulary of a document, by the SAME rule the bins use
// (recomputeHistogramIfNeeded): a mosaiced 1ch image is four named planes,
// anything else is its channels. One rule, or a name a highlight is bound to
// would mean one thing in the panel and another on the pixels.
static int histHlPlanesOf(const ImageDoc& im, const char* (&names)[4]) {
    static const char* CFA_SERIES[4] = { "R", "Gr", "Gb", "B" };
    static const char* CH_SERIES[4] = { "ch0", "ch1", "ch2", "ch3" };
    const bool cfa = im.ch == 1 && im.cfa != 0;
    for (int s = 0; s < 4; s++) names[s] = cfa ? CFA_SERIES[s] : CH_SERIES[s];
    return cfa ? 4 : std::min(im.ch, 3);
}

// The paint, and the count that comes out of the same loop.
//
// A SECOND pass over the pixels rather than a branch inside renderDocRGBA's
// hot loop: switched off the cost is one test OUTSIDE the loop and the bytes
// above are the ones that were always produced, which makes "off is unchanged"
// structural instead of a thing to keep re-checking. Switched on it is one read
// of the value and one comparison per pixel.
//
// It counts what it PAINTS - never what the bins hold - because the two are
// different populations (§5), and it counts the denominator (finite pixels of
// the plane) in the same walk so the share cannot be a ratio of two different
// passes.
static void histHlPaint(ImageDoc& im, std::vector<uint8_t>& rgba) {
    const App::HistHighlight& H = app.highlight;
    if (!H.on) return;
    const char* names[4] = {};
    App::HlCount C;
    C.nSeries = histHlPlanesOf(im, names);
    for (int s = 0; s < 4; s++) C.names[s] = names[s];
    if (H.plane >= 0) {
        // by NAME, never by channel number: the panel forbade that already, and
        // a B matched positionally would paint Gr where the user asked for R
        C.plane = abSeriesMatch(names, C.nSeries, H.planeName);
        if (C.plane < 0) {
            C.why = std::string("no ") + H.planeName + " plane";
            app.hlCount[im.uid] = C;      // painting nothing, and SAYING so
            return;
        }
    } else if (std::string no = histHlRefusalFor(&im, -1); !no.empty()) {
        C.why = no;
        app.hlCount[im.uid] = C;
        return;
    }
    C.painted = true;
    const bool cfa = im.ch == 1 && im.cfa != 0;
    int px = 0, py = 0;
    for (size_t p = 0; p < (size_t)im.w * im.h; p++, px++) {
        if (px == im.w) { px = 0; py++; }
        const float* src = &im.px()[p * im.ch];
        int s;                       // the plane THIS pixel belongs to
        float v;
        if (cfa) { s = cfaChannelAt(im, px, py); v = src[0]; }
        else     { s = C.plane < 0 ? 0 : C.plane; v = src[s]; }
        if (s < 0 || s >= 4) continue;
        if (C.plane >= 0 && s != C.plane) continue;      // outside the binding
        if (!std::isfinite(v)) continue;                 // NaN is never in range
        C.fin[s]++;
        if (!H.loOpen && !(v >= H.lo)) continue;
        if (!H.hiOpen && !(v < H.hi)) continue;          // half-open [lo, hi)
        C.hit[s]++;
        memcpy(&rgba[p * 4], HL_RGBA, 4);
    }
    app.hlCount[im.uid] = C;
}

// ---- ONE TRUTH ABOUT WHAT IS ON THE SCREEN --------------------------------
// The paint above MEASURES. What follows is what turns a measurement into a
// statement about the screen, and it is the whole of the 板 275 fix: the
// defects were all one cause - app.hlCount was a record of "the last paint of
// each uid" that the footer and the badge read as "what is on screen now".
//
// THE RULE (Fable, 板 275 R1): the truth about "what is on the screen in this
// draw pass" is the STAMPED SET, and every surface reads it. Nothing derives
// that from the compare MODE, because the mode cannot see hold-B or blink - it
// was a mode test that put the badge and the footer on opposite sides of one
// frame twice over.
//
// WHY THE STAMP IS AT THE DRAW AND NOT AT THE PAINT. Two reasons, in opposite
// directions, and each one alone is fatal to a paint-time stamp:
//   - the paint is LAZY. drawImageOnly rebuilds a texture only when texDirty,
//     so the pass after arming reuses a texture that still carries the
//     magenta. A paint stamp would be one pass old and the footer would say
//     "not painted yet" over visible paint - the feature's own forbidden
//     failure, silence over colour. (Pinned: T14b "a pass that only DRAWS".)
//   - the paint also runs where nothing is on screen. exportDocRGBA and
//     pumpVideoExport call renderDocRGBA for documents that are not drawn (a
//     video export walks a whole stack), so a paint stamp would have the
//     footer report whichever frame the encoder just consumed.
// So the canvas - the only code that knows what it put in front of the user -
// says so, right after it has committed the pixels.
static void histHlShown(const ImageDoc& im) {
    app.hlShown[im.uid] = app.drawPass;
}
// Did this document's pixels go on screen in the pass being drawn? app.drawPass
// starts at 0 and is bumped at the head of every draw, so the first pass is 1
// and an absent or 0 stamp can never match.
static bool histHlIsShown(const ImageDoc* d) {
    if (!d || app.drawPass == 0) return false;
    auto it = app.hlShown.find(d->uid);
    return it != app.hlShown.end() && it->second == app.drawPass;
}
// The count for a document AS IT IS ON SCREEN IN THIS PASS, or null. SAME pass,
// no lag: drawCanvas runs before drawPanelHistogram in the frame body
// (core/main.cpp), and the canvas badge is emitted inside drawCanvas after
// every pane has been drawn - so the stamp is always written before either
// surface reads it. A one-pass lag would be wrong here, not merely stale: for
// one pass after a mode switch it would print the panes the PREVIOUS mode drew,
// which is the defect this is removing.
static const App::HlCount* histHlCountShown(const ImageDoc* d) {
    if (!app.highlight.on || !histHlIsShown(d)) return nullptr;
    auto it = app.hlCount.find(d->uid);
    return it == app.hlCount.end() ? nullptr : &it->second;
}
// Every pane on the screen in this pass, in slot order, with the letter it
// wears - A, B, then the lettered slots. The letters come from the same places
// the histogram panel's sides do (cur / cmpB / resolveSlots), so a pane cannot
// be called one thing by the badge and another by the footer.
struct HlShownPane { const ImageDoc* doc; std::string letter; };
static std::vector<HlShownPane> histHlShownPanes() {
    std::vector<HlShownPane> out;
    if (!app.highlight.on) return out;
    auto add = [&](const ImageDoc* d, const std::string& L) {
        if (!d || !histHlIsShown(d)) return;
        for (const HlShownPane& p : out) if (p.doc == d) return;   // wipe draws A once
        out.push_back({ d, L });
    };
    add(cur(), "A");
    add(cmpB(), "B");
    for (const ResolvedSlot& rs : resolveSlots()) add(rs.doc, slotName(rs.idx));
    return out;
}

// The interval, in words. ONE builder for the panel footer, the canvas badge
// and the export note, on abHistXLabel's rule: three surfaces must not be able
// to say three different things about one selection.
static std::string histHlRangeSaid(const std::string& dtype) {
    const App::HistHighlight& H = app.highlight;
    if (!H.on) return {};
    const std::string u = abValueUnit(dtype);
    char b[128];
    // The open cases are not decoration: they are what the END BARS mean, so
    // the sentence has to read the way the bar does.
    if (H.loOpen && H.hiOpen) snprintf(b, sizeof b, "all values");
    else if (H.loOpen)        snprintf(b, sizeof b, "< %.6g %s", (double)H.hi, u.c_str());
    else if (H.hiOpen)        snprintf(b, sizeof b, ">= %.6g %s", (double)H.lo, u.c_str());
    else snprintf(b, sizeof b, "%.6g..%.6g %s", (double)H.lo, (double)H.hi, u.c_str());
    std::string head = "highlight ";
    if (H.plane >= 0 && H.planeName[0]) head += std::string(H.planeName) + " ";
    return head + b;
}

// The COUNT half, built once and worn by both surfaces: the footer passes the
// region it is always measured over ("whole frame" - it is named EVERY time,
// because the panel header above may be saying "(selected ROI)" about the
// curves), the badge passes nothing and gets the short form.
static std::string histHlCountPhrase(const App::HlCount& C, const char* region) {
    char b[352];
    const std::string tail = region ? std::string(", ") + region : std::string();
    if (C.plane >= 0) {
        const double sh = C.fin[C.plane] ? 100.0 * (double)C.hit[C.plane] /
                                           (double)C.fin[C.plane] : 0.0;
        snprintf(b, sizeof b, "%zu px (%.2f%% of finite %s%s)",
                 C.hit[C.plane], sh, C.names[C.plane], tail.c_str());
        return b;
    }
    if (C.nSeries <= 1) {
        const double sh = C.fin[0] ? 100.0 * (double)C.hit[0] / (double)C.fin[0] : 0.0;
        snprintf(b, sizeof b, "%zu px (%.2f%% of finite pixels%s)",
                 C.hit[0], sh, tail.c_str());
        return b;
    }
    // A mosaiced frame under an "all" binding. The counts stay PER PLANE:
    // statistics are never mixed across planes anywhere else in this tree, and
    // one pooled percentage would be exactly that mixing.
    std::string s;
    for (int i = 0; i < C.nSeries; i++) {
        const double sh = C.fin[i] ? 100.0 * (double)C.hit[i] / (double)C.fin[i] : 0.0;
        char one[96];
        if (region) snprintf(one, sizeof one, "%s%s %zu (%.2f%%)",
                             i ? " | " : "", C.names[i], C.hit[i], sh);
        else        snprintf(one, sizeof one, "%s%s %zu",
                             i ? " | " : "", C.names[i], C.hit[i]);
        s += one;
    }
    return s + " px" + (region ? std::string("  (") + region + ")" : std::string());
}

// What ONE document answered, with its letter in front. Read from the paint,
// never re-derived: a second count wearing the same face is the trap. "" when
// this document's pixels are not on the screen in this pass - a letter that is
// not being drawn has no number to offer, whatever it offered last time.
static std::string histHlSideSaid(const ImageDoc* d, const std::string& letter) {
    const App::HlCount* Cp = histHlCountShown(d);
    if (!Cp) return {};
    const App::HlCount& C = *Cp;
    if (!C.painted) return letter + ": " + C.why;
    return letter + ": " + histHlCountPhrase(C, "whole frame");
}

// WHY a document has no number in this pass - three words, built in one place
// so the footer's row and the canvas badge cannot describe one frame two ways
// (板 275 DEFECT(1), and R1: one truth about what is on screen).
//
// Read the STAMPED SET first, never the mode. If some other pane is up, the
// answer is simply that this one is not - and that is the whole of the hold-B
// and blink case, where the compare mode says "difference" while the canvas is
// showing B with the magenta on it.
// `anyShown` is `!histHlShownPanes().empty()`, passed IN rather than asked for
// here: both callers need the pane list anyway, it is the one truth about the
// pass, and resolveSlots inside it walks app.images per slot - which the footer
// would pay for once per ROW. Passing it also states at the call site that every
// row of one frame is answered against ONE reading of the screen.
static std::string histHlNotShownWhy(const ImageDoc* d, bool anyShown) {
    if (anyShown) return "not on screen";
    // Nothing at all is up. Now the mode is the honest reason: the difference
    // view is on screen INSTEAD of the paint, and a stated limit is not a
    // defect.
    if (cmpDiffComposes()) return "not shown in difference view";
    // The texture rebuild is lazy, so in the pass a selection is armed nothing
    // has been measured yet. Asked of THIS document where there is one - and of
    // the map as a whole otherwise, which is why an export that painted some
    // unrelated document can make this read "not on screen" instead of "not
    // painted yet". That is a difference of precision in one phrase and nothing
    // else; Fable ruled it left alone (板 275, 据え置き).
    const bool measured = d ? app.hlCount.count(d->uid) > 0 : !app.hlCount.empty();
    return measured ? "not on screen" : "not painted yet";
}

// The canvas badge: A's summary, short. It exists because the panel that made
// the selection can be CLOSED while the paint is still on the pixels, and a
// lens that paints in silence is the one failure this feature must not ship.
// It speaks about THE PANES THAT WERE DRAWN (板 275 R1), never about the compare
// mode. Three cases, and they cover hold-B, blink, the dimension mismatch and
// the difference view with one rule:
//   one pane up   - its number, and its LETTER when that pane is not A
//   several up    - the interval alone; the per-letter numbers are the footer's
//                   rows, and a badge that picked one of several panes to speak
//                   for would be choosing silently
//   none up       - the interval and the same reason word the footer's rows use
// The earlier version tested app.compareMode and so said "not shown in
// difference view" over a frame that was showing the paint - twice: at a
// dimension mismatch (DEFECT(2)) and again whenever hold-B or blink put B on
// screen in difference mode.
static std::string histHlBadgeSaid() {
    if (!app.highlight.on) return {};
    ImageDoc* a = cur();
    const std::string head = histHlRangeSaid(a ? a->dtype : std::string());
    const std::vector<HlShownPane> up = histHlShownPanes();
    if (up.empty()) return "highlight armed - " + histHlNotShownWhy(a, false);
    if (up.size() > 1) return head;
    const App::HlCount* Cp = histHlCountShown(up[0].doc);
    if (!Cp) return head;
    // Naming the pane when it is not A is the point: the badge used to describe
    // A while blink or hold-B had B on the screen, so the number on screen
    // belonged to a picture nobody was looking at.
    const std::string who = up[0].letter == "A" ? std::string()
                                                : "  -  " + up[0].letter;
    if (!Cp->painted) return head + who + ": " + Cp->why;
    return head + who + ": " + histHlCountPhrase(*Cp, nullptr);
}

// ---- the display mapping: ONE pixel value -> the numbers the user sees -------
// Three numbers belong to one sample under the cursor (issue #292, and
// docs/guides/manual.md's Pixel section names them):
//
//   生値  raw     the sample itself, formatted by fmtVal
//   表示値 x      (v - black) * inv, NOT clamped. Out of range stays out of range:
//                 -0.0312 or 1.2041 says HOW FAR outside the display range the
//                 sample is, which is the whole value of the column. xOf().
//   画面値 screen  the 8-bit byte rebuildTexture writes INTO THIS DOCUMENT'S
//                 texture: clamp, gamma, round. byteOf(). A NaN sample is 0 -
//                 black in gray, the colormap's first colour with a LUT (the
//                 byte is then the LUT index); +-inf are the clamp ends, 255 / 0.
//                 It is the hovered sample put through the mapping, not the
//                 colour of the screen pixel: the Pixel table reads A, so where
//                 a wipe / flip / difference view has B or A-B on screen it is
//                 still A's byte, and a pixel the value highlight painted shows
//                 the overlay colour, not this byte (issue #297 ruling 1; the
//                 status bar reads B only when the cursor is in B's pane of a
//                 split / tiled compare).
//
// byteOf is the ONLY spelling of pixel -> byte. The texture loop below, the
// Inspector's Pixel table and the status bar all call it; the PNG and video
// exports reach it through renderDocRGBA. Two spellings is how two surfaces
// come to disagree about one pixel - one frame late or one rounding apart - so
// a second (x * 255.0f + 0.5f) for a PIXEL'S display value anywhere else is the
// defect, not a shortcut. What is not a second spelling: the A-B difference
// image quantizes a DIFFERENCE through its own gain and its own colour ramp
// (diffRamp, which the colour bar shares), the histogram bins the RAW value
// on its own DN grid, and the value highlight tests the RAW value - different
// quantities, not this one re-derived.
//
// Where the line is drawn for the branches that do not paint gray: CFA colorize
// and the 2-channel layout put the SAME byte into some output channels and
// black into the others (r = c == 0 ? src : black), and a display LUT turns the
// byte into an RGB triple by table. The Pixel table's rows are INPUT channel
// samples, so the screen value of a row is byteOf(sample) - the gray mapping of
// that sample - and never the colorized RGB, because the row means "this
// sample's value", not "this pixel's colour". With a LUT the byte is the LUT's
// INDEX, and the column header says so ("screen idx", see `colormap` below).
struct DisplayMap {
    float black = 0, inv = 1;
    bool doGamma = false;
    const float* gammaLut = nullptr;   // sqrt-domain table, 1025 entries; set when doGamma
    const uint8_t* colormap = nullptr; // display plugin LUT (RGB triples), or null = gray
    // CFA colorize (1ch, CFA, colorize on): each pixel goes to its colour
    // channel. Decided here once; renderDocRGBA reads it and the colormap
    // condition below is "not this".
    bool cfaColor = false;
    float xOf(float v) const { return (v - black) * inv; }
    uint8_t byteOf(float v) const {
        float x = std::clamp(xOf(v), 0.0f, 1.0f);
        // A NaN sample is screen value 0 (issue #296): black in gray, the
        // colormap's first colour with a LUT. std::clamp passes NaN
        // through (every comparison with it is false), and both casts below
        // are then undefined: (int)NaN is INT_MIN on x86-64, so gammaLut[i]
        // read 8 GB before the table and the viewer died on the first NaN pixel
        // at any gamma other than 1; at gamma 1 the byte happened to be 0. The
        // gate makes 0 the contract rather than the accident. +-inf need no
        // gate: with a finite, non-zero inv (displayMapOf guarantees one) the
        // clamp lands them on 1 / 0, i.e. 255 / 0, and --hover-selftest
        // asserts all three at gamma 1.0 and 2.2 and at a range too wide for
        // a float.
        if (std::isnan(x)) x = 0.0f;
        if (doGamma) {
            float f = sqrtf(x) * 1024.0f;
            int i = std::min((int)f, 1023);
            x = gammaLut[i] + (gammaLut[i + 1] - gammaLut[i]) * (f - i);
        }
        return (uint8_t)(x * 255.0f + 0.5f);
    }
};
// Gamma through a table instead of 36 million powf() calls at 12 Mpx (235 ms
// -> 76 ms measured), which is what makes dragging the range slider usable at
// gamma 2.2. The table is in the SQRT domain: x^(1/g) is vertical at x=0, so
// interpolating it there is worth 3 output codes of error, while the same
// table over sqrt(x) is nearly straight and lands within 0.001 of exact.
// Rebuilt only when the gamma changes; one table for the whole app.
static const float* displayGammaTable(float gamma) {
    static float lut[1025];
    static float lutFor = -1;
    if (lutFor != gamma) {
        const float invGamma = 1.0f / gamma;
        for (int i = 0; i <= 1024; i++) lut[i] = powf(i / 1024.0f, 2.0f * invGamma);
        lutFor = gamma;
    }
    return lut;
}
// `v` = the view `im` is drawn in (#304); null = the screen's, comparedSides().
static DisplayMap displayMapOf(const ImageDoc& im, const ViewSides* v = nullptr) {
    DisplayMap M;
    float rangeHi = 0;
    displayRangeFor(im, v ? *v : rangeReadsView() ? comparedSides() : ViewSides(),
                    M.black, rangeHi);
    // A range too wide for a float (issue #297 item 10): black -3e38 / white
    // 3e38 is legal, its float width is +inf, and inv = 1/inf = 0 turned
    // xOf(+inf) into inf * 0 = NaN, i.e. screen 0 instead of 255. ONLY that
    // case leaves the float expression: for a finite float width inv is
    // exactly what it always was, because the double 1/width differs from it
    // by an ulp whenever the float subtraction is inexact, and an ulp of inv
    // moves bytes at rounding edges (black 0.1 / white 0.9, v 0.107843138:
    // 3 -> 2; --hover-selftest T12 pins both). A non-finite float width is
    // taken in double, where two finite ends always give a finite width; an
    // end that is itself non-finite is held at 2 * FLT_MAX, the widest finite
    // range two floats can span, so inv is never 0.
    const float wf = rangeHi - M.black;
    if (std::isfinite(wf)) {
        M.inv = 1.0f / std::max(wf, 1e-20f);
    } else {
        double width = (double)rangeHi - (double)M.black;
        if (!std::isfinite(width)) width = 2.0 * (double)FLT_MAX;
        M.inv = (float)(1.0 / width);
    }
    // Custom values remain Custom even when close to 1.0. Only the exact
    // linear preset bypasses gamma; otherwise a value such as 1.0005 must
    // affect the view as entered.
    M.doGamma = displayGammaNeedsTransform(app.dispGamma);
    if (M.doGamma) M.gammaLut = displayGammaTable(app.dispGamma);
    // display plugin colormap: 1ch only, and CFA colorize wins over it
    M.cfaColor = im.ch == 1 && im.cfa != 0 && im.cfaColorize;
    if (im.ch == 1 && !M.cfaColor && im.displayLut >= 0 &&
        im.displayLut < (int)plugin_host::displays().size())
        M.colormap = plugin_host::displays()[im.displayLut].lut.data();
    return M;
}

// upload/normalize into RGBA8 texture
// float pixels -> display RGBA, exactly as the screen shows them (range, gamma,
// colormap, CFA colorize). Split out of rebuildTexture so that EXPORTING a view
// runs the same code: a picture pasted into a report that does not match the
// screen is worse than no picture.
// `v` is the VIEW the pixels are drawn in, which decides their display range
// (#304): null is the screen's view, and an export passes the view the picture
// would be on screen in - frame k of a stack video passes viewSidesFor(frame k).
static void renderDocRGBA(ImageDoc& im, std::vector<uint8_t>& rgba,
                          const ViewSides* v = nullptr) {
    rgba.resize((size_t)im.w * im.h * 4);
    // A frame with a shape and no pixels - a video stack's frame that is not
    // decoded at this instant (#335) - draws as the canvas grey rather than
    // reading past an empty buffer. It is on screen for at most the frame
    // between a step and its decode.
    if (im.px().size() < (size_t)im.w * im.h * im.ch) {
        for (size_t p = 0; p < rgba.size(); p += 4) {
            rgba[p] = rgba[p + 1] = rgba[p + 2] = 40; rgba[p + 3] = 255;
        }
        return;
    }
    const DisplayMap M = displayMapOf(im, v);
    const float ib = M.black;
    const uint8_t* lut = M.colormap;
    int px = 0, py = 0;
    for (size_t p = 0; p < (size_t)im.w * im.h; p++, px++) {
        if (px == im.w) { px = 0; py++; }
        const float* src = &im.px()[p * im.ch];
        float r, g, b;
        if (lut) {
            const int idx = M.byteOf(src[0]);
            rgba[p * 4 + 0] = lut[idx * 3];
            rgba[p * 4 + 1] = lut[idx * 3 + 1];
            rgba[p * 4 + 2] = lut[idx * 3 + 2];
            rgba[p * 4 + 3] = 255;
            continue;
        }
        if (M.cfaColor) {
            // running x/y instead of p%w and p/w: a 64-bit div+mod per pixel is
            // ~40% of this loop at 12 Mpx
            int c = cfaChannelAt(im, px, py);
            r = c == 0 ? src[0] : ib;
            g = (c == 1 || c == 2) ? src[0] : ib;
            b = c == 3 ? src[0] : ib;
        }
        else if (im.ch == 1) { r = g = b = src[0]; }
        else if (im.ch == 2) { r = src[0]; g = src[1]; b = ib; }
        else                 { r = src[0]; g = src[1]; b = src[2]; }
        rgba[p * 4 + 0] = M.byteOf(r);
        rgba[p * 4 + 1] = M.byteOf(g);
        rgba[p * 4 + 2] = M.byteOf(b);
        rgba[p * 4 + 3] = 255;
    }
    // The value highlight goes HERE and nowhere else. This is the one place a
    // pixel becomes RGBA, so the screen, the view export and every thumbnail
    // agree by CONSTRUCTION rather than by three implementations happening to
    // agree - which is the same contract the comment above this function
    // states for the range, the gamma and the colormap. Note what follows from
    // that: the interval is tested against the RAW value, so it does not follow
    // the display range or the gamma. That is the intended behaviour, not an
    // oversight - what was selected is a value, not a brightness.
    histHlPaint(im, rgba);
}

static void rebuildTexture(ImageDoc& im) {
    // One scratch buffer for the whole app: a 12 Mpx image is a 48 MB allocation,
    // and this runs on every range/gamma/LUT change.
    static std::vector<uint8_t> rgba;
    im.texBlack = effBlack(im); im.texWhite = effWhite(im);
    renderDocRGBA(im, rgba);
    if (!im.tex) glGenTextures(1, &im.tex);
    touchTex(im);
    glBindTexture(GL_TEXTURE_2D, im.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, im.w, im.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, im.texNearest ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, im.texNearest ? GL_NEAREST : GL_LINEAR);
    im.texDirty = false;
}
