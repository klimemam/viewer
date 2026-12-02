// core/main.cpp から #include される断片。単独ではコンパイルしない。担当: ImageView/compare
// ---- playing a stack like a video (issue #334) -------------------------------
// Stop / play forward / play backward, at a frame rate, looping or not. The
// state is App::Playback (core/app/state.h, which also states the clock rule);
// this file is the state machine, the keys, and the remote "is it coming?".
//
// What a step IS: selectImage on the next frame - the call Left / Right end in
// (gotoFrame) - so every rule that follows a key step follows a played step:
// the per-frame range rule, B's follow-frame, the Temporal / Projection
// markers, the A/B step throttle. Nothing here draws or measures.
//
// What a step is NOT: gotoFrame itself. gotoFrame is the USER stepping, and a
// user step stops playback (ruling 3) - so playback must not call it.

// The clock, replaceable by a selftest (ruling: "inject the time"). < 0 = the
// wall clock.
static double g_playClock = -1;
static double playNow() { return g_playClock >= 0 ? g_playClock : nowSec(); }

static bool playing() { return app.play.dir != 0; }

static void playStop() {
    app.play.dir = 0;
    app.play.waitOrd = -1;
    app.play.stepN = 0;
    app.play.slowFps = 0;
}

// Restart the schedule at `now`: the next frame is one period from here.
static void playRebase(double now) {
    app.play.anchorT = now;
    app.play.steps = 0;
    app.play.stepN = 0;
    app.play.slowFps = 0;
}

// Is frame `ord` of `seqId` on its way here? A local stack still being read,
// or a remote frame queued, in flight, or landed and not yet integrated. A
// frame that is NOT coming is stepped over the way Left / Right step over it
// (they walk the resident frames); a frame that IS coming is waited for.
static bool playFrameComing(int seqId, int ord) {
    if (app.seqRunning && app.seqLoadingId == seqId) return true;
    if (app.rfPending.load() <= 0) return false;
    if (app.rfBusySeqId.load() == seqId && app.rfBusySeqIndex.load() == ord) return true;
    std::lock_guard<std::mutex> lk(app.rfMtx);
    for (const App::RFetchJob& j : app.rfQueue)
        if (j.seqId == seqId && j.seqIndex == ord) return true;
    for (const App::RFetchDone& d : app.rfDone)
        if (d.seqId == seqId && d.seqIndex == ord) return true;
    return false;
}

// Remote read-ahead while playing: the next PLAY_AHEAD frames in the playing
// direction move to the head of the fetch queue, nearest first, so the frames
// about to be shown are the ones on the wire - not whatever the open happened
// to enqueue first. Only jobs of this stack move; the rest keep their order.
static const int PLAY_AHEAD = 8;
static void playReadAhead(int seqId, int ord, int dir, int total) {
    if (app.rfPending.load() <= 0 || total < 2) return;
    std::lock_guard<std::mutex> lk(app.rfMtx);
    auto dist = [&](const App::RFetchJob& j) {
        if (j.seqId != seqId || j.low) return INT_MAX;
        int d = ((j.seqIndex - ord) * dir % total + total) % total;
        return d >= 1 && d <= PLAY_AHEAD ? d : INT_MAX;
    };
    bool any = false;
    for (const App::RFetchJob& j : app.rfQueue) if (dist(j) != INT_MAX) { any = true; break; }
    if (!any) return;
    std::stable_sort(app.rfQueue.begin(), app.rfQueue.end(),
                     [&](const App::RFetchJob& a, const App::RFetchJob& b) {
                         return dist(a) < dist(b);
                     });
}

