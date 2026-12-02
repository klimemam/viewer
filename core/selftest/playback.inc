// core/main.cpp から #include される断片。単独ではコンパイルしない。担当: ImageView/compare
// ---- --playback-selftest: a stack plays like a video (issue #334) -----------
//
// The state machine of core/app/playback.inc against an INJECTED clock
// (g_playClock), so every assertion is about which frame is on screen at which
// instant, with no window and no wall clock:
//
//   Y1  forward steps one frame per period; with loop on it wraps to frame 1
//   Y2  loop off stops on the last frame (and on the first, backward)
//   Y3  backward steps down and wraps to the last frame
//   Y4  Left / Right (gotoFrame) and a drag on the scrub bar (scrubTake) stop
//       it; play on the last frame starts again from the first
//   Y5  the rate is kept: one injected second at 30 fps is exactly 30 frames
//   Y6  a slow draw makes the playback LATE, never short: one frame per tick,
//       none skipped, and `slow: N fps` says the rate it really achieved
//   Y7  in a comparison, B follows A's frame number at every played step
//   Y8  Space: a tap plays / pauses, Shift+Space plays backward, a Space+drag
//       (the pan) does neither, and in a blink comparison Space is the A/B
//       toggle it always was - it never starts a playback there
//   Y9  a frame still on its way (a queued remote fetch) is WAITED for, the
//       read-ahead moves it to the head of the queue, and a frame nothing is
//       fetching is stepped over the way Left / Right step over it
//   Y10 a y4m header's F is the stack's default rate (25, 30000/1001); no F
//       is 30; the stack video export's rate defaults to the playback rate
//   Y11 the chosen rate and loop go round a session; untouched stacks write
//       no seqplay line
//
// NOGL. The documents are built in memory (Y1-Y9) or written as y4m into the
// per-test TMP (Y10-Y11); everything borrowed is put back at the end.
if (g_playbackSelftest) {
    bool ok = true;
    auto check = [&](bool cond, const char* what) {
        fprintf(stderr, "playbackselftest: %-74s %s\n", what, cond ? "PASS" : "FAIL");
        if (!cond) ok = false;
    };
    const int saveCompare = app.compareMode;
    const float saveVideoFps = app.videoFps;
    closeAll();

    // A stack of n frames, frame k's one pixel = base + k, so the picture names
    // its own frame.
    auto mkStack = [](const char* nm, int n, float base) {
        App::SeqInfo si;
        si.id = app.nextSeqId++;
        si.name = nm;
        app.seqs.push_back(si);
        for (int k = 0; k < n; k++) {
            auto d = std::make_unique<ImageDoc>();
            d->name = std::string(nm) + "_" + std::to_string(k);
            d->src->w = 2; d->src->h = 2; d->src->ch = 1;
            d->src->dtype = "f32";
            d->src->data.assign(4, base + (float)k);
            d->syncMirrors();
            d->uid = app.nextUid++;
            d->seqId = si.id;
            d->seqIndex = k;
            app.images.push_back(std::move(d));
        }
        app.imagesRev++;
        return si.id;
    };
    auto ord = []() { return cur() ? cur()->seqIndex : -1; };
    auto frameAt = [](int seqId, int k) {
        for (int i = 0; i < (int)app.images.size(); i++)
            if (app.images[i]->seqId == seqId && app.images[i]->seqIndex == k) return i;
        return -1;
    };
    // tick the playback at injected time t
    auto tickAt = [](double t) { g_playClock = t; playTick(); };

    const int A = mkStack("pbA", 5, 100.0f);
    seqInfo(A)->playFps = 10;            // period 0.1 s

    // ---- Y1: forward, one frame per period, wraps with loop on -------------
    {
        selectImage(frameAt(A, 0));
        g_playClock = 100.0;
        const bool started = playStart(1);
        tickAt(100.05);
        const bool early = ord() == 0;
        std::vector<int> seen;
        for (int k = 1; k <= 6; k++) { tickAt(100.0 + 0.1 * k + 1e-9); seen.push_back(ord()); }
        fprintf(stderr, "playbackselftest: Y1 seen %d %d %d %d %d %d\n",
                seen[0], seen[1], seen[2], seen[3], seen[4], seen[5]);
        check(started && playing() && early,
              "Y1 play starts; nothing moves before the first period is up");
        check(seen == std::vector<int>({ 1, 2, 3, 4, 0, 1 }),
              "Y1 one frame per period, 1 2 3 4, then loop wraps to frame 1 (0) and on");
        playStop();
    }
    // ---- Y2: loop off stops at the end, either way -------------------------
    {
        seqInfo(A)->playLoop = false;
        selectImage(frameAt(A, 2));
        g_playClock = 200.0;
        playStart(1);
        tickAt(200.1 + 1e-9); tickAt(200.2 + 1e-9);
        const bool atEnd = ord() == 4 && playing();
        tickAt(200.3 + 1e-9);
        check(atEnd && ord() == 4 && !playing(),
              "Y2 loop off: plays to the last frame and stops there");
        selectImage(frameAt(A, 1));
        g_playClock = 210.0;
        playStart(-1);
        tickAt(210.1 + 1e-9);
        const bool atStart = ord() == 0 && playing();
        tickAt(210.2 + 1e-9);
        check(atStart && ord() == 0 && !playing(),
              "Y2 loop off, backward: plays to the first frame and stops there");
        seqInfo(A)->playLoop = true;
        playStop();                       // each group starts from a stop
    }
    // ---- Y3: backward, wraps to the last frame ------------------------------
    {
        selectImage(frameAt(A, 1));
        g_playClock = 300.0;
        playStart(-1);
        std::vector<int> seen;
        for (int k = 1; k <= 3; k++) { tickAt(300.0 + 0.1 * k + 1e-9); seen.push_back(ord()); }
        check(app.play.dir == -1 && seen == std::vector<int>({ 0, 4, 3 }),
              "Y3 backward: 0, then loop wraps to the last frame, 4, 3");
        // Shift+Space's verb while backward pauses; Space's verb pauses too
        playToggleBackward();
        check(!playing(), "Y3 the backward verb pauses a backward play");
    }
    // ---- Y4: what stops it --------------------------------------------------
    {
        selectImage(frameAt(A, 1));
        g_playClock = 400.0;
        playStart(1);
        gotoFrame(1);                     // Right
        check(!playing() && ord() == 2, "Y4 Right stops the playback, then steps one frame");
        playStart(1);
        gotoFrame(-1);                    // Left
        check(!playing() && ord() == 1, "Y4 Left stops the playback, then steps one frame");
        playStart(1);
        scrubTake(frameAt(A, 3));         // the scrub bar's drag
        check(!playing() && app.pendingSelect == frameAt(A, 3),
              "Y4 a drag on the scrub bar stops it and files the frame it lands on");
        app.pendingSelect = -1;
        playStart(1);
        scrubTake(-1);                    // held without moving
        check(!playing(), "Y4 ...a scrub bar held without moving stops it too");
        selectImage(frameAt(A, 4));
        g_playClock = 410.0;
        playStart(1);
        check(playing() && ord() == 0, "Y4 play on the last frame starts again at the first");
        playStop();
    }
    // ---- Y5: the rate is kept -----------------------------------------------
    {
        seqInfo(A)->playFps = 30;
        selectImage(frameAt(A, 0));
        g_playClock = 500.0;
        playStart(1);
        int steps = 0, prev = ord();
        bool slowSaid = false;
        for (int ms = 1; ms <= 1000; ms++) {
            tickAt(500.0 + ms * 0.001 + 1e-9);
            if (ord() != prev) { steps++; prev = ord(); }
            if (app.play.slowFps > 0) slowSaid = true;
        }
        fprintf(stderr, "playbackselftest: Y5 %d steps in 1 s at 30 fps\n", steps);
        check(steps == 30, "Y5 one injected second at 30 fps shows exactly 30 frames");
        check(!slowSaid, "Y5 ...and a draw that keeps up is never called slow");
        playStop();
    }
    // ---- Y6: slow draws are late, never short --------------------------------
    {
        selectImage(frameAt(A, 0));
        g_playClock = 600.0;
        playStart(1);
        const double tickDt = 2.0 / 30.0;        // the draw takes two periods
        bool oneEach = true;
        int prev = ord();
        for (int k = 1; k <= 20; k++) {
            tickAt(600.0 + k * tickDt);
            if (ord() != (prev + 1) % 5) oneEach = false;
            prev = ord();
        }
        fprintf(stderr, "playbackselftest: Y6 slowFps=%.3f\n", app.play.slowFps);
        check(oneEach, "Y6 a draw at half the rate still shows EVERY frame, one per draw");
        check(app.play.slowFps > 14.0 && app.play.slowFps < 16.0,
              "Y6 ...and says slow: 15 fps, the rate it really achieved");
        // the same draw speed with a whole second of stall: still one frame
        const int before = ord();
        tickAt(600.0 + 20 * tickDt + 1.0);
        check(ord() == (before + 1) % 5, "Y6 a one-second stall is followed by ONE frame, not 30");
        playStop();
        check(app.play.slowFps == 0, "Y6 stopping clears the slow note");
    }
    // ---- Y7: B follows A's frame number --------------------------------------
    {
        const int B = mkStack("pbB", 5, 500.0f);
        seqInfo(A)->playFps = 10;
        selectImage(frameAt(A, 0));
        app.compareBUid = app.images[(size_t)frameAt(B, 0)]->uid;
        app.compareMode = App::CmpWipe;
        g_playClock = 700.0;
        playStart(1);
        bool follows = true;
        for (int k = 1; k <= 6; k++) {
            tickAt(700.0 + 0.1 * k + 1e-9);
            ImageDoc* b = cmpB();
            if (!b || b->seqId != B || b->seqIndex != ord()) follows = false;
        }
        check(follows, "Y7 while A plays, B is on A's frame number at every step");
        playStop();
        // ---- Y8: Space -------------------------------------------------------
        // blink: Space is the A/B toggle, on press, and never plays
        app.compareMode = App::CmpFlip;
        const bool showB0 = app.flipShowB;
        playSpaceKey(true, false, true, false, false);
        const bool flipped = app.flipShowB != showB0;
        playSpaceKey(false, true, false, false, false);
        check(flipped && !playing(), "Y8 blink: Space toggles A/B and does not play");
        playSpaceKey(true, false, true, true, false);
        playSpaceKey(false, true, false, true, false);
        check(!playing() && app.flipShowB != showB0,
              "Y8 blink: Shift+Space does not play either, and leaves A/B as it was");
        app.compareMode = App::CmpWipe;
        // anything else: a tap plays / pauses
        playSpaceKey(true, false, true, false, false);
        const bool notOnPress = !playing();
        playSpaceKey(false, true, false, false, false);
        check(notOnPress && app.play.dir == 1, "Y8 a Space tap plays forward (on release)");
        playSpaceKey(true, false, true, false, false);
        playSpaceKey(false, true, false, false, false);
        check(!playing(), "Y8 a second tap pauses");
        playSpaceKey(true, false, true, true, false);
        playSpaceKey(false, true, false, true, false);
        check(app.play.dir == -1, "Y8 Shift+Space plays backward");
        playStop();
        playSpaceKey(true, false, true, false, false);
        playSpaceKey(false, false, true, false, true);   // a button goes down: the pan
        playSpaceKey(false, true, false, false, false);
        check(!playing(), "Y8 Space+drag pans and does not play");
        app.compareMode = App::CmpOff;
        app.compareBUid = 0;
    }
    // ---- Y9: a frame on its way is waited for --------------------------------
    {
        // frame 5 of a 7-frame stack is not here; 6 is not here and not coming
        App::SeqInfo* si = seqInfo(A);
        si->expectedFrames = 7;
        si->playFps = 10;
        selectImage(frameAt(A, 4));
        const int savePending = app.rfPending.load();
        {
            std::lock_guard<std::mutex> lk(app.rfMtx);
            App::RFetchJob other; other.seqId = 999; other.seqIndex = 0;
            App::RFetchJob mine;  mine.seqId = A;    mine.seqIndex = 5;
            app.rfQueue.push_back(other);
            app.rfQueue.push_back(mine);
        }
        app.rfPending = savePending + 2;
        g_playClock = 900.0;
        playStart(1);
        tickAt(900.1 + 1e-9);
        bool front = false;
        {
            std::lock_guard<std::mutex> lk(app.rfMtx);
            front = !app.rfQueue.empty() && app.rfQueue.front().seqId == A &&
                    app.rfQueue.front().seqIndex == 5;
        }
        check(ord() == 4 && app.play.waitOrd == 5 && playing(),
              "Y9 the next frame is on its way: playback waits on frame 5 (waiting for frame 6)");
        check(front, "Y9 ...and the read-ahead moved its fetch to the head of the queue");
        tickAt(901.0);
        check(ord() == 4 && app.play.waitOrd == 5, "Y9 ...for as long as it takes");
        // it lands
        {
            std::lock_guard<std::mutex> lk(app.rfMtx);
            app.rfQueue.clear();
        }
        app.rfPending = savePending;
        {
            auto d = std::make_unique<ImageDoc>();
            d->name = "pbA_5";
            d->src->w = 2; d->src->h = 2; d->src->ch = 1; d->src->dtype = "f32";
            d->src->data.assign(4, 105.0f);
            d->syncMirrors();
            d->uid = app.nextUid++;
            d->seqId = A; d->seqIndex = 5;
            app.images.push_back(std::move(d));
            app.imagesRev++;
        }
        tickAt(901.5);
        check(ord() == 5 && app.play.waitOrd < 0, "Y9 it lands, and is shown at once");
        tickAt(901.6 + 1e-9);
        check(ord() == 0, "Y9 frame 7 is absent and nothing fetches it: stepped over, to frame 1");
        playStop();
        si->expectedFrames = 0;
    }
    g_playClock = -1;
    closeAll();

    // ---- Y10: the y4m header's F -------------------------------------------
    const std::string dir = selftestScratch("playback");
    auto writeY4m = [&](const char* name, const char* fTag) {
        std::string hdr = std::string("YUV4MPEG2 W4 H2 ") + fTag + " Ip Cmono\n";
        std::string blob = hdr;
        for (int f = 0; f < 3; f++) {
            blob += "FRAME\n";
            for (int i = 0; i < 8; i++) blob += (char)(10 * f + i);
        }
        const std::string p = dir + "/" + name;
        std::ofstream f(pathFromUtf8(p), std::ios::binary);
        f.write(blob.data(), (std::streamsize)blob.size());
        return p;
    };
    auto rateOf = [&](const std::string& p) {
        closeAll();
        openPath(p);
        const ImageDoc* d = app.images.empty() ? nullptr : app.images[0].get();
        const App::SeqInfo* si = d ? seqInfo(d->seqId) : nullptr;
        return si ? stackPlayFps(si) : -1.0;
    };
    {
        const double r25 = rateOf(writeY4m("f25.y4m", "F25:1"));
        const double rNtsc = rateOf(writeY4m("fntsc.y4m", "F30000:1001"));
        const double rNone = rateOf(writeY4m("fnone.y4m", "A1:1"));
        const double rBad = rateOf(writeY4m("fbad.y4m", "F0:0"));
        fprintf(stderr, "playbackselftest: Y10 F25:1 -> %g, F30000:1001 -> %.6f, none -> %g, "
                        "F0:0 -> %g\n", r25, rNtsc, rNone, rBad);
        check(r25 == 25.0, "Y10 a y4m with F25:1 plays at 25 fps by default");
        check(std::fabs(rNtsc - 30000.0 / 1001.0) < 1e-9, "Y10 F30000:1001 is 29.97 fps");
        check(rNone == 30.0 && rBad == 30.0, "Y10 no F (or a meaningless one) is 30 fps");
        rateOf(dir + "/f25.y4m");
        app.videoFps = 7;
        if (cur()) askStackVideoExport(cur()->seqId);
        check(app.videoFps == 25.0f, "Y10 the stack video export's rate defaults to the playback rate");
        app.videoAskOpen = false;
    }
    // ---- Y11: the session --------------------------------------------------
    {
        rateOf(dir + "/f25.y4m");
        App::SeqInfo* si = cur() ? seqInfo(cur()->seqId) : nullptr;
        const std::string sess = dir + "/play.vsession";
        const std::string plain = dir + "/plain.vsession";
        bool wrote = false;
        if (si) {
            saveSession(plain, true);                 // untouched: no seqplay
            si->playFps = 12.5;
            si->playLoop = false;
            wrote = saveSession(sess, true);
        }
        auto fileHas = [](const std::string& p, const char* needle) {
            std::ifstream f(pathFromUtf8(p), std::ios::binary);
            std::string all((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            return all.find(needle) != std::string::npos;
        };
        check(wrote && fileHas(sess, "seqplay 12.5 0") && !fileHas(plain, "seqplay"),
              "Y11 a chosen rate / loop is written as seqplay; an untouched stack writes none");
        closeAll();
        const std::string lerr = loadSession(sess);
        const App::SeqInfo* back = cur() ? seqInfo(cur()->seqId) : nullptr;
        fprintf(stderr, "playbackselftest: Y11 err=\"%s\" fps=%g loop=%d\n", lerr.c_str(),
                back ? back->playFps : -1.0, back ? (int)back->playLoop : -1);
        check(lerr.empty() && back && back->playFps == 12.5 && !back->playLoop &&
                  stackPlayFps(back) == 12.5,
              "Y11 ...and comes back: 12.5 fps, loop off");
        closeAll();
        loadSession(plain);
        const App::SeqInfo* pl = cur() ? seqInfo(cur()->seqId) : nullptr;
        check(pl && pl->playFps == 0 && pl->playLoop && stackPlayFps(pl) == 25.0,
              "Y11 an untouched stack comes back untouched: the file's 25 fps, loop on");
    }

    closeAll();
    playStop();
    g_playClock = -1;
    app.compareMode = saveCompare;
    app.videoFps = saveVideoFps;
    fprintf(stderr, "playbackselftest: %s\n", ok ? "ALL PASS" : "FAILED");
    return ok ? 0 : 1;
}