// The ordinals of a stack: frame k is the document whose seqIndex is k. The
// TRUE length counts frames not here yet (expectedFrames), as the scrub bar does.
struct PlayFrames { std::vector<int> idxOfOrd; int total = 0; };
static PlayFrames playFramesOf(int seqId) {
    PlayFrames P;
    const std::vector<int> fr = framesOfSeq(seqId);
    int maxOrd = -1;
    for (int idx : fr) maxOrd = std::max(maxOrd, app.images[idx]->seqIndex);
    const App::SeqInfo* si = seqInfo(seqId);
    P.total = std::max({ (int)fr.size(), maxOrd + 1, si ? si->expectedFrames : 0 });
    P.idxOfOrd.assign((size_t)std::max(P.total, 0), -1);
    for (int idx : fr) {
        int o = app.images[idx]->seqIndex;
        if (o >= 0 && o < P.total) P.idxOfOrd[(size_t)o] = idx;
    }
    return P;
}

// Where the next step goes from frame `ord`: a document to show, a frame to
// wait for, or the end (not looping, and nothing further in this direction).
struct PlayNext { int idx = -1; int waitOrd = -1; bool end = false; };
static PlayNext playNextFrom(int seqId, const PlayFrames& P, int ord, int dir, bool loop) {
    PlayNext n;
    for (int k = 1; k <= P.total; k++) {
        int o = ord + dir * k;
        if (o < 0 || o >= P.total) {
            if (!loop) { n.end = true; return n; }
            o = ((o % P.total) + P.total) % P.total;
        }
        if (P.idxOfOrd[(size_t)o] >= 0) { n.idx = P.idxOfOrd[(size_t)o]; return n; }
        if (playFrameComing(seqId, o)) { n.waitOrd = o; return n; }
    }
    n.end = true;
    return n;
}

// Start playing the current stack in direction `dir`. Standing on the last
// frame (first, backwards), play begins at the other end: pressing play at
// the end means "play it", not "it is over".
static bool playStart(int dir) {
    ImageDoc* im = cur();
    if (!im || im->seqId == 0 || dir == 0) return false;
    const PlayFrames P = playFramesOf(im->seqId);
    int resident = 0;
    for (int idx : P.idxOfOrd) if (idx >= 0) resident++;
    if (P.total < 2 || resident < 2) return false;
    const bool wasPlaying = playing() && app.play.seqId == im->seqId;
    app.play.seqId = im->seqId;
    app.play.dir = dir;
    app.play.waitOrd = -1;
    if (wasPlaying) return true;       // a change of direction keeps the clock
    // the far end is the stack's TRUE last frame: a stack whose tail is still
    // arriving is not "at the end" on its last resident frame
    const int curOrd = im->seqIndex;
    if ((dir > 0 && curOrd >= P.total - 1) || (dir < 0 && curOrd <= 0)) {
        for (int o = 0; o < P.total; o++) {
            int oo = dir > 0 ? o : P.total - 1 - o;
            if (P.idxOfOrd[(size_t)oo] >= 0) { selectImage(P.idxOfOrd[(size_t)oo]); break; }
        }
    }
    playRebase(playNow());
    return true;
}

// The two verbs the keys and the buttons share. Play / pause: stop whatever
// is playing, else play forward. Backward: stop a backward play, else play
// backward (a forward play turns around).
static void playToggleForward() { if (playing()) playStop(); else playStart(1); }
static void playToggleBackward() { if (app.play.dir < 0) playStop(); else playStart(-1); }

// The canvas scrub bar, while it is dragged: the user has taken the frame, so
// playback stops (ruling 3), and the frame it lands on is FILED for the end
// of the frame (applyPendingSelect). -1 = the drag has not moved the frame.
static void scrubTake(int idx) {
    playStop();
    if (idx >= 0) app.pendingSelect = idx;
}

// The rate changed (the fps field): restart the schedule from now, or the
// next due time would be computed from the old period's anchor.
static void playRateChanged() { if (playing()) playRebase(playNow()); }

// When the next frame is due, for the main loop's wait. < 0 = no deadline (not
// playing, or waiting for a frame to arrive - that wakes the loop itself).
static double playNextDue() {
    if (!playing() || app.play.waitOrd >= 0) return -1;
    const double fps = stackPlayFps(seqInfo(app.play.seqId));
    return app.play.anchorT + (double)(app.play.steps + 1) / fps;
}

// One tick, once per frame BEFORE anything draws (so the whole frame describes
// one document, the pendingSelect invariant). At most ONE step per tick.
static void playTick() {
    if (!playing()) return;
    ImageDoc* im = cur();
    // the user went elsewhere - another stack, a lone image, a close
    if (!im || im->seqId != app.play.seqId) { playStop(); return; }
    const App::SeqInfo* si = seqInfo(app.play.seqId);
    if (!si) { playStop(); return; }
    const double fps = stackPlayFps(si);
    const double period = 1.0 / fps;
    const double now = playNow();
    const double due = app.play.anchorT + (double)(app.play.steps + 1) * period;
    if (now < due) return;
    const PlayFrames P = playFramesOf(app.play.seqId);
    const int ord = im->seqIndex;
    const PlayNext n = playNextFrom(app.play.seqId, P, ord, app.play.dir, si->playLoop);
    if (n.end) { playStop(); return; }
    if (n.waitOrd >= 0) {
        if (app.play.waitOrd != n.waitOrd) playReadAhead(app.play.seqId, ord, app.play.dir, P.total);
        app.play.waitOrd = n.waitOrd;
        return;
    }
    const bool waited = app.play.waitOrd >= 0;
    app.play.waitOrd = -1;
    selectImage(n.idx);
    // Late by a whole period or more (or just back from a wait): the anchor
    // moves here, so the next frame is one period from THIS one. No catch-up.
    if (waited || now - due >= period) {
        app.play.anchorT = now;
        app.play.steps = 0;
        if (waited) app.play.stepN = 0;
    } else {
        app.play.steps++;
    }
    // the achieved rate over the last steps
    const int CAP = (int)(sizeof app.play.stepT / sizeof app.play.stepT[0]);
    if (app.play.stepN == CAP) {
        for (int i = 1; i < CAP; i++) app.play.stepT[i - 1] = app.play.stepT[i];
        app.play.stepN--;
    }
    app.play.stepT[app.play.stepN++] = now;
    app.play.slowFps = 0;
    if (app.play.stepN >= 4) {
        const double span = app.play.stepT[app.play.stepN - 1] - app.play.stepT[0];
        const double got = span > 0 ? (app.play.stepN - 1) / span : fps;
        if (got < 0.9 * fps) app.play.slowFps = got;
    }
    playReadAhead(app.play.seqId, app.images[n.idx]->seqIndex, app.play.dir, P.total);
}

// Space and Shift+Space (ruling 3), fed the key's edges by the frame body.
//   blink comparison: Space is the A/B toggle, ON PRESS, exactly as it always
//                     was - and Shift+Space does nothing there either, so a
//                     blink never starts a playback from the keyboard.
//   otherwise:        a TAP plays / pauses (Shift: backward). It acts on the
//                     RELEASE, and only if no mouse button went down while it
//                     was held: Space+drag is the canvas pan, and a pan must
//                     not also start a video.
static void playSpaceKey(bool pressed, bool released, bool held, bool shift, bool mouseDown) {
    App::Playback& p = app.play;
    if (pressed) {
        if (app.compareMode == App::CmpFlip && cmpB()) {
            p.spaceArmed = false;
            if (!shift) {
                app.flipShowB = !app.flipShowB;
                app.flipNext = ImGui::GetTime() + std::max(app.flipPeriod, 0.05f);
            }
            return;
        }
        p.spaceArmed = true;
        p.spaceShift = shift;
        p.spaceDragged = mouseDown;
        return;
    }
    if (!p.spaceArmed) return;
    if (mouseDown) p.spaceDragged = true;
    if (released) {
        p.spaceArmed = false;
        if (p.spaceDragged) return;
        if (p.spaceShift) playToggleBackward();
        else playToggleForward();
        return;
    }
    if (!held) p.spaceArmed = false;   // released where we could not see it
}
