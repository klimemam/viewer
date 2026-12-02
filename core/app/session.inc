// core/main.cpp から #include される断片。単独ではコンパイルしない。担当: session/prefs
static bool openRemote(const std::string& url, bool asPreview, int frame, int npyRead,
                       const rp::RawWire* rw, const remote::KeyedRef* kd,
                       const std::string& member);   // fwd (defaults: first decl)
static bool openRemoteNpz(const std::string& url, const std::string& onlyMember,
                          bool reuseExisting);
static void openRemoteStack(const std::string& host, const std::vector<std::string>& files,
                            const std::string& name, int port, int token);   // defaults: first decl
// Run a reader ON THE PEER and open what it made (#180 stage 2). Declared here
// because a session restore is one of its two callers - the memo, and only the
// memo, reopens a remote reader's document (stage 4, and #179 ruling C).
static std::string openRemoteWithReader(const std::string& url, const std::string& specIn);
// the two halves of restoring a REMOTE folder stack: ask the peer which files
// are its siblings, then build the stack around the frame that is already open
static bool remoteSequenceSiblings(const std::string& url,
                                   std::vector<std::string>& filesOut,
                                   std::string& nameOut, std::string& err);
static int attachRemoteStack(ImageDoc* first, const std::string& host,
                             const std::vector<std::string>& files,
                             const std::string& name, int port, int token);
// (makeRemoteUrl: extern since P7, declared in core/browse/host.h - which the
// spine includes before this fragment - so no local redeclaration here.)
// ---------------------------------------------------------------- session save/load
// (sequence helpers are defined further down; sessions can restore a stack)
static std::vector<std::string> findSequenceSiblings(const std::string& path,
                                                     std::string& patternOut);
static void startSequenceLoad(int imageIdx, const std::vector<std::string>& files,
                              const std::string& pattern);
static void stopSequenceLoader();
static std::vector<int> framesOfSeq(int seqId);
static bool seqReadyPending();          // fwd (sequence.inc): framerange waits on it
static App::SeqInfo* seqInfo(int id);   // never held across an open/close: the
                                        // rule is over its definition, sequence.inc
static void selectImage(int idx);
// Plain line-based text format (.vsession): view state + per-image reload recipes.
// Rendering is separate from writing so the crash handler can keep a pre-rendered
// copy and never has to build one while the process is already dying.
// Fills *repOut (LossKind / SessionReport, board row 126) with what this file
// could NOT carry. It used to be four int* out-parameters and four stderr lines,
// which is why "what did that save lose?" had no answer a caller could ask: the
// series numbers came back to saveSession, the derived/average/detrend numbers
// went to stderr and nowhere else, and neither said WHICH. The counters below
// are all still counted - they are just counted into one typed report, and the
// one sentence about it is said by the caller (saveSession), once.
static void writeSessionTo(std::ostream& f, SessionReport* repOut = nullptr) {
    SessionReport local;
    SessionReport& rep = repOut ? *repOut : local;
    f << "viewer-session 1\n";
    f << std::setprecision(9);        // 6 digits silently rounded measured values
    f << "gamma " << displayGammaText(app.dispGamma) << "\n";
    f << "grid " << (app.showGrid ? 1 : 0) << "\n";
    f << "zoom " << app.view.zoom << "\n";
    f << "center " << app.view.center.x << " " << app.view.center.y << "\n";
    // One image line per stack means saved-line order != app.images order, and a
    // restored stack expands to N frames, so a raw index cannot survive. Save the
    // ordinal of the line that carries the current image instead.
    // A stack contributes exactly one line: the frame it was left on.
    auto isSavedLine = [&](const ImageDoc* d) {
        // A preview is a look, not an open: it is not in the session, and
        // writing one must not turn it into an open. The autosave runs a few
        // seconds after any change and used to promote the preview first, so a
        // frame the user had merely clicked appeared under the batch by itself.
        if (d->preview) return false;
        if (d->src->path.empty()) return false;
        if (d->seqId == 0) return true;
        int rep = -1;
        if (App::SeqInfo* si = seqInfo(d->seqId))
            if (si->lastImageIdx >= 0 && si->lastImageIdx < (int)app.images.size() &&
                app.images[si->lastImageIdx]->seqId == d->seqId)
                rep = si->lastImageIdx;
        if (rep < 0) {                              // never navigated: first frame
            std::vector<int> fr = framesOfSeq(d->seqId);
            if (!fr.empty()) rep = fr.front();
        }
        return rep >= 0 && app.images[rep].get() == d;
    };
    auto savedLineOf = [&](const ImageDoc* d) {
        int ord = 0;
        for (const auto& o : app.images) {
            if (!isSavedLine(o.get())) continue;
            // the current image may not be its stack's saved frame, but it lands
            // on that stack's line either way
            if (o.get() == d || (d->seqId != 0 && o->seqId == d->seqId)) return ord;
            ord++;
        }
        return 0;
    };
    f << "current " << (cur() ? savedLineOf(cur()) : 0) << "\n";
    // display state that lives outside the per-image range
    f << "linkrange " << (app.linkRange ? 1 : 0) << " " << app.linkBlack << " "
      << app.linkWhite << "\n";
    f << "rangescope " << app.rangeRule << "\n";
    // Which fit "each frame / each side fits itself" draws with, and the Med fit's three parameters
    // (#252) - one line, because they are one setting: the flavour is useless
    // without the target it aims at. No settings.jsonc key: this is where you
    // left the panel, not how the program should start.
    f << "autoflavor " << app.autoFlavor << " " << app.medTarget << " "
      << app.medBlackMode << " " << app.medBlackValue << "\n";
    f << "cmpfollow " << (app.compareFollowFrame ? 1 : 0) << "\n";
    f << "cmprange " << app.compareRangeMode << "\n";
    // slots travel by the same NAME+frame pair B uses: uids do not survive a
    // restart, and a path alone cannot tell two frames of one stack apart.
    // `refmember` is the OTHER half a path cannot tell apart - two image
    // members of one .npz (or two layers of one .exr) are one path and two
    // pictures. See its parse in loadSession for why it is a companion line.
    for (uint64_t u : app.cmpExtra)
        for (const auto& d : app.images)
            if (d->uid == u) {
                f << "cmpslot " << (d->seqId != 0 ? d->seqIndex : -1) << " " << d->src->path << "\n";
                if (!d->src->member.empty()) f << "refmember " << d->src->member << "\n";
            }
    f << "abstats " << app.abStatsLayout << " " << app.histPlane << "\n";
    f << "roichannel " << app.roiChannel << "\n";
    f << "projstatlayout " << app.projStatLayout << " " << app.projDecimals << " "
      << (app.projAllRow ? 1 : 0) << " " << app.projStatOrder << "\n";
    f << "projection " << app.projMode << " " << app.projYMode << " " << app.projYLo << " "
      << app.projYHi << " " << (app.showProjH ? 1 : 0) << " " << (app.showProjV ? 1 : 0) << "\n";
    f << "analysis " << app.anaSel << " " << (app.anaAuto ? 1 : 0) << " "
      << (app.anaRefOn ? 1 : 0) << " " << app.anaRef << "\n";
    f << "histlog " << (app.histLog ? 1 : 0) << "\n";
    // Stack-to-video: frame rate and format (#253). In the SESSION and not in
    // prefs.txt because the answer belongs to the material - 30 fps suits a
    // 900-frame capture and 2 fps suits a 12-frame exposure sweep - and the
    // session is what remembers this set of stacks.
    f << "video " << app.videoFps << " " << app.videoFormat << "\n";
    // Series Analysis panel settings (docs/analysis-layers.md §3.3 migration;
    // board row 104's 「設定のセッション未保存」): the fit method and window are
    // part of what a printed number MEANT, so they travel with the session
    // like every other panel's settings. tablePlane and the SNR dB toggle
    // ride along - same panel, same line.
    f << "seriespanel " << app.lin.tablePlane << " " << (app.lin.snrDb ? 1 : 0) << " "
      << app.lin.fitMethod << " " << app.lin.winMode << " "
      << app.lin.winLo << " " << app.lin.winHi << "\n";
    // The Temporal panel's charts (#314), one line each, top to bottom: what
    // its x is - "default", "frame", or "axis <name>" (the name last: spaces).
    // Zoom is not saved: it is keyed to a document of this run.
    // Nothing is written for the one default chart every session without
    // these lines already means - so a session that never touched the charts
    // is the file an older viewer wrote, line for line.
    const bool oneDefault = app.tcharts.size() == 1 &&
                            app.tcharts[0].xKind == App::TemporalChart::XDefault;
    for (const App::TemporalChart& c : app.tcharts) {
        if (oneDefault) break;
        if (c.xKind == App::TemporalChart::XNamed) f << "tchart axis " << c.xName << "\n";
        else f << "tchart " << (c.xKind == App::TemporalChart::XFrame ? "frame" : "default") << "\n";
    }
    // "npyaxis" used to sit here: one global reading for a whole session
    // (§3.4). Its successor is the per-image "npyread" line below, so nothing
    // global is written any more. An OLD session's npyaxis is skipped like any
    // unknown key - and lands on the same pixels, because the reading it used
    // to force for (F,H,W) is now what native does anyway.
    f << "compare " << app.compareMode << " " << app.wipeFrac << " " << app.splitFrac << " "
      << app.diffGain << " " << (app.diffAbs ? 1 : 0) << " "
      << (app.flipAuto ? 1 : 0) << " " << app.flipPeriod << "\n";
    // uids are per-run, so the file carries name + frame index; the name is last
    // because it may contain spaces
    if (ImageDoc* b = resolveB())
        f << "compareb " << (b->seqId != 0 ? b->seqIndex : -1) << " " << b->name << "\n";
    f << "panels " << (app.showFiles ? 1 : 0) << " " << (app.showInspector ? 1 : 0) << " "
      << (app.showRois ? 1 : 0) << " " << (app.showAnalysis ? 1 : 0) << " "
      << (app.showHistogram ? 1 : 0) << " " << (app.showTemporal ? 1 : 0) << " "
      << (app.showProjection ? 1 : 0) << " " << (app.showSeriesAnalysis ? 1 : 0) << " "
      << (app.showRemote ? 1 : 0) << " " << (app.showSetAnalysis ? 1 : 0) << "\n";
    // Browse places (docs/background/project/todo-open.md item 10, user decision A5: auto-
    // reconnect): one "rbplace <num> <url>" line per instance that stands
    // somewhere. placeUrl keeps the port. On load each instance reconnects
    // THROUGH ITS OWN WORKER, asynchronously - the UI never blocks on ssh,
    // and a failure lands inline in that instance's error band. The num keeps
    // "Browse 2###Browse2" the same window the saved layout dock knows.
    // Unknown keys are skipped by older viewers, so this is additive.
    for (const auto& bp : app.browsePanels) {
        const App::RemoteBrowse& pb = bp->b;
        if (!pb.connected && pb.host.empty() && pb.dir == "~") continue;
        f << "rbplace " << bp->num << " "
          << placeUrl(pb.host, pb.port, pb.dir) << "\n";
    }
    // the whole dock arrangement, so a session reopens looking like it did
    if (const char* ini = ImGui::SaveIniSettingsToMemory()) {
        f << "layout_begin\n";
        for (const char* p = ini; *p; ) {          // indent so parsing stays trivial
            const char* e = strchr(p, '\n');
            size_t n = e ? (size_t)(e - p) : strlen(p);
            f << "|" << std::string(p, n) << "\n";
            if (!e) break;
            p = e + 1;
        }
        f << "layout_end\n";
    }
    // A derived image (a ROI montage) has no file behind it, so isSavedLine
    // drops it - correctly, since nothing could reload it. But dropping it in
    // silence is the one thing this format does not do: say how many, and now
    // say WHICH. The two kinds of COMPUTED pixels are not counted here - a frame
    // average (avgOfPath) and a detrend product's frames (the stack carries the
    // recipe) both have their own line below, and that is where the writer knows
    // whether the recipe could be written at all. What is left in this loop is
    // the picture with no file AND no derivation: a ROI montage.
    std::unordered_set<int> videoSaid;
    for (auto& d : app.images) {
        if (!d->src->path.empty() || !d->avgOfPath.empty()) continue;
        const App::SeqInfo* psq = d->seqId != 0 ? seqInfo(d->seqId) : nullptr;
        if (psq && psq->dt.made()) continue;         // a detrend product: see below
        // A video file's frames (#335) carry no path on purpose, and a session
        // does not reopen them yet. Said ONCE per stack, by the file - not
        // once per frame, which for a clip is thousands of identical lines.
        if (psq && psq->video) {
            if (videoSaid.insert(psq->id).second)
                rep.note(LK_NoFile, baseName(psq->videoPath) +
                                    " (a video stack: open the file again - sessions do not "
                                    "reopen video yet)");
            continue;
        }
        rep.note(LK_NoFile, d->name);
    }
    for (auto& d : app.images) {
        // Sequences: one line per STACK (the frame that stack was left on), not
        // one per frame - and not only the stack that happens to be on screen.
        if (!isSavedLine(d.get())) continue;
        rep.docs++;               // one `image` line: what the report counts as a doc
        // A remote frame over the preview threshold is on screen as a DECIMATED
        // tile, and what the line below carries is its url: the load re-fetches,
        // so the pixels that come back are not the pixels that were being looked
        // at (and a crop taken on them is deferred - see LK_CropDeferred on the
        // load side). Detected, not guessed: remoteStep is the same field
        // srcShareable refuses a preview by.
        if (d->src->remoteStep > 1) rep.note(LK_RemotePreview, d->name);
        if (!d->src->member.empty()) f << "member " << d->src->member << "\n";
        // A Reader and a Viewer-NPZ both materialise reserved `__pixels_N`
        // members, locally and remotely.  The member name therefore cannot tell
        // restore which issuer to reopen.  FrameSource keeps that stable
        // client-side provenance (the opaque remote key itself is deliberately
        // not persisted).
        // ADDITIVE: an older viewer skips these lines; a new viewer keeps the
        // conservative legacy member/memo rules when they are absent.  The run
        // id is per materialiser invocation, so two partial opens from the same
        // issuer/path cannot borrow one another's unsaved member slots.
        const int materializedIssuer = d->src->materializedIssuer;
        const bool hasMaterializedIssuer =
            materializedIssuer == remote::KeyedRef::FromReader ||
            materializedIssuer == remote::KeyedRef::FromNpz;
        const bool npzIssuer = materializedIssuer == remote::KeyedRef::FromNpz;
        if (hasMaterializedIssuer)
            f << "materializedissuer " << (npzIssuer ? "npz" : "reader") << "\n";
        if (hasMaterializedIssuer && d->materializedRunId != 0)
            f << "materializedrun " << d->materializedRunId << "\n";
        // #179 ruling C: a session NAMES the reader that produced these pixels
        // and never runs one. Written only when this machine still remembers
        // (the memo is the bounded LRU below) - the hint exists so that a
        // restore WITHOUT the memo can say "reader X" instead of "some reader,
        // no record". ADDITIVE like npyread: an older viewer skips the key.
        if (d->src->member.rfind("__pixels_", 0) == 0 && !npzIssuer) {
            const std::string rh = readerFor(d->src->path);
            if (!rh.empty()) f << "readerhint " << rh << "\n";
            // ...and when it does NOT: the memo is a bounded LRU, so a session
            // written on a machine that has forgotten cannot even name what made
            // these pixels, and #179 C forbids running a reader from a session
            // anyway. That is a real thing this file cannot carry, known exactly
            // here, and it used to be carried in silence.
            else rep.note(LK_ReaderNoMemo, d->name);
        }
        // §3.3: the reading is the user's declaration and it sticks across
        // sessions. ADDITIVE, and written only when there IS a declaration - an
        // older viewer skips the unknown key and reloads natively, which is
        // exactly what it would have done with no key at all. It precedes the
        // image line because it decides how that line's file is decoded.
        if (d->src->npyRead != NR_NATIVE) f << "npyread " << d->src->npyRead << "\n";
        f << "lut " << d->displayLut << "\n";
        // A stack's line carries the STACK's range (#321): when the frame this
        // line is written from keeps its own, the stack's is on a sibling, and
        // the own range follows as a framerange line like any other.
        float lineBlack = d->black, lineWhite = d->white;
        if (d->rangeOwn)
            if (const ImageDoc* h = stackRangeHolder(d->seqId, d.get())) {
                lineBlack = h->black; lineWhite = h->white;
            }
        f << "image " << lineBlack << " " << lineWhite << " ";
        if (d->src->rawDtype >= 0) {
            int interp = d->src->rawInterp;
            if (RAW_INTERP_CH[interp] == 1)   // 1ch family: honor the CURRENT interpretation
                interp = d->cfa == 2 ? RI_QUAD : d->cfa == 1 ? RI_BAYER : RI_GRAY;
            f << "raw3 " << d->src->rawDtype << " " << interp << " "
              << (d->src->srcW > 0 ? d->src->srcW : d->w) << " " << (d->src->srcH > 0 ? d->src->srcH : d->h) << " "
              << d->src->rawOffset << " " << (d->src->rawLE ? 1 : 0) << " " << d->cfaPattern << " "
              << (d->cfaColorize ? 1 : 0) << " "
              << d->src->cropX << " " << d->src->cropY << " " << d->w << " " << d->h << " ";
        } else {
            f << "npy3 " << d->cfa << " " << d->cfaPattern << " " << (d->cfaColorize ? 1 : 0) << " "
              << d->src->cropX << " " << d->src->cropY << " " << d->w << " " << d->h << " ";
        }
        f << d->src->path << "\n";      // path last: may contain spaces
        // the batch travels BY NAME: ids do not survive sessions, and equal
        // names merging on restore is the least surprising failure mode
        for (const auto& b : app.batches)
            if (b.id == d->batchId) { f << "imgbatch " << b.name << "\n"; break; }
        // The frames of this stack that keep a range of their own (#321), one
        // line each: "framerange <seqIndex> <black> <white>". ADDITIVE: an
        // older viewer skips the key and shows those frames at the stack's
        // range. A single image never writes one - it IS its stack.
        if (d->seqId > 0)
            for (int idx : framesOfSeq(d->seqId)) {
                const ImageDoc* o = app.images[idx].get();
                if (o->rangeOwn)
                    f << "framerange " << o->seqIndex << " " << o->black << " " << o->white << "\n";
            }
        if (d->seqId != 0) {
            f << "seqframe " << d->seqIndex << "\n";   // come back to the same frame
            // A folder sequence must rescan its siblings; an in-file frame axis
            // rebuilds the whole stack from the file itself, so asking for a
            // sibling scan there would split the stack in two.
            bool inFile = true;
            for (const auto& o : app.images)
                if (o->seqId == d->seqId && o->src->path != d->src->path) { inFile = false; break; }
            // ...but the head frame of the CURRENT rescan is also the only
            // image with its seqId until pumpSequence integrates the siblings
            // (4 per UI frame - the worker finishing first is the norm, so
            // seqRunning is no witness). That is not an in-file axis (loadNpy
            // builds those whole before anyone can save); it is the window
            // between seqRestore being consumed and integration, and the
            // autosave on quit and the crash snapshot both live inside it.
            // seqLoadingId is the durable marker: it stays on this stack until
            // the stack is closed or the next load starts - and by then the
            // siblings are integrated and !inFile carries the line instead.
            // ---- an EXPLICIT membership, written out (§5.2, board row 267) ----
            // BEFORE seqload, deliberately: the reader acts on `seqload` the
            // moment it reads it (it queues the rescan, or for a peer folder it
            // attaches the stack there and then), so a member list arriving
            // afterwards would have nothing left to change. `stackmember` is an
            // additive key, so an older viewer skips these lines and restores
            // exactly as it does today - the folder rescan, degraded but open,
            // which is why `seqload 1` is still written below either way.
            //
            // WHICH stacks get them: the ones whose membership is a DECISION and
            // not a rule. SeqInfo::ruleDir/ruleHead is that question already
            // answered, at mint time, by RUNNING the rule (watch-design §6) -
            // empty means findSequenceSiblings did not reproduce this member
            // list, i.e. a derived subset, a hand-picked open, a stack spanning
            // two folders. Without this block such a stack came back as "every
            // sibling in the folder, wearing the derived stack's name" (§5.1's
            // recorded defect): the frames the user excluded were re-admitted,
            // and the next autosave froze that as the truth.
            //
            // LOCAL only. A peer folder stack's membership is re-derived from the
            // peer's own grouper on restore (PR #117's accepted behaviour), and
            // freezing a list of urls here would claim a membership the reader
            // does not honour - a file that lies is worse than one that says
            // less. Left as a caveat rather than half-done.
            bool explicitMembers = false;
            if (!inFile && !hasUrlScheme(d->src->path)) {
                const App::SeqInfo* msq = seqInfo(d->seqId);
                const std::vector<int> mfr = framesOfSeq(d->seqId);
                // ruleDir empty = explicit. mfr.size() >= 2 is the same floor the
                // reader applies (a one-member "stack" is not one), and it also
                // keeps the mid-load window out: a stack whose siblings have not
                // been integrated yet would freeze itself down to its head.
                if (msq && msq->ruleDir.empty() && mfr.size() >= 2) {
                    explicitMembers = true;
                    for (int idx : mfr)            // framesOfSeq is in seqIndex order
                        f << "stackmember " << app.images[idx]->seqIndex << " "
                          << app.images[idx]->src->path << "\n";   // path last: spaces
                }
            }
            // explicitMembers implies !inFile, so the member list always has a
            // seqload after it to be consumed by. Stated rather than assumed,
            // because a member list nothing consumes would be read by nobody.
            if (!inFile || explicitMembers ||
                (app.seqLoadingId != 0 && d->seqId == app.seqLoadingId))
                f << "seqload 1\n";
            // AFTER seqload: for a folder stack the SeqInfo only exists once the
            // rescan ran, and a name applied before that lands on nothing. The
            // name may be user-given ("25C dark") - it must survive the session.
            if (const App::SeqInfo* sqi = seqInfo(d->seqId)) {
                if (!sqi->name.empty()) f << "seqname " << sqi->name << "\n";
                // the per-frame x axes, additive keys an older viewer skips.
                // Values first and EXACTLY (fmtExact): this is an axis data is
                // plotted against. Name and unit last on their lines: spaces.
                // One vals/unit/name triple PER AXIS, in the stack's order
                // (#314): the name line closes the triple, so a file with one
                // axis is byte-for-byte what a one-axis viewer wrote, and that
                // viewer reading a many-axis file keeps the last triple.
                for (const App::NamedAxis& ax : sqi->axes) {
                    if (ax.vals.empty()) continue;
                    f << "seqaxisvals";
                    for (double v : ax.vals) f << " " << fmtExact(v);
                    f << "\n";
                    f << "seqaxisunit " << ax.unit << "\n";
                    f << "seqaxisname " << ax.name << "\n";
                }
                // Playback rate and loop (#334): "seqplay <fps> <loop>", fps 0 =
                // not chosen (the file's rate, else 30, decides again on open).
                // Written only when one of them is not the default, so a
                // session that never touched playback reads as it always did.
                if (sqi->playFps > 0 || !sqi->playLoop)
                    f << "seqplay " << fmtExact(sqi->playFps) << " " << (sqi->playLoop ? 1 : 0) << "\n";
            }
        } else {
            // A stack whose sibling rescan is still QUEUED has no SeqInfo yet
            // (seqRestore is drained one at a time, over many frames), so the
            // branch above cannot fire and this head frame would be written as
            // a lone image - taking its series member down with it, because a
            // member resolves through a stack. "seqload 1" is exactly the
            // request that is still outstanding; ask for it again.
            //
            // ...and if the outstanding request carries an EXPLICIT membership,
            // ask for THAT again and not for a rescan. Same window, same class
            // of bug as the seriesRestore block further down: Ctrl+S, the 0.4 s
            // crash snapshot, the debounced autosave and the autosave on quit
            // are all live while a restore is still queued, and a save inside it
            // that fell back to "seqload 1" alone would re-derive the membership
            // from the folder next time - silently re-admitting the frames the
            // user excluded, and freezing that as the truth.
            for (const auto& r : app.seqRestore) {
                if (r.uid != d->uid) continue;
                if (r.explicitMembers)
                    for (size_t k = 0; k < r.files.size(); k++)
                        f << "stackmember " << k << " " << r.files[k] << "\n";
                f << "seqload 1\n";
                break;
            }
        }
    }
    // ---- computed frames: the RECIPE, never the pixels ----------------------
    // A frame average has no file, so isSavedLine dropped it above - correctly,
    // nothing could reload those pixels. What survives instead is the
    // derivation: the stack it averaged, named by the path of that stack's FIRST
    // FRAME (the key series members already travel by, for the same reasons -
    // ids do not survive a session and names are renameable and not unique), and
    // the mean is taken again on restore.
    //
    // The alternative was to give the frame its source's path so an ordinary
    // `image` line would carry it. That is what materializeDerivedFrame does and
    // it is why a derived stack comes back as its whole source; here it would be
    // worse still - the session would reload frame 0 from disk and hand it back
    // under the name "frame average", with the note that said otherwise gone.
    // A computed frame either comes back computed or does not come back.
    for (auto& d : app.images) {
        if (d->avgOfPath.empty()) continue;
        bool live = false;                    // its stack must still be open, or
        for (auto& o : app.images)            // there is nothing left to average
            if (o->seqId != 0 && o->src->path == d->avgOfPath &&
                o->src->member == d->avgOfMember) { live = true; break; }
        // LK_ComputedGone vs LK_ComputedPixels: the difference is whether the
        // recipe can be written at all. With the source stack closed there is
        // nothing left to fold and the picture does not come back; with it open
        // the recipe travels and the PIXELS still do not, which is the smaller
        // loss and a real one - the restore recomputes over today's disk, and
        // §10.2's generation record is what lets it SAY whether that was still
        // the same picture.
        if (!live) { rep.note(LK_ComputedGone, d->name); continue; }
        rep.note(LK_ComputedPixels, d->name);
        // Two keys, not one key plus a flag: an older viewer skips lines it
        // does not know (the series block's rule), so a sum saved here simply
        // does not come back there - which is the right failure. A flag on the
        // stackavg line would instead be DROPPED by the old parser, and the
        // sum would come back as a mean: 1/n of itself under the same note.
        f << (d->avgFold == FOLD_SUM ? "stacksum " : "stackavg ")
          << d->avgOfPath << "\n";                  // path last: may contain spaces
        // ...and WHICH member of that file, when the file has members: the
        // recipe used to fold whichever stack of that path came first, so a
        // session holding the mean of `dark` came back holding the mean of
        // `bright` under dark's name. Directly after the line it qualifies.
        if (!d->avgOfMember.empty()) f << "refmember " << d->avgOfMember << "\n";
        // The GENERATION record (§10.2), on its own line right after its
        // recipe (the reader attaches it to the last recipe line): the digest
        // of the input tuples this picture was folded from, how many, and
        // when. The recipe alone recomputes silently from whatever the disk
        // holds next time; the record is what lets the restore SAY whether
        // that was still the same picture. An older viewer drops the unknown
        // key and restores the recipe with no generation claim - the right
        // failure, per the format's one rule. Note this is the DOC's record,
        // not today's disk: a stale average saves the tuples of the pixels it
        // is still showing, so the next restore states the change instead of
        // inheriting a silently refreshed record.
        if (d->avgSrcCount > 0) {
            char gb[64];
            snprintf(gb, sizeof gb, "stackavggen %d %016llx ", d->avgSrcCount,
                     (unsigned long long)d->avgSrcDigest);
            f << gb << d->avgWhen << "\n";          // timestamp last: has spaces
        }
    }
    // ---- preprocessor products: the RECIPE, for the same reason -------------
    // docs/analysis-layers.md §5 raised the frame average's rule to the rule for
    // every AnalysisPreProcessor product: no file, so the session carries the
    // derivation and recomputes. ONE line per product stack (not per frame) -
    // the record lives on the SeqInfo, keyed like an average's by the path of
    // the SOURCE stack's first frame.
    //
    // The four numbers before the path are the spec, spelled out rather than
    // packed: a session that could not say WHICH surface was removed would
    // bring the stack back under a name claiming a band it might not have.
    for (const auto& s : app.seqs) {
        if (!s.dt.made()) continue;
        if (s.dt.ofPath.empty()) { rep.note(LK_ComputedGone, s.name); continue; }
        bool live = false;
        for (auto& o : app.images)
            if (o->seqId != 0 && o->src->path == s.dt.ofPath &&
                o->src->member == s.dt.ofMember) { live = true; break; }
        // The frame average's two kinds, applied to the other computed stack:
        // no source stack open = not even the recipe (LK_ComputedGone); source
        // open = the recipe travels and the pixels are recomputed.
        if (!live) { rep.note(LK_ComputedGone, s.name); continue; }
        rep.note(LK_ComputedPixels, s.name);
        f << "detrend " << s.dt.spec.method << " " << s.dt.spec.degree << " "
          << s.dt.spec.block << " " << (s.dt.spec.divide ? 1 : 0) << " "
          << s.dt.ofPath << "\n";                   // path last: may contain spaces
        if (!s.dt.ofMember.empty()) f << "refmember " << s.dt.ofMember << "\n";
        // The node is renameable (docs/features/adapters/reader-analysisset.md's rule for every
        // node), so the session owns the name the way seqname does.
        f << "detrendname " << s.name << "\n";
    }
    // ---- series (系列), after the image lines -------------------------------
    // A FLAT block with unique keys, on purpose: an older viewer skips every
    // line it does not know and still opens the session, and this one opens a
    // session with no block as zero series. Nothing else in the format moves.
    //
    // Members travel by the PATH OF THEIR FIRST FRAME. A stack NAME would be
    // the obvious choice and is the wrong one: names are renameable and not
    // unique, so two members could resolve to one stack or to none. A path is
    // what the session already proves it can round-trip: it is how the image
    // lines themselves work. (seqname itself DOES survive now - it rides on
    // the queued App::SeqRestore entry - but that does not make it a key.)
    for (const auto& S : app.series) {
        std::string bn = batchNameOf(S.batchId);
        // no batch, nothing to restore it into - and nothing silently: the load
        // side counts every member it cannot resolve, so the save side owes the
        // same. A series that leaves the file is a sweep's worth of hand-typed
        // parameter values gone.
        if (bn.empty()) {
            rep.note(LK_SeriesUnwritable, S.name);
            for (size_t k = 0; k < S.members.size(); k++) rep.note(LK_SeriesMember, S.name);
            continue;
        }
        f << "series " << S.name << "\n";              // name last on its line: spaces
        f << "seriesbatch " << bn << "\n";             // by NAME, like imgbatch
        f << "seriesparam " << S.paramName << "\n";
        f << "seriesunit " << S.unit << "\n";          // empty line = unit not set
        f << "serieskind " << S.kind << "\n";
        for (const auto& m : S.members) {
            // Three keys, not one key plus flags (the stackavg/stacksum rule,
            // see App::SeriesRestore::M): a stack standing as mean keeps the
            // historic "seriesmember", a stack standing as sum is "seriessum"
            // - so the same line can never bring back a different QUANTITY -
            // and a frame member is "seriesframe", travelling by ITS OWN path
            // (the key a stack member's first frame already uses).
            const char* key2 = "seriesmember ";
            std::string path, member;
            if (m.seqId != 0) {
                std::vector<int> fr = framesOfSeq(m.seqId);
                if (fr.empty()) { rep.note(LK_SeriesMember, S.name); continue; }
                path = app.images[fr.front()]->src->path;
                member = app.images[fr.front()]->src->member;
                if (m.fold == FOLD_SUM) key2 = "seriessum ";
            } else {
                // a computed frame (frame average) has no file, so it cannot
                // be written - counted, like every loss this format admits to
                const ImageDoc* fd = frameMemberDoc(m.frameUid);
                if (!fd || fd->src->path.empty()) {
                    rep.note(LK_SeriesMember, S.name);
                    continue;
                }
                path = fd->src->path;
                member = fd->src->member;
                key2 = "seriesframe ";
            }
            f << key2;
            // EXACTLY, not to the file-wide 9 digits: this is the axis a fit is
            // taken against, and the modal no longer rounds it either.
            if (std::isfinite(m.value)) f << fmtExact(m.value);
            else f << "-";                             // "-" = unset, NOT zero
            f << " " << (m.include ? 1 : 0) << " " << path << "\n";   // path last: spaces
            // ...and which member of that file, when there is one: two 3-D
            // members of one .npz are one path, and a value that lands on the
            // wrong one is a misplaced point on the axis the fit is taken
            // against - which resolveOnePendingSeries calls worse than a loss.
            if (!member.empty()) f << "refmember " << member << "\n";
        }
        f << "seriesend\n";
    }
    // Series the LOADED file still owes: parsed into seriesRestore and waiting
    // for their stacks, because a member cannot be looked up before its stack
    // exists and that wait is minutes for a remote sweep. app.series is empty
    // for the whole of that window (closeAll cleared it), while Ctrl+S, the
    // 0.4 s crash snapshot, the debounced autosave and the autosave on quit are
    // all live - so a save inside it used to write the series out of existence
    // and toast "session saved" with nothing to report. They round-trip
    // VERBATIM: SeriesRestore holds exactly the fields this format has, members
    // by path included.
    for (const auto& R : app.seriesRestore) {
        for (int t = 0; t < R.truncated; t++)   // unreadable in, unwritable out
            rep.note(LK_SeriesMember, R.name);
        if (R.batchName.empty() || R.members.empty()) {
            rep.note(LK_SeriesUnwritable, R.name);
            for (size_t k = 0; k < R.members.size(); k++) rep.note(LK_SeriesMember, R.name);
            continue;
        }
        f << "series " << R.name << "\n";
        f << "seriesbatch " << R.batchName << "\n";
        f << "seriesparam " << R.paramName << "\n";
        f << "seriesunit " << R.unit << "\n";
        f << "serieskind " << R.kind << "\n";
        for (const auto& m : R.members) {
            f << (m.kind == 2 ? "seriesframe " : m.kind == 1 ? "seriessum "
                                                             : "seriesmember ");
            if (std::isfinite(m.value)) f << fmtExact(m.value);
            else f << "-";
            f << " " << (m.include ? 1 : 0) << " " << m.path << "\n";
            if (!m.member.empty()) f << "refmember " << m.member << "\n";
        }
        f << "seriesend\n";
    }
    // A picker sweep that has not resolved yet cannot be written at all: its
    // members are GROUP names and creation tokens, and this format speaks paths
    // of frames that do not exist yet. Counted, so the toast warns instead of
    // reading clean - which is the whole point of these counters.
    for (const auto& P : app.seriesPending) {
        rep.note(LK_SeriesUnwritable, P.name);
        for (size_t k = 0; k < P.members.size(); k++) rep.note(LK_SeriesMember, P.name);
    }
    // Legacy per-stack levels waiting on the same drain gate are in the same
    // position: not writable in this format (their stacks do not exist yet),
    // so they must at least be COUNTED, or a save in their window reads clean
    // while destroying every declared level.
    if (!app.seqLevelLegacy.empty()) {
        rep.note(LK_SeriesUnwritable, "legacy per-stack levels");
        for (size_t k = 0; k < app.seqLevelLegacy.size(); k++)
            rep.note(LK_SeriesMember, "legacy per-stack level");
    }
    // ---- analysis sets (docs/features/adapters/reader-analysisset.md §5), AFTER the series ----
    // blocks: a set may bind a series, and the referenced side writes first.
    // The four rules are the series block's, by name (§5): flat unique keys;
    // members travel by first-frame path (stack) / path (frame) / (batch,
    // series name); what cannot be resolved is COUNTED; and the pending
    // blocks below round-trip verbatim while the restore is still waiting.
    // The set NAME is a parameter and not a capture: the report names what it
    // counted (a bare "1 role binding that could not be saved" cannot be acted
    // on), and the roles of every set go through this one lambda.
    auto writeSetRole = [&](const App::ASetRole& r, const std::string& setName) {
        if (r.seqId != 0) {
            std::vector<int> fr = framesOfSeq(r.seqId);
            const std::string p = fr.empty() ? std::string()
                                             : app.images[fr.front()]->src->path;
            if (p.empty()) {          // computed pixels: nothing reloads them
                f << "setrole " << r.role << " unbound the bound member has no "
                     "file to come back from\n";
                rep.note(LK_SetRoleUnbound, setName + " / " + r.role);
                return;
            }
            f << "setrole " << r.role << " stack "
              << batchNameOf(batchOfStack(r.seqId)) << "\t" << p << "\n";
            return;
        }
        if (r.frameUid != 0) {
            for (const auto& d : app.images)
                if (d->uid == r.frameUid) {
                    if (d->src->path.empty()) {
                        f << "setrole " << r.role << " unbound the bound member "
                             "has no file to come back from\n";
                        rep.note(LK_SetRoleUnbound, setName + " / " + r.role);
                        return;
                    }
                    f << "setrole " << r.role << " frame " << batchNameOf(d->batchId)
                      << "\t" << d->src->path << "\n";
                    return;
                }
            f << "setrole " << r.role << " unbound the bound frame is gone\n";
            rep.note(LK_SetRoleUnbound, setName + " / " + r.role);
            return;
        }
        if (r.seriesId != 0) {
            for (const auto& s : app.series)
                if (s.id == r.seriesId) {
                    f << "setrole " << r.role << " series " << batchNameOf(s.batchId)
                      << "\t" << s.name << "\n";
                    return;
                }
            f << "setrole " << r.role << " unbound the bound series is gone\n";
            rep.note(LK_SetRoleUnbound, setName + " / " + r.role);
            return;
        }
        // unbound roles are WRITTEN (§5.1): the declaration is a record, and
        // it does not vanish across a save. The reason rides as restOfLine.
        f << "setrole " << r.role << " unbound "
          << (r.reason.empty() ? std::string("no reason recorded") : r.reason) << "\n";
    };
    for (const auto& S : app.analysisSets) {
        std::string bn = batchNameOf(S.batchId);
        if (bn.empty()) {
            rep.note(LK_SetUnwritable, S.name);
            for (const auto& r : S.roles)
                rep.note(LK_SetRoleUnbound, S.name + " / " + r.role);
            continue;
        }
        f << "analysisset " << S.name << "\n";
        f << "setbatch " << bn << "\n";
        if (!S.readerSpec.empty()) f << "setreader " << S.readerSpec << "\n";
        if (!S.origin.empty())     f << "setorigin " << S.origin << "\n";
        for (const auto& r : S.roles) writeSetRole(r, S.name);
        f << "setend\n";
    }
    // Blocks still waiting for their stacks write back VERBATIM (§5 rule 4 -
    // the seriesRestore precedent above, and the same window: the autosave and
    // the crash snapshot are both live while a restore is still draining).
    for (const auto& R : app.aSetRestore) {
        for (int t = 0; t < R.truncated; t++) rep.note(LK_SetRoleUnbound, R.name);
        if (R.batchName.empty()) {
            rep.note(LK_SetUnwritable, R.name);
            for (const auto& rr : R.roles)
                rep.note(LK_SetRoleUnbound, R.name + " / " + rr.role);
            continue;
        }
        f << "analysisset " << R.name << "\n";
        f << "setbatch " << R.batchName << "\n";
        if (!R.readerSpec.empty()) f << "setreader " << R.readerSpec << "\n";
        if (!R.origin.empty())     f << "setorigin " << R.origin << "\n";
        for (const auto& rr : R.roles) {
            if (rr.kind == "unbound")
                f << "setrole " << rr.role << " unbound " << rr.reason << "\n";
            else
                f << "setrole " << rr.role << " " << rr.kind << " "
                  << rr.batchName << "\t" << rr.key << "\n";
        }
        f << "setend\n";
    }
    for (const auto& a : app.anns)   // label last: may contain spaces
        f << "ann " << a.type << " " << a.x << " " << a.y << " " << a.w << " " << a.h << " "
          << a.color << " " << (a.visible ? 1 : 0) << " "
          << a.prevX << " " << a.prevW << " " << a.prevY << " " << a.prevH << " "
          << a.label << "\n";     // label last: it may contain spaces
    {   // which annotation was selected, by position in the list above
        int selIdx = -1;
        for (int i = 0; i < (int)app.anns.size(); i++)
            if (app.anns[i].id == app.selectedAnn) selIdx = i;
        f << "selann " << selIdx << "\n";
    }
}

// ---- writing a file without destroying the one that is already there --------
// Opening the target with an ofstream TRUNCATES it. From that instant until the
// last byte lands there is no complete file on disk at all, so a crash, a full
// disk or a machine switched off mid-write leaves nothing where the previous
// session used to be. That is not a rare corner for this particular file:
// autosaveSession() goes through exactly the same call every few seconds,
// unattended, and what it destroys on the way down is the one copy of the
// arrangement the user would want back.
//
// So the target is never opened for writing at all. A NEW file is written
// beside it, put on the disk, and then moved over the target in one directory
// operation - after which a reader sees either the whole old file or the whole
// new one and never a half of either. Every failure leaves the OLD file exactly
// as it was and says, in the platform's own words, what went wrong.
//
// BESIDE the target, in the same directory, is load-bearing rather than tidy:
// rename is a single metadata operation only WITHIN one filesystem. A temp
// under %TEMP% or /tmp is usually another volume, where the rename degrades
// into copy-then-delete - the truncate-and-write this exists to avoid, with an
// extra pass over the data on top.
//
// WHY std::filesystem::rename and not ReplaceFileW. libstdc++ implements
// fs::rename as MoveFileExW(MOVEFILE_REPLACE_EXISTING) on Windows and rename(2)
// elsewhere, so this is one call for the whole matrix. Measured on this
// toolchain (MinGW/UCRT, Windows 11), not assumed:
//
//   case                              fs::rename            ReplaceFileW
//   target absent (any first save)    OK                    FAIL  err 2
//   target present                    OK                    OK
//   target open by this process       FAIL  err 5           FAIL  err 32
//   target open, FILE_SHARE_DELETE    FAIL  err 5           -
//   target FILE_ATTRIBUTE_READONLY    FAIL  err 5           FAIL  err 5
//
// In every failing row the target still held its old bytes - which is the whole
// property being bought here, and both calls have it. They also fail in the
// same places, so ReplaceFileW's one real advantage (the replacement inherits
// the target's ACL, creation time and object id instead of the temp's) buys
// nothing for a file this app creates in the user's own config directory, while
// costing a second code path for the save where the target does not exist yet.
//
// What Windows does that POSIX does not, and the user is therefore told rather
// than left guessing: a READ-ONLY target cannot be replaced (POSIX rename asks
// about the DIRECTORY's permissions, not the file's), and neither can one that
// any process still holds open - not even with FILE_SHARE_DELETE, measured
// above. Both surface as "session NOT saved: <reason>".
static unsigned long currentPid();                  // fwd (with the lock code below)

static std::string savingTempPath(const std::string& utf8Path) {
    // Named after the target so a leftover from a hard crash is obviously
    // attached to the file it was going to become. The pid is in it because two
    // viewers saving to ONE path (a share, "Save As" from both) must not write
    // into one temp: a shared temp would make the rename atomic and the CONTENT
    // interleaved, which is worse than the defect being fixed.
    return utf8Path + ".saving-" + std::to_string(currentPid());
}

// Push the bytes past the OS cache before the rename. The rename is what makes
// the new file THE file, and if the rename reaches the disk while the bytes
// have not, a power cut leaves a session file full of zeroes where a whole old
// one used to be. The DIRECTORY entry is deliberately not synced as well:
// without that, a power cut can leave the OLD name in place - and the old file,
// whole, is an outcome this is allowed to have. It is the only outcome it is
// allowed to have besides the new one.
static void syncFileToDisk(const std::string& utf8Path) {
#if defined(_WIN32)
    int fd = _wopen(pathFromUtf8(utf8Path).wstring().c_str(), _O_RDWR | _O_BINARY);
    if (fd >= 0) { _commit(fd); _close(fd); }   // _commit needs write access
#else
    int fd = open(pathFromUtf8(utf8Path).c_str(), O_WRONLY);
    if (fd >= 0) { if (fsync(fd) != 0) { /* best effort: the rename still gates */ } close(fd); }
#endif
}

// true on success. On failure nothing at utf8Path has been touched and *whyOut
// says why, ready to be shown to a person.
static bool writeFileAtomically(const std::string& utf8Path,
                                const std::function<void(std::ostream&)>& emit,
                                std::string* whyOut) {
    std::string tmp = savingTempPath(utf8Path);
    std::error_code ec;
    auto giveUp = [&](const std::string& why) {
        std::error_code rm;
        std::filesystem::remove(pathFromUtf8(tmp), rm);   // never leave a half one behind
        if (whyOut) *whyOut = why;
        return false;
    };
    {
        std::ofstream f(pathFromUtf8(tmp), std::ios::binary | std::ios::trunc);
        if (!f) return giveUp("cannot create " + baseName(tmp));
        emit(f);
        f.flush();
        // A full disk does not announce itself at open() - it announces itself
        // here, or at close(), and an ofstream that is never asked swallows it.
        // Asking is the difference between "the write failed" and "a session
        // file of the right name and the wrong length".
        if (!f.good()) { f.close(); return giveUp("the write failed (disk full?)"); }
        f.close();
        if (f.fail()) return giveUp("the write could not be completed (disk full?)");
    }
    syncFileToDisk(tmp);
    std::filesystem::rename(pathFromUtf8(tmp), pathFromUtf8(utf8Path), ec);
    if (ec) return giveUp(ec.message());
    return true;
}

// The crash handler holds the autosave file OPEN for the life of the process
// (openCrashFile, further down: a SIGSEGV handler must not be opening files).
// That single fd is what makes the rename above a platform question:
//
//   * Windows refuses to replace a file anyone has open - ERROR_ACCESS_DENIED,
//     measured, and FILE_SHARE_DELETE does not rescue it - so the autosave, the
//     one save that runs unattended, could never complete;
//   * POSIX allows the rename and then leaves that fd pointing at the file that
//     was just replaced, so the next crash would write its snapshot into a file
//     with no name in any directory.
//
// One fix for both: drop the fd, replace the file, take a fresh one on the new
// file. In the window between them a crash writes nothing and the autosave on
// disk is still the previous one - which is the same amount of work a crash
// between two autosaves loses anyway.
static bool releaseCrashFileFor(const std::string& path);   // fwd
static void retakeCrashFile();                              // fwd

// reportOut, when given, receives the SessionReport this save produced - the
// counts and the first few names per LossKind. Callers that only want the file
// written pass nothing and get the sentence in the toast / the Messages log,
// which is where it belongs: ONE sentence per save, not four stderr lines and
// two parenthesised clauses. Returns whether the file was written - the File
// menu's save remembers the session in Recent Sessions only when it was (#307).
static bool saveSession(std::string path, bool quiet = false,
                        SessionReport* reportOut = nullptr) {
    // A saved session has no transients - but the way to honour that is to
    // leave the preview OUT of the file (isSavedLine), not to promote it into
    // a real open behind the user's back.
    if (path.find('.') == std::string::npos) path += ".vsession";
    SessionReport rep;
    bool retake = releaseCrashFileFor(path);
    std::string why;
    bool ok = writeFileAtomically(path, [&](std::ostream& f) {
        writeSessionTo(f, &rep);
    }, &why);
    if (retake) retakeCrashFile();
    if (reportOut) *reportOut = rep;
    if (!ok) {
        // The news is not that a write failed; it is that nothing was lost by
        // it - the file they had is still the file they have. The autosave says
        // it in the Messages log instead of a toast: it runs every few seconds
        // with nobody watching, and logMsg drops a repeat of the line it just
        // wrote, so a disk that stays full says this once and not forever.
        //
        // The report is NOT spoken here, and that is deliberate: nothing was
        // written, so nothing was lost, and reading out a list of things this
        // file would not have carried would be the one message that could make
        // a failed save sound like a successful lossy one.
        std::string msg = "session NOT saved: " + why + " - the previous " +
                          baseName(path) + " is unchanged";
        if (quiet) logMsg(msg, true); else toast(msg, true);
        return false;
    }
    // stderr gets it whether or not anybody is watching a window: it is what a
    // scripted run, a CI log and a bug report have. It carries the NAMES.
    const std::string det = rep.detail("not round-trippable");
    if (!det.empty()) fprintf(stderr, "session: %s\n", det.c_str());
    // "session saved: keepme.vsession - 12 doc(s) - 2 not round-trippable:
    //  1 computed frame (recipe saved, pixels recomputed), 1 remote preview"
    std::string msg = "session saved: " + baseName(path) + " - " +
                      std::to_string(rep.docs) + " doc(s)";
    if (!det.empty()) msg += " - " + det;
    // The autosave runs every few seconds with nobody watching, so it does not
    // get a toast - but a loss is not nothing, and the Messages log is where it
    // can still be read afterwards. logMsg drops an immediate repeat, so an
    // unchanged session says this once and not once per autosave.
    if (quiet) {
        if (!det.empty()) logMsg(msg, true);
        return true;
    }
    toast(msg, rep.lost() > 0);
    return true;
}

static std::string loadNpy(const std::string& path, int npyRead,
                           OpenPre* pre);                            // fwd (defined above)

// ---- instance identity (Open in new window, todo-open item 28 / A7) ---------
// Two viewers used to share ONE autosave file: whichever exited last overwrote
// the other's session. Every instance now claims a numbered slot at startup,
// via a lock file beside the autosave. The first instance keeps the historic
// name autosave.vsession (existing sessions and muscle memory unbroken); later
// ones get autosave-2.vsession, -3, ... The lock holds the owner's PID: a lock
// whose PID is no longer alive is stale - a crash leaves one behind on purpose,
// because "stale lock" is precisely what marks that autosave as reclaimable
// (and offerable by the recovery scan below).
static int g_instanceSlot = 1;            // which autosave-N this run owns
static std::string g_instanceLockPath;    // the lock we hold (empty = none)
// --secondary: this window was spawned by "Open in new window". Secondary
// windows READ prefs but never WRITE them - last-writer-wins over one file is
// how a scratch window would overwrite the layout the main one meant to keep.
// Two copies started BY HAND both stay "first" for prefs, which is exactly
// today's behaviour and accepted: the lock files still keep their AUTOSAVES
// apart, and that is the collision that eats data.
static bool g_secondary = false;

static std::string viewerConfigDir() {
    std::error_code ec;
    std::filesystem::path cfg;
#if defined(_WIN32)
    if (const char* ad = getenv("APPDATA")) cfg = std::filesystem::u8path(ad);
#else
    if (const char* hm = getenv("HOME")) cfg = std::filesystem::u8path(hm) / ".config";
#endif
    if (cfg.empty()) return {};
    cfg /= "viewer";
    std::filesystem::create_directories(cfg, ec);
    if (ec) return {};
    return cfg.u8string();
}

// ---- THE FONT BREADCRUMB (review P1-A, layer 2) -----------------------------
// NO AMOUNT OF CHECKING MAKES stb_truetype SAFE. sfntLooksSane() refuses what
// would send it outside the file at the table-directory level, and it cannot
// follow the offsets inside a cmap subtable or inside loca/glyf that it goes on
// to trust. Each check narrows the hole. This closes the consequence instead:
// if the program did not survive the last attempt to bake a font, it does not
// try the same file again, so a person can always get back in and change the
// setting.
//
// Measured, and this is why it is necessary: a file holding the first 4096
// bytes of a real meiryo.ttc crashed the process at start-up, and because
// `appearance.fontPath` PERSISTS, every later start crashed in the same place.
// The user could not reach the Preferences panel to undo it. Only the file on
// disk could be edited - with an application that would not open.
//
// THE PRECEDENT is in this repo already, a few hundred lines below: the
// autosave slot lock, whose comment reads "A CRASH skips it on purpose: the
// stale lock left behind is what marks that autosave reclaimable". Same
// discipline, same shape - write before the risky step, delete after it, and
// treat what is left behind as information rather than as garbage.
//
// One path per line, because a merge bakes two files and either of them can be
// the one that kills the process.
static bool pidAlive(unsigned long pid);            // fwd (with the lock code below)
static std::string fontBakeCrumbPath() {
    const std::string dir = viewerConfigDir();
    return dir.empty() ? std::string() : dir + "/font-baking";
}
// EVERY LINE CARRIES THE PID THAT WROTE IT, and a death count:
// `<pid>[#<deaths>] <path>`. The format is stated once, where it is parsed
// (fontBakeParse, below); this heading had kept the first version of it
// (review round 7 P3).
//
// Two windows can run at once and they share this file, so a bare list of paths
// is wrong in both directions. A reads its crumb while B is mid-bake and would
// skip B's perfectly good font ("nothing crashed, yet the fifth message
// appeared"); and B finishing its bake used to delete the WHOLE file, which
// threw away A's in-flight breadcrumb - so a crash in A left no record at all.
//
// A LINE WHOSE PID IS STILL ALIVE IS NOT EVIDENCE. It means "that process is
// baking right now", which says nothing about whether the font is safe. Only a
// line whose writer is gone means "a start did not come back". pidAlive() is
// the same predicate the autosave slot lock uses a few hundred lines below;
// there is deliberately no second spelling of it.
//
// AND CLEARING REMOVES ONLY OUR OWN LINES, for the same reason in reverse.
//
// WHY NOT KEY THIS ON THE INSTANCE SLOT: the slot is not stable across starts.
// claimAutosaveSlot takes the lowest FREE slot, so a run that died in slot 2
// while slot 1 was alive is followed, once slot 1 exits, by a lone start that
// claims slot 1 - which would read an empty slot-1 record and bake the same
// font again. Keying on the slot fails towards MISSING the evidence; keying on
// the pid fails only if a pid is reused inside one start, and the cost of that
// is one more crash, which is what happened before this existed.
// ---- WHAT A LINE SAYS, and the ONE place that parses it -------------------
// A line is `<pid>[#<deaths>] <path>`. The first token never contains a space,
// so the death count rides inside it and the path may contain spaces - which on
// Windows it routinely does.
//
// `pid` is WHO, and it has FOUR meanings, not three:
//   * our own pid       - this process is baking that file right now
//   * a live other pid  - another window is baking it right now
//   * a dead pid        - a start did not come back from baking it: EVIDENCE
//   * pid 0             - not a process at all, but a RECORD this program wrote
//                         about a death it has ALREADY ACCOUNTED FOR. pidAlive
//                         returns false for 0 on its first line and no process
//                         is pid 0, so a record can never be read as any of the
//                         three above.
//
// `deaths` is how many starts that path had already killed when the line was
// written. Absent in the format this PR shipped first, which reads as 0.
struct FontBakeLine {
    unsigned long who = 0;
    int deaths = 0;
    std::string path;
    std::string raw;
};
static bool fontBakeParse(const std::string& line, FontBakeLine& out) {
    const size_t sp = line.find(' ');
    if (sp == std::string::npos) return false;        // pre-pid format: inert
    const std::string lead = line.substr(0, sp);
    const size_t hash = lead.find('#');
    out.who = strtoul(lead.substr(0, hash).c_str(), nullptr, 10);
    out.deaths = hash == std::string::npos ? 0 : atoi(lead.c_str() + hash + 1);
    if (out.deaths < 0) out.deaths = 0;
    out.path = line.substr(sp + 1);
    out.raw = line;
    return !out.path.empty();
}
static std::vector<FontBakeLine> fontBakeCrumbLines() {
    std::vector<FontBakeLine> out;
    const std::string p = fontBakeCrumbPath();
    if (p.empty()) return out;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(pathFromUtf8(p), ec)) return out;
    std::ifstream in(pathFromUtf8(p), std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.empty()) continue;
        FontBakeLine L;
        if (fontBakeParse(line, L)) out.push_back(L);
    }
    return out;
}
// ---- THE POLICY, and it is a CONVERGENT one (review round 6 P2) -----------
//
// WHAT WAS WRONG. The first shape of this deleted a dead process's line the
// moment a start had read and acted on it. On a machine with exactly ONE usable
// font that produced a cycle with no end:
//
//   start 1  no record -> bakes X -> CRASH, leaves `pid1 X`
//   start 2  reads it  -> skips X -> built-in font -> DELETES the line -> opens
//   start 3  no record -> bakes X -> CRASH
//   start 4  opens.  start 5 crashes.  ...
//
// EVERY OTHER START DIED, for ever. The comment defending the delete said "the
// cost of consuming it is at most ONE more crash", which is true of one cycle
// and says nothing about the cycle repeating. A viewer that fails to open every
// second time is worse than a viewer running on a substitute font, so the
// weighting was wrong as well as the reasoning.
//
// THE CONTRACT, restated: the breadcrumb's job is to not REPEAT a read that
// killed a start. Repeating it once is right - a file that was mid-copy when it
// was first read is whole now, and a font the user chose should not be dropped
// over one transient failure. Repeating it for ever is not. So the record has
// to tell "died once" from "died twice", which a line that gets deleted cannot.
//
//   * a DEAD WRITER'S line is a death nobody has counted yet: skip the path on
//     this start, and ACCOUNT it (`fontBakeCrumbAccount`) by turning it into a
//     record `0#<deaths+1>` instead of deleting it
//   * a RECORD of ONE death is the RETRY: one start has already skipped the
//     file, so it gets one more attempt. `fontBakeCrumbWrite` absorbs that
//     record into its own in-flight line, so surviving the bake and clearing
//     the line rehabilitates the file completely
//   * a RECORD of TWO deaths is kept and the path is skipped from then on, and
//     the message says so and names both ways out - the setting to change and
//     THIS FILE to delete
//
// That converges: at most two crashes for any one file, ever. "Skip for ever"
// was rejected the first time because no message could name a way out of it;
// that premise was false - the way out is this file, whose path is right here
// in fontBakeCrumbPath() - so it is now the end state rather than the thing to
// avoid.
static const int kFontBakeDeathsMax = 2;
// ---- WHAT THE EVIDENCE SAYS, PER PATH - and ONE function says it ----------
//
// `deaths` is the count this path will carry ONCE THIS START HAS ACCOUNTED what
// it just read. Every user of the breadcrumb needs that same number, and before
// this they each computed their own: `fontBakeCrumbForever` read `deaths` off
// the line while `fontBakeCrumbAccount` wrote `deaths + 1`, so the start that
// recorded the SECOND death told the user "not used this time, it will be tried
// again" - and then no start ever tried it again. One off, and the two halves
// of one sentence disagreeing (review round 7).
//
// A DEATH IS COUNTED PER LINE, not per path. Two starts can die on one file
// before either is accounted - two windows, or a crash during the retry - and
// taking the maximum of their counts made that one death, which let a file kill
// three starts while the policy above promises two (review round 7 P3).
struct FontBakeEvidence {
    std::string path;
    int deaths = 0;        // after this start accounts what it has read
    bool fresh = false;    // at least one of those deaths is not yet a record
};
static std::vector<FontBakeEvidence> fontBakeCrumbEvidence() {
    std::vector<FontBakeEvidence> out;
    const unsigned long me = currentPid();
    auto at = [&out](const std::string& p) -> FontBakeEvidence& {
        for (FontBakeEvidence& e : out) if (e.path == p) return e;
        out.push_back(FontBakeEvidence{ p, 0, false });
        return out.back();
    };
    for (const FontBakeLine& L : fontBakeCrumbLines()) {
        // Our own line cannot be evidence: this process is the one baking, and
        // it has not finished yet. Nor can a live other window's.
        if (L.who == me) continue;
        if (L.who != 0 && pidAlive(L.who)) continue;
        FontBakeEvidence& e = at(L.path);
        if (L.who == 0) { e.deaths = std::max(e.deaths, L.deaths); continue; }
        e.deaths = std::max(e.deaths, L.deaths) + 1;
        e.fresh = true;
    }
    return out;
}
// The paths this start must NOT bake: a death nobody has acted on yet, or a
// file that is finished with. A RECORD with no fresh death and fewer than
// `kFontBakeDeathsMax` deaths is the RETRY, and leaving it out of this list is
// what makes the policy converge instead of either looping or giving up.
static std::vector<std::string> fontBakeCrumbRead() {
    std::vector<std::string> out;
    for (const FontBakeEvidence& e : fontBakeCrumbEvidence())
        if (e.fresh || e.deaths >= kFontBakeDeathsMax) out.push_back(e.path);
    return out;
}
// ...and the subset that will never be tried again, which is a different
// sentence on screen and so a different list here.
static std::vector<std::string> fontBakeCrumbForever() {
    std::vector<std::string> out;
    for (const FontBakeEvidence& e : fontBakeCrumbEvidence())
        if (e.deaths >= kFontBakeDeathsMax) out.push_back(e.path);
    return out;
}
static void fontBakeCrumbWrite(const std::vector<std::string>& paths) {
    const std::string p = fontBakeCrumbPath();
    if (p.empty() || paths.empty()) return;
    const unsigned long me = currentPid();
    std::vector<std::string> keep;
    std::vector<std::pair<std::string, int>> carried;   // path -> deaths taken over
    for (const FontBakeLine& L : fontBakeCrumbLines()) {
        if (L.who == me) continue;                      // ours: replaced below
        // EVERY OTHER PROCESS'S LINE IS KEPT, alive or dead. Turning a dead
        // one into a record is a separate act with its own meaning - "this
        // start read that line and acted on it" - and it is done by
        // fontBakeCrumbAccount() below, at the one place that does the reading.
        // It used to be done here, and this function returns early when there
        // is nothing to bake, which is what made it wrong.
        //
        // The exception is a RECORD for a path we are about to bake: this
        // attempt IS that record's retry, so the count moves into our own line
        // and the record goes. If we come back, fontBakeCrumbClear() takes our
        // line and the file is rehabilitated; if we do not, our line carries
        // the count and the next start accounts the second death.
        if (L.who == 0 &&
            std::find(paths.begin(), paths.end(), L.path) != paths.end()) {
            carried.push_back({ L.path, L.deaths });
            continue;
        }
        keep.push_back(L.raw);
    }
    std::ofstream f(pathFromUtf8(p), std::ios::binary | std::ios::trunc);
    if (!f) return;
    for (const std::string& s : keep) f << s << "\n";
    for (const std::string& s : paths) {
        int d = 0;
        for (const auto& c : carried) if (c.first == s) d = std::max(d, c.second);
        f << me << "#" << d << " " << s << "\n";
    }
    // Flushed and closed before the caller bakes anything: a breadcrumb still
    // sitting in a stdio buffer when the process dies is not a breadcrumb.
    f.flush();
}
// ...and the deaths this start has READ AND ACTED ON become records here.
//
// Called from main() between the choice and the bake, on every start - a start
// that chose NO font at all must account exactly like one that chose a file,
// or the start after it reads the same evidence and takes the same decision for
// ever. (That is why this is not part of fontBakeCrumbWrite, which returns
// early when there is nothing to bake.)
//
// Our own line and other live windows' lines are left exactly as they are: the
// first is this bake in progress, which only fontBakeCrumbClear() may remove,
// and the second is somebody else's.
static void fontBakeCrumbAccount() {
    const std::string p = fontBakeCrumbPath();
    if (p.empty()) return;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(pathFromUtf8(p), ec)) return;
    const std::vector<FontBakeEvidence> ev = fontBakeCrumbEvidence();
    bool fresh = false;
    for (const FontBakeEvidence& e : ev) if (e.fresh) fresh = true;
    if (!fresh) return;                  // nothing new: leave the file alone
    // The lines that are NOT evidence are the ones that stay as they are: this
    // process's own in-flight line, and other live windows'.
    const unsigned long me = currentPid();
    std::vector<std::string> keep;
    for (const FontBakeLine& L : fontBakeCrumbLines())
        if (L.who == me || (L.who != 0 && pidAlive(L.who))) keep.push_back(L.raw);
    // No "remove the file" branch: `fresh` is true, so the evidence is not
    // empty, so there is at least one record to write. The branch that used to
    // be here could not be reached (review round 7 P3); the file is removed by
    // fontBakeCrumbClear(), which is the function whose job that is.
    std::ofstream f(pathFromUtf8(p), std::ios::binary | std::ios::trunc);
    if (!f) return;
    for (const std::string& s : keep) f << s << "\n";
    for (const FontBakeEvidence& e : ev) f << "0#" << e.deaths << " " << e.path << "\n";
}
// OUR LINES ONLY. A second window finishing its bake must not delete the
// breadcrumb this one is still flying on.
static void fontBakeCrumbClear() {
    const std::string p = fontBakeCrumbPath();
    if (p.empty()) return;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(pathFromUtf8(p), ec)) return;
    // THROUGH THE ONE PARSER, which is what the heading above claims and what
    // this function used to disprove: it read the lines by hand, which is a
    // second spelling of the format and treated a malformed line differently
    // from every other reader (review round 7 P3).
    std::vector<std::string> keep;
    {
        const unsigned long me = currentPid();
        for (const FontBakeLine& L : fontBakeCrumbLines())
            if (L.who != me) keep.push_back(L.raw);   // other windows' lines AND records
    }
    if (keep.empty()) { std::filesystem::remove(pathFromUtf8(p), ec); return; }
    std::ofstream f(pathFromUtf8(p), std::ios::binary | std::ios::trunc);
    if (!f) return;
    for (const std::string& s : keep) f << s << "\n";
}

static unsigned long currentPid() {
#if defined(_WIN32)
    return (unsigned long)GetCurrentProcessId();
#else
    return (unsigned long)getpid();
#endif
}

static bool pidAlive(unsigned long pid) {
    if (!pid) return false;
#if defined(_WIN32)
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED;  // alive, just not ours
    DWORD code = 0;
    bool alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    CloseHandle(h);
    return alive;
#else
    return kill((pid_t)pid, 0) == 0 || errno == EPERM;
#endif
}

// slot 1 = the name every existing session and script already knows
static std::string slotAutosaveName(int n) {
    return n <= 1 ? "autosave.vsession"
                  : "autosave-" + std::to_string(n) + ".vsession";
}
static std::string slotLockPath(const std::string& dir, int n) {
    return dir + "/autosave-" + std::to_string(n) + ".lock";
}
static unsigned long lockPid(const std::string& lockPath) {   // 0 = unreadable
    std::vector<uint8_t> b;
    if (!readFileBytes(lockPath, b)) return 0;
    return strtoul(std::string(b.begin(), b.end()).c_str(), nullptr, 10);
}
// O_EXCL IS the claim: two instances racing for one slot cannot both win it.
static bool createLockExcl(const std::string& lockPath, unsigned long pid) {
#if defined(_WIN32)
    int fd = _wopen(pathFromUtf8(lockPath).wstring().c_str(),
                    _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
    int fd = open(pathFromUtf8(lockPath).c_str(), O_CREAT | O_EXCL | O_WRONLY, 0644);
#endif
    if (fd < 0) return false;
    std::string s = std::to_string(pid);
#if defined(_WIN32)
    _write(fd, s.data(), (unsigned)s.size());
    _close(fd);
#else
    ssize_t ign = write(fd, s.data(), s.size()); (void)ign;
    close(fd);
#endif
    return true;
}
// Claim the lowest free slot under dir. A slot is free when its lock is absent
// or stale (its PID is dead). Losing the re-claim race to another starting
// instance just moves on to the next slot.
static int claimAutosaveSlot(const std::string& dir, std::string& lockPathOut) {
    unsigned long self = currentPid();
    for (int n = 1; n <= 64; n++) {
        std::string lp = slotLockPath(dir, n);
        if (createLockExcl(lp, self)) { lockPathOut = lp; return n; }
        if (pidAlive(lockPid(lp))) continue;       // that instance is running
        std::error_code ec;                        // stale: reclaim it
        std::filesystem::remove(pathFromUtf8(lp), ec);
        if (createLockExcl(lp, self)) { lockPathOut = lp; return n; }
    }
    lockPathOut.clear();     // 64 live instances, or an unwritable config dir:
    return 1;                // behave like the historic single instance
}
static void releaseAutosaveLock() {
    if (g_instanceLockPath.empty()) return;
    std::error_code ec;
    std::filesystem::remove(pathFromUtf8(g_instanceLockPath), ec);
    g_instanceLockPath.clear();
}

// ---- crash / exit safety net -------------------------------------------------
// The work that is expensive to redo is the arrangement (which files, which
// ROIs, which range), not the pixels: autosave it so a crash costs nothing.
static std::string autosavePath() {
    std::string dir = viewerConfigDir();
    if (dir.empty()) return {};
    return dir + "/" + slotAutosaveName(g_instanceSlot);
}

// The recovery offer: the NEWEST autosave under dir that no LIVE instance owns.
// A lock held by selfPid is ours - offering our own previous session is what a
// start does with it (#319); a lock held by another live PID means that
// window is running and rewriting its file right now, and restoring it would
// fork a session that is still open. nameOut says WHICH file is being offered,
// because with several candidates "last session" alone no longer names one.
// A 0-byte file is passed over: it is a crash file (openCrashFile) created by a
// start that never had anything open, newer than every real one and holding
// nothing - offering it would hide the session the user actually left.
static std::string recoveryOfferIn(const std::string& dir, unsigned long selfPid,
                                   std::string* nameOut) {
    if (nameOut) nameOut->clear();
    if (dir.empty()) return {};
    std::string best, bestName;
    std::filesystem::file_time_type bestT{};
    std::error_code ec;
    for (int n = 1; n <= 64; n++) {
        std::string name = slotAutosaveName(n);
        std::filesystem::path p = pathFromUtf8(dir + "/" + name);
        if (!std::filesystem::exists(p, ec)) continue;
        unsigned long owner = lockPid(slotLockPath(dir, n));
        if (owner && owner != selfPid && pidAlive(owner)) continue;  // live, not us
        const uintmax_t bytes = std::filesystem::file_size(p, ec);
        if (ec || bytes == 0) continue;                               // nothing in it
        std::filesystem::file_time_type t = std::filesystem::last_write_time(p, ec);
        if (ec) continue;
        if (best.empty() || t > bestT) { best = (dir + "/" + name); bestName = name; bestT = t; }
    }
    if (nameOut) *nameOut = bestName;
    return best;
}

static void autosaveSession() {
    std::string p = autosavePath();
    if (!p.empty() && !app.images.empty()) saveSession(p, true);
}

// ---- preferences -------------------------------------------------------------
// How the app behaves, as opposed to what is open: it belongs to the user, not to
// a session file, and must survive a machine that never gets a clean shutdown.
static std::string prefsPath() {
    std::string p = autosavePath();
    if (p.empty()) return p;
    size_t slash = p.find_last_of("/\\");
    return p.substr(0, slash == std::string::npos ? 0 : slash + 1) + "prefs.txt";
}

// ---- the window's own geometry ----------------------------------------------
// The panels remember where they are (layout.ini); the window around them did
// not, so every start began by dragging it back to the size it had yesterday.
// It goes in prefs.txt with everything else that answers "how does this app
// come up" - one file, one writer, one place to look.
//
// UNITS, because the two disagree exactly when it matters. The SIZE is stored
// in LOGICAL pixels: screen coordinates divided by the same uiScale startup
// derives from the monitor's content scale (1.0 on macOS, where Cocoa's
// coordinates are already points). What the user chose when they sized the
// window is an amount of CONTENT - this many rows of the Files list beside a
// canvas this wide - and holding that same content at 200 % takes twice the
// physical pixels. Storing logical is what makes a size chosen on the 4K dock
// still mean the same window on the laptop panel. The POSITION is stored raw:
// desktop coordinates are a single global space, and scaling a location in it
// would only move the window somewhere nobody asked for.
struct WinRect { int x = 0, y = 0, w = 0, h = 0; };

static const int WIN_DEF_W  = 1600, WIN_DEF_H  = 1000;  // the size before any of this
static const int WIN_MIN_W  = 640,  WIN_MIN_H  = 400;   // a saved 1x1 is not a window
static const int WIN_GRAB_W = 160,  WIN_GRAB_H = 32;    // the strip you drag it by

static long long rectOverlap(const WinRect& a, const WinRect& b) {
    long long w = std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x);
    long long h = std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y);
    return w > 0 && h > 0 ? w * h : 0;
}

// Monitors get unplugged. A window restored onto a screen that is no longer
// there cannot be reached with a mouse, and that is strictly worse than
// forgetting where it was - the user who hits it has no way back except editing
// prefs.txt by hand. So the saved rectangle has to earn its position:
//
//   * the monitor whose work area holds the most of it decides everything (work
//     area, so the taskbar or dock is already out of the way);
//   * the POSITION is kept only if at least a quarter of the window lands in
//     that work area AND a 160x32 strip along its top edge - the part you grab
//     to drag it - is inside as well. The strip is measured downwards from the
//     window's CONTENT top, which is what GLFW reports and sets; a system title
//     bar sits in the frame just above it, so "content top at or below the work
//     area top" is the honest form of "the title bar is reachable";
//   * failing either test the position is dropped and the window manager places
//     the window as it would on a first run. The SIZE still comes back: it is
//     what the user actually complained about, and a size cannot be off-screen;
//   * the size is clamped to that work area either way, so a window sized on a
//     4K screen never comes up larger than the panel it is restored onto.
//
// positionsKnown is false where the platform has no window POSITIONS to speak
// of - Wayland, where a client may neither read nor set where it is, so the
// saved x/y are zeros and every monitor's work area may be reported at the
// origin. The overlap arithmetic above is then meaningless (a saved rectangle
// "overlaps" whichever monitor happens to be first), and running it would
// answer a question about placement that this platform does not have. What is
// still true, and is exactly the half of #257 the user saw, is that the SIZE
// must fit: it is clamped against the first monitor's work area - GLFW promises
// the primary monitor is first - and no position is ever returned.
//
// Returns true when the caller should apply r.x/r.y as well as r.w/r.h. Pure,
// and tested that way (--newwin-selftest N8, --uiscale-selftest U6): a monitor
// set that no longer contains the saved rectangle is the case nobody can
// reproduce by hand later.
static bool fitSavedWindow(WinRect& r, const std::vector<WinRect>& work,
                           bool positionsKnown = true) {
    r.w = std::max(r.w, WIN_MIN_W);
    r.h = std::max(r.h, WIN_MIN_H);
    if (work.empty()) return false;          // nothing answered: keep the size, place it nowhere
    if (!positionsKnown) {                   // Wayland: the size still has to fit
        r.w = std::min(r.w, work[0].w);
        r.h = std::min(r.h, work[0].h);
        return false;
    }
    size_t best = 0;
    long long bestOv = 0;
    for (size_t i = 0; i < work.size(); i++) {
        long long ov = rectOverlap(r, work[i]);
        if (ov > bestOv) { bestOv = ov; best = i; }
    }
    // No overlap anywhere: the primary still gets to bound the size.
    const WinRect& wa = work[bestOv > 0 ? best : 0];
    long long area = (long long)r.w * r.h;
    int grabW = std::min(r.x + r.w, wa.x + wa.w) - std::max(r.x, wa.x);
    int grabH = std::min(r.y + WIN_GRAB_H, wa.y + wa.h) - std::max(r.y, wa.y);
    bool keep = bestOv * 4 >= area && grabW >= WIN_GRAB_W && grabH >= WIN_GRAB_H;
    r.w = std::min(r.w, wa.w);
    r.h = std::min(r.h, wa.h);
    if (!keep) return false;
    // Kept, but not allowed to hang off the screen it was kept for.
    r.x = std::clamp(r.x, wa.x, wa.x + wa.w - r.w);
    r.y = std::clamp(r.y, wa.y, wa.y + wa.h - r.h);
    return true;
}

// Every preference the user has ever set, in the order loadPrefs reads them.
// Split out of savePrefs for the same reason writeSessionTo is split out of
// saveSession: the bytes are one thing and getting them onto the disk safely is
// another, and only the second one has a failure worth talking about.
//
// THE PREFS.TXT LAYER, KEPT APART FROM THE EFFECTIVE STATE. This is phase④'s
// half of the "prefs 焼付き" leak (settings-inventory §11): App's fields carry
// the RESOLVED value - built-in default, then prefs.txt, then settings.jsonc,
// then a flag, then (for gamma/grid) the loaded .vsession - and prefs.txt used
// to be written straight out of them. So toggling ONE unrelated checkbox baked
// every File/CLI value of that run into this machine's preferences, where it
// then outlived the file or the flag that set it and could not be told from a
// choice the user had made. Deleting the key from settings.jsonc did not hand
// the toggle back, which is #50's own symptom produced by the layering that was
// supposed to end it.
//
// So prefs.txt is written from THIS record - what the lower layer held - and a
// key only takes its live App value once a GUI change in this run has actually
// made it this machine's answer. Which keys those are is decided one file over,
// in core/app/settings.inc, beside the origin ledger that knows who spoke:
// prefsToWrite() hands back this struct with exactly those fields replaced.
// gamma/grid were the first two fields here and are no longer special.
struct PrefsBase {
    int themeVariant = 0, themeAccent = 0;
    bool compactUi = true;
    bool dragPans = false, wheelZoomPlain = false, fitOnSwitch = false;
    bool watchEnabled = true, watchAutoReload = false;
    int watchIntervalSec = 5;            // board row 297
    int seqLoadMode = 0;
    int folderScanDepth = 6;
    bool showFps = false;
    bool lowBandwidth = false;
    float memBudgetGB = 0;
    int procPolicy = 0;
    std::string linUnit = "lx";
    float dispGamma = 1.0f;
    float uiScaleOverride = 0;
    bool showGrid = false;
    int frameMode = 1;
    bool rbFlat = false, rbTree = false, rbNatural = true;
    int folderClick = 0;                 // board row 136
    int temporalLayout = 0;              // #320 (App::TlOverlay)
    std::string remoteExe, pythonExe;
    std::vector<std::string> readerPlaces;
    // The two keys that had no prefs.txt line at all until phase④ closed
    // "repoUrl / editor do not survive a restart". They have no App field -
    // settings.inc owns the variables - so loadPrefs fills them HERE and that
    // is the layer settings.inc falls back to when the file stops naming them.
    std::string repoUrl, editorCmd;
    // ...and 板306's font override, for the same reason: util.inc owns the
    // variable (it is the file that reads it), so this is the layer
    // settings.inc falls back to when settings.jsonc stops naming it.
    std::string fontPath;
};
static PrefsBase g_prefsBase;
// Inactive until the lower layer has actually been captured. main() captures it
// immediately after loadPrefs(), i.e. BEFORE settings.jsonc and the flags, so in
// a real run this record is prefs.txt itself. While it is inactive - a scripted
// or windowless run that never called either - prefs writing keeps its
// historical behaviour and emits App's effective values, so a test that pokes a
// field and saves still round-trips exactly as it did.
static bool g_prefsBaseActive = false;

// Defined in core/app/settings.inc, which is where SKey, the origin ledger and
// the "the GUI changed this one" ledger live; declared here because writePrefsTo
// is the caller and this file is included first. Hands back g_prefsBase with the
// GUI-owned fields replaced by App's live values.
static PrefsBase prefsToWrite();
// ...and the watcher that decides which keys the answer above lets through.
// savePrefs() runs it FIRST rather than trusting the frame loop to have run it:
// a dozen places (the Connect dialog, the Browse header, the bookmark star) call
// savePrefs directly, in the same frame they changed a preference, and a save
// that happened before the change was noticed would write the layer under it.
static int settingsPollGuiChanges();

static void capturePrefsBase() {
    g_prefsBase.themeVariant = app.themeVariant;
    g_prefsBase.themeAccent = app.themeAccent;
    g_prefsBase.compactUi = app.compactUi;
    g_prefsBase.dragPans = app.dragPans;
    g_prefsBase.wheelZoomPlain = app.wheelZoomPlain;
    g_prefsBase.fitOnSwitch = app.fitOnSwitch;
    g_prefsBase.watchEnabled = app.watchEnabled;
    g_prefsBase.watchAutoReload = app.watchAutoReload;
    g_prefsBase.watchIntervalSec = app.watchIntervalSec;
    g_prefsBase.seqLoadMode = app.seqLoadMode;
    g_prefsBase.folderScanDepth = app.folderScanDepth;
    g_prefsBase.showFps = app.showFps;
    g_prefsBase.lowBandwidth = app.lowBandwidth;
    g_prefsBase.memBudgetGB = app.memBudgetGB;
    g_prefsBase.procPolicy = app.procPolicy;
    g_prefsBase.linUnit = app.lin.unit;
    g_prefsBase.dispGamma = app.dispGamma;
    g_prefsBase.uiScaleOverride = app.uiScaleOverride;
    g_prefsBase.showGrid = app.showGrid;
    g_prefsBase.frameMode = app.frameMode;
    g_prefsBase.rbFlat = app.rbFlat;
    g_prefsBase.rbTree = app.rbTree;
    g_prefsBase.rbNatural = app.rbNatural;
    g_prefsBase.folderClick = app.folderClick;
    g_prefsBase.temporalLayout = app.temporalLayout;
    g_prefsBase.remoteExe = app.remoteExe;
    g_prefsBase.pythonExe = app.pythonExe;
    g_prefsBase.readerPlaces = app.readerPlaces;
    // repoUrl / editorCmd are NOT copied: they have no App field, loadPrefs put
    // them here already, and settings.inc reads them back out of this record.
    g_prefsBaseActive = true;
}

static void writePrefsTo(std::ostream& f) {
    // One record, decided once (prefsToWrite), so no line below can accidentally
    // reach for an effective value the layer above set.
    const PrefsBase P = prefsToWrite();
    f << "viewer-prefs 1\n";
    f << "theme " << P.themeVariant << " " << P.themeAccent << "\n";
    f << "compact " << (P.compactUi ? 1 : 0) << "\n";
    f << "dragpans " << (P.dragPans ? 1 : 0) << "\n";
    f << "wheelzoom " << (P.wheelZoomPlain ? 1 : 0) << "\n";
    f << "fitonswitch " << (P.fitOnSwitch ? 1 : 0) << "\n";
    f << "watchfiles " << (P.watchEnabled ? 1 : 0) << "\n";
    f << "watchauto " << (P.watchAutoReload ? 1 : 0) << "\n";
    f << "watchinterval " << P.watchIntervalSec << "\n";
    f << "seqload " << P.seqLoadMode << "\n";
    f << "scandepth " << P.folderScanDepth << "\n";
    f << "showfps " << (P.showFps ? 1 : 0) << "\n";
    f << "lowbandwidth " << (P.lowBandwidth ? 1 : 0) << "\n";
    f << "membudget " << P.memBudgetGB << "\n";
    f << "procpolicy " << P.procPolicy << "\n";
    f << "linunit " << P.linUnit << "\n";
    f << "gamma " << displayGammaText(P.dispGamma) << "\n";
    // #257. The REQUEST, not the resolved scale: 0 means "work it out from the
    // display", and writing back the 2.0 that was worked out would turn an
    // automatic choice into a permanent one the first time this file is saved -
    // and the next display would then be wrong with nothing saying it had ever
    // been automatic.
    f << "uiscale " << fmtExact(P.uiScaleOverride) << "\n";
    f << "grid " << (P.showGrid ? 1 : 0) << "\n";
    f << "frame " << P.frameMode << "\n";
    // Board row 136. Written unconditionally like every other enumerated
    // preference: 0 is the default and writing it changes nothing today, but the
    // line is what lets a later default move without silently moving this user.
    f << "folderclick " << P.folderClick << "\n";
    // #309: the histogram's drag switch and its linked-range option. Written
    // from App directly, like `window`: settings.jsonc has no key for either,
    // so there is no lower layer for a live value to leak over.
    f << "histdrag " << app.histDragMode << "\n";
    f << "histzoomrange " << (app.histZoomSetsRange ? 1 : 0) << "\n";
    // #320, written unconditionally for folderclick's reason above.
    f << "temporallayout " << P.temporalLayout << "\n";
    // The window: logical size, raw position, then the maximized flag (see
    // fitSavedWindow). Written only once a real window has reported a geometry,
    // so a run that never samples one - every scripted run - hands back exactly
    // the bytes it read.
    if (app.winW > 0 && app.winH > 0)
        f << "window " << app.winX << " " << app.winY << " "
          << app.winW << " " << app.winH << " " << (app.winMax ? 1 : 0) << "\n";
    f << "rbflat " << (P.rbFlat ? 1 : 0) << "\n";
    // ("rbadv" - the Browse drawer's open/closed state - is no longer written.
    //  A prefs file that still carries one is read and ignored, below.)
    f << "rbtree " << (P.rbTree ? 1 : 0) << "\n";
    f << "rbnatural " << (P.rbNatural ? 1 : 0) << "\n";
    // remote.repoUrl / readers.editor (phase④). They had no prefs.txt line, so a
    // value typed into the Preferences panel was gone at the next start - the
    // panel offered an edit it could not keep. Written only when set: empty is
    // "not set" for both (判断9), and an empty line would be a third state.
    if (!P.repoUrl.empty()) f << "repourl " << P.repoUrl << "\n";
    if (!P.editorCmd.empty()) f << "editor " << P.editorCmd << "\n";
    // appearance.fontPath (板306 C), written for those same two reasons. Only
    // when set: empty means "search the usual places", so an empty line would
    // be a third state that means neither.
    if (!P.fontPath.empty()) f << "fontpath " << P.fontPath << "\n";
    // paths may contain spaces: value is the rest of the line
    if (!P.remoteExe.empty()) f << "remoteexe " << P.remoteExe << "\n";
    if (!app.lastRemoteUrl.empty()) f << "remoteurl " << app.lastRemoteUrl << "\n";
    for (const auto& b : app.rbBookmarks) f << "rbookmark " << b << "\n";
    for (const auto& r : app.rbRecents)   f << "rbrecent " << r << "\n";
    // #307: File > Recent Sessions, most recent first. History, like rbrecent.
    for (const auto& r : app.sessionRecents) f << "sessionrecent " << r << "\n";
    if (!P.pythonExe.empty()) f << "pythonexe " << P.pythonExe << "\n";
    // §4.13.2: the registered reader places, IN ORDER - the order is the setting
    // as much as the paths are, because first-match-wins is only answerable when
    // the order holds still. ("readerdir", the single folder these replaced, is
    // read once more below and then written out here as a place; it is never
    // written again, so an old prefs.txt is migrated by being loaded and saved.)
    for (const auto& p : P.readerPlaces) f << "readerplace " << p << "\n";
    // §4.12: path -> reader, most recent first. A TAB separates them because
    // both halves can contain spaces and only one of them can contain a tab
    // (no filesystem this tool runs on puts one in a path).
    for (const auto& m : app.readerMemo) f << "readerfor " << m.path << "\t" << m.spec << "\n";
}

static void savePrefs() {
    // Reconcile before writing. Whoever is calling may have changed a preference
    // one line ago, and prefsToWrite() only lets a key's live value through once
    // that change has been NOTICED - so a save that skipped this would write the
    // layer underneath the change it was called to persist. Costs one comparison
    // per readable key, and returns 0 when the frame loop already did it.
    settingsPollGuiChanges();
    if (g_secondary) {
        // Secondary windows read prefs but never write them: prefs.txt is one
        // file and last-writer-wins, so a spawned scratch window saving on exit
        // would overwrite what the main window meant to keep. Said once, in the
        // log rather than a toast: it is an explanation, not an event.
        static bool said = false;
        if (!said) {
            said = true;
            logMsg("prefs are read-only in a secondary window");
        }
        return;
    }
    std::string p = prefsPath();
    if (p.empty()) return;
    // Beside the file, then over it - the same mechanism saveSession uses and
    // for a worse case. An ofstream on the TARGET truncates, so from that line
    // until the last byte lands there was no whole prefs.txt anywhere, and this
    // is the file that is rewritten on every toggle and once more on the way
    // out, i.e. during shutdown, which is precisely when a machine gets
    // switched off. There is also no second copy of it: a lost session is the
    // one the user saved by hand and can save again, a lost prefs.txt is every
    // preference they have ever set, their bookmarks and their recents.
    std::string why;
    if (!writeFileAtomically(p, [](std::ostream& f) { writePrefsTo(f); }, &why))
        // In the log, never a toast: this runs on every toggle and from the
        // exit path, where a toast would be drawn into a window that is already
        // going away. The news is the same as the session's - the file they had
        // is still the file they have - and logMsg drops an immediate repeat,
        // so a disk that stays full says it once.
        logMsg("preferences NOT saved: " + why +
               " - the previous prefs.txt is unchanged", true);
}

// ---- File > Recent Sessions (#307) ------------------------------------------
// The named sessions this user saved or opened, most recent first. A session
// could always be loaded - File > Open, drag & drop, Browse, --session all reach
// openPath's .vsession branch - but nothing on the File menu said so, and the
// one session item that did open something only ever opened the AUTOSAVE.
// These are the rows that remember the other kind.
//
// The autosave is kept OUT on purpose: it is rewritten every 60 s, so letting it
// in would push every session the user named off the end of an 8-row list. It
// has a row of its own above them instead (lastAutosaveRow, #319).
static const size_t SESSION_RECENT_MAX = 8;

// The comparison form: one file reached through two spellings (a dialog's
// backslashes, a drop's forward slashes, a different case) is ONE row, not two
// - on Windows, where those ARE one file. On POSIX a backslash is an ordinary
// character of a name and case is significant, so nothing is folded there.
// macOS included: its default volume ignores case, but case-sensitive APFS
// volumes exist, and folding there could merge two different files into one
// row - where not folding costs at most a second row for one file.
static std::string sessionRecentKey(const std::string& p) {
    std::string s = p;
#if defined(_WIN32)
    std::replace(s.begin(), s.end(), '\\', '/');
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
#endif
    return s;
}
// The stored form: absolute and normalised, so a --session given relative to
// one working directory still names the same file from the next one.
static std::string sessionRecentSpelling(const std::string& p) {
    std::error_code ec;
    std::filesystem::path a = std::filesystem::absolute(pathFromUtf8(p), ec);
    if (ec) return p;
    return a.lexically_normal().generic_u8string();
}
// Pure, so the selftest can drive it without a prefs.txt: the newest goes in
// front, an earlier row for the same file goes away, the oldest falls off.
static void sessionRecentPush(std::vector<std::string>& v, const std::string& p) {
    const std::string k = sessionRecentKey(p);
    v.erase(std::remove_if(v.begin(), v.end(),
                           [&](const std::string& q) { return sessionRecentKey(q) == k; }),
            v.end());
    v.insert(v.begin(), p);
    if (v.size() > SESSION_RECENT_MAX) v.resize(SESSION_RECENT_MAX);
}
// The loader's half: rows arrive oldest-LAST, so they go on the end - under the
// same one-row-per-file rule and the same cap.
static void sessionRecentAppend(std::vector<std::string>& v, const std::string& p) {
    const std::string k = sessionRecentKey(p);
    for (const auto& q : v) if (sessionRecentKey(q) == k) return;
    if (v.size() < SESSION_RECENT_MAX) v.push_back(p);
}
// An autosave of ANY instance slot (slotAutosaveName) in the config directory.
// A copy of autosave.vsession somewhere else is a file the user moved and named
// by doing so, and is an ordinary session.
static bool isAutosaveSessionPath(const std::string& p, const std::string& cfgDir) {
    if (cfgDir.empty()) return false;
    const std::string s = sessionRecentKey(sessionRecentSpelling(p));
    std::string d = sessionRecentKey(sessionRecentSpelling(cfgDir));
    while (d.size() > 1 && d.back() == '/') d.pop_back();
    const size_t slash = s.find_last_of('/');
    if (slash == std::string::npos || s.compare(0, slash, d) != 0 || slash != d.size())
        return false;
    const std::string name = s.substr(slash + 1);
    if (name == sessionRecentKey(slotAutosaveName(1))) return true;
    const std::string pre = "autosave-", suf = ".vsession";
    if (name.size() <= pre.size() + suf.size() || name.compare(0, pre.size(), pre) != 0 ||
        name.compare(name.size() - suf.size(), suf.size(), suf) != 0)
        return false;
    for (size_t i = pre.size(); i < name.size() - suf.size(); i++)
        if (!std::isdigit((unsigned char)name[i])) return false;
    return true;
}
// A save or an open of p SUCCEEDED: remember it, and persist at once - prefs.txt
// is written on every change, not only on the way out (a machine that is switched
// off still had its sessions). Returns false when p is not remembered (the
// autosave).
static bool noteRecentSession(const std::string& p) {
    if (p.empty() || isAutosaveSessionPath(p, viewerConfigDir())) return false;
    sessionRecentPush(app.sessionRecents, sessionRecentSpelling(p));
    savePrefs();
    return true;
}
static void clearRecentSessions() {
    app.sessionRecents.clear();
    savePrefs();
}
// One row of the submenu. The NAME first - it is what the user gave the file
// and what they are looking for - then the folder that tells two run3.vsession
// apart, then "(missing)" for a file that has gone since it was remembered (the
// row is drawn disabled, i.e. grey; Clear is how it goes away).
static std::string recentSessionLabel(const std::string& p, bool exists) {
    std::string s = baseName(p);
#if defined(_WIN32)
    const size_t slash = p.find_last_of("/\\");
#else
    const size_t slash = p.find_last_of('/');
#endif
    if (slash != std::string::npos && slash > 0) s += "  -  " + p.substr(0, slash);
    if (!exists) s += "  (missing)";
    return s;
}
static bool recentSessionExists(const std::string& p) {
    std::error_code ec;
    return std::filesystem::is_regular_file(pathFromUtf8(p), ec);
}

// "(missing)" without stalling the frame. A remembered session can live on an
// SMB/NFS share that has gone away, and a stat() against one blocks for as long
// as the OS takes to give up - seconds - so the submenu must not stat a row per
// frame. Instead the rows are probed ONCE per opening of the submenu, on a
// worker, and the menu draws from the result: a row the probe has not answered
// yet is drawn as present (no "(missing)", clickable - a click on a file that
// turns out to be gone gets openPath's own refusal, which names it).
//
// AT MOST ONE PROBE IN FLIGHT. A probe stuck on a dead share is not joined and
// not replaced: an opening that finds one still running starts none and keeps
// drawing from it (its rows answer "not known" until it finishes), so opening
// and closing the menu against a dead share cannot pile threads up.
//
// AT EXIT the worker is detached and is never waited for. It owns nothing but
// its shared RecentProbe and touches no App state, so the process ending while
// it is blocked inside stat() - which the OS then simply terminates - loses
// nothing and cannot hold the shutdown up.
struct RecentProbe {
    std::vector<std::string> paths;  // the list as it was when the menu opened
    std::vector<char> exists;        // filled by the worker, read after `done`
    std::atomic<bool> done{false};
};
static std::shared_ptr<RecentProbe> g_recentProbe;
static int g_recentProbeLastFrame = -2;   // the last frame the submenu was open in
static int g_recentProbeLaunches = 0;     // how many probes were started (selftest)
// What the worker asks of each row. A pointer so the selftest can stand in a
// SLOW one (a dead share, on demand); the product never changes it.
static bool (*g_recentProbeExists)(const std::string&) = recentSessionExists;

// Called by the submenu on every frame it is open, with ImGui's frame number.
// A frame that does not directly follow the last open one is a new opening, and
// only that starts a probe.
static void recentSessionsMenuFrame(int frame) {
    const bool opening = frame != g_recentProbeLastFrame + 1;
    g_recentProbeLastFrame = frame;
    if (!opening) return;
    if (g_recentProbe && !g_recentProbe->done.load(std::memory_order_acquire))
        return;                           // one is still out there: reuse it
    auto pr = std::make_shared<RecentProbe>();
    pr->paths = app.sessionRecents;
    pr->exists.assign(pr->paths.size(), 1);
    g_recentProbe = pr;
    g_recentProbeLaunches++;
    bool (*probe)(const std::string&) = g_recentProbeExists;
    std::thread([pr, probe]() {
        for (size_t i = 0; i < pr->paths.size(); i++)
            pr->exists[i] = probe(pr->paths[i]) ? 1 : 0;
        pr->done.store(true, std::memory_order_release);
    }).detach();
}
// 1 there, 0 missing, -1 not known yet (the probe is running, or the list has
// changed under it since the menu opened).
static int recentSessionState(size_t i) {
    std::shared_ptr<RecentProbe> pr = g_recentProbe;
    if (!pr || !pr->done.load(std::memory_order_acquire)) return -1;
    if (i >= pr->paths.size() || i >= app.sessionRecents.size() ||
        pr->paths[i] != app.sessionRecents[i])
        return -1;
    return pr->exists[i];
}
// openPath's own test for its .vsession branch, as a name: the open dialog's
// selection is ordered by it (openSelection), so the two cannot disagree.
static bool isSessionFileName(const std::string& p) {
    static const char suf[] = ".vsession";
    const size_t n = sizeof suf - 1;
    if (p.size() < n) return false;
    for (size_t i = 0; i < n; i++)
        if (std::tolower((unsigned char)p[p.size() - n + i]) != suf[i]) return false;
    return true;
}
// What is open, in the layer canon's words (docs/terminology.md): stacks with
// their frame count, and the frames that stand alone - "Close Image" calls
// those images, so this does too. One 50-frame stack is "1 stack (50 frames)",
// never "50 images". Previews are not opens and are not counted. "" when
// nothing is open.
static std::string openContentsPhrase() {
    std::vector<int> seqs;
    int stackFrames = 0, images = 0;
    for (const auto& d : app.images) {
        if (d->preview) continue;
        if (d->seqId == 0) { images++; continue; }
        stackFrames++;
        if (std::find(seqs.begin(), seqs.end(), d->seqId) == seqs.end()) seqs.push_back(d->seqId);
    }
    auto n = [](int k, const char* one, const char* many) {
        return std::to_string(k) + " " + (k == 1 ? one : many);
    };
    std::string s;
    if (!seqs.empty())
        s = n((int)seqs.size(), "stack", "stacks") + " (" + n(stackFrames, "frame", "frames") + ")";
    if (images > 0) s += (s.empty() ? "" : " and ") + n(images, "image", "images");
    return s;
}
// Where File > Open Session... starts: the folder of the last session saved or
// opened. A folder that has gone since is passed over for the next one; with
// none left the dialog starts where the OS would have started it ("").
static std::string sessionDialogStartDir() {
    std::error_code ec;
    for (const auto& p : app.sessionRecents) {
        std::filesystem::path d = pathFromUtf8(p).parent_path();
        if (!d.empty() && std::filesystem::is_directory(d, ec)) return d.u8string();
    }
    return {};
}

// Keys the last loadPrefs() did not recognise, in file order. A key that
// writePrefsTo emits and loadPrefs drops is a setting that silently reverts,
// which is a defect and not a compatibility case - N11 asserts this list is
// empty for the file the writer itself produces. Reading a key that is NOT
// written is the opposite and is legitimate (a migration): that direction is
// deliberately not policed here. Whether an unknown key should also be named
// on screen is #50 §9-6 and is not decided yet, so nothing outside the test
// looks at this.
static std::vector<std::string> g_prefsUnknownKeys;

static void loadPrefs() {
    g_prefsUnknownKeys.clear();
    // The two keys with no App field of their own (phase④). They live in this
    // record because settings.inc, which owns the variables, falls back to it
    // when the settings file stops naming them - so "no prefs.txt" has to mean
    // "no lower layer" rather than "whatever the last read left here".
    g_prefsBase.repoUrl.clear();
    g_prefsBase.editorCmd.clear();
    g_prefsBase.fontPath.clear();
    std::vector<uint8_t> buf;
    std::string p = prefsPath();
    if (p.empty() || !readFileBytes(p, buf)) return;
    std::istringstream ss(std::string(buf.begin(), buf.end()));
    std::string line;
    std::getline(ss, line);                       // header
    if (line.compare(0, 13, "viewer-prefs ") != 0) return;
    while (std::getline(ss, line)) {
        std::istringstream ls(line);
        std::string key; ls >> key;
        int v = 0;
        if      (key == "theme")       { ls >> app.themeVariant >> app.themeAccent; }
        else if (key == "compact")     { ls >> v; app.compactUi = v != 0; }
        else if (key == "dragpans")    { ls >> v; app.dragPans = v != 0; }
        else if (key == "wheelzoom")   { ls >> v; app.wheelZoomPlain = v != 0; }
        else if (key == "fitonswitch") { ls >> v; app.fitOnSwitch = v != 0; }
        else if (key == "watchfiles")  { ls >> v; app.watchEnabled = v != 0; }
        // §9. A prefs.txt written before this existed has no such line, so the
        // in-class default (OFF) is what an upgrading user gets - which is the
        // only answer: nobody has opted in to anything by upgrading.
        else if (key == "watchauto")   { ls >> v; app.watchAutoReload = v != 0; }
        // Board row 297. Read RAW and NOT clamped here, for scandepth's reason
        // below: watchPollSeconds() (core/app/state.h) is the one reader and the
        // one place the window is enforced, so a prefs.txt somebody hand-edited
        // to 0 is kept as 0 in the panel's own row - where it can be seen and
        // corrected - while the worker still waits a sane interval. A prefs.txt
        // written before this key existed has no such line, so an upgrading user
        // gets the in-class default of 5, which is the interval that shipped.
        else if (key == "watchinterval") { ls >> app.watchIntervalSec; }
        else if (key == "seqload")     { ls >> app.seqLoadMode; }
        // #204. Read RAW, and not clamped here on purpose: scanDepthBelow()
        // (core/app/state.h) is the one reader and the one place the window is
        // enforced, so a prefs.txt somebody hand-edited to 40 is kept as 40 in
        // the panel's own row - where it can be seen and corrected - while
        // every walk uses 16. A prefs.txt written before this key existed has
        // no such line, so an upgrading user gets the in-class default of 6,
        // which is the depth the peer door already had.
        else if (key == "scandepth")   { ls >> app.folderScanDepth; }
        else if (key == "showfps")     { ls >> v; app.showFps = v != 0; }
        else if (key == "lowbandwidth"){ ls >> v; app.lowBandwidth = v != 0; }
        else if (key == "membudget")   { ls >> app.memBudgetGB;
                                         if (app.memBudgetGB > 0)
                                             app.memBudgetGB = std::clamp(app.memBudgetGB, 0.5f, 4096.0f); }
        else if (key == "procpolicy")  { ls >> app.procPolicy;
                                         app.procPolicy = std::clamp(app.procPolicy, 0, 2);
                                         if (app.procPolicy == App::PolServerRetired)
                                             app.procPolicy = App::PolAuto; }
        // The PREFILL a newly created series starts from - not the unit of any
        // measurement (state.h says so where it is declared; what an axis
        // prints comes from Series::unit, where empty stays empty). prefs.txt
        // is its owner: writePrefsTo has always written it here, and nothing
        // read it back, so changing the unit and restarting gave "lx" again.
        // Value is the rest of the line - "cd/m2" has no space in it, but a
        // unit the user typed may.
        else if (key == "linunit")     {
            std::string u;
            std::getline(ls, u);
            while (!u.empty() && (u.front() == ' ' || u.front() == '\t')) u.erase(0, 1);
            while (!u.empty() && (u.back() == '\r' || u.back() == '\n' ||
                                  u.back() == ' '  || u.back() == '\t')) u.pop_back();
            // An empty value is not a unit. Leaving the default in place is the
            // same rule the series modal follows: an empty box stays empty and
            // never silently becomes "lx" on an axis.
            // prefs.txt is outside this program and this field is 16 bytes, so
            // the copy can stop inside a character. The Files panel would then
            // report a '?' this program created with the one sentence that
            // blames the disk (review round 7 P3).
            //
            // BRACED. Round 7 wrote the trim under an unbraced `if` with the
            // comment between the two statements, so it ran whether or not the
            // key had a value (review round 8 P3). It is idempotent, so nothing
            // was wrong on screen today - the defect is that the next statement
            // added here would also have escaped the `if`, and that a reader
            // cannot tell which was meant.
            if (!u.empty()) {
                snprintf(app.lin.unit, sizeof app.lin.unit, "%s", u.c_str());
                utf8CutToBoundary(app.lin.unit);
            }
        }
        else if (key == "gamma")       {
            double candidate = 0;
            float gamma = 0;
            if ((ls >> candidate) && displayGammaValue(candidate, gamma))
                app.dispGamma = gamma;
        }
        // #257. Validated on the way IN, not clamped: a prefs.txt somebody
        // hand-edited to 12 is not a scale this program can draw at, and the
        // honest answer to a value it cannot use is the automatic one it would
        // have used anyway. A file written before this key existed has no such
        // line, so an upgrading user gets 0 = automatic, which is exactly the
        // behaviour they already had.
        else if (key == "uiscale")     {
            double candidate = 0;
            if ((ls >> candidate) &&
                (candidate == 0 || uiScaleOverrideValid((float)candidate)))
                app.uiScaleOverride = (float)candidate;
        }
        else if (key == "grid")        { ls >> v; app.showGrid = v != 0; }
        else if (key == "frame")       { ls >> app.frameMode;
                                         app.frameMode = std::clamp(app.frameMode, 0, 1); }
        else if (key == "window")      {
            // All five or none: a truncated or hand-edited line means "nothing
            // saved", not a 0x0 window at wherever the reads gave up. The upper
            // bound is not a display size, it is the point past which the value
            // is certainly garbage - fitSavedWindow does the real clamping, and
            // it needs a monitor list this path does not have.
            int mx = 0;
            ls >> app.winX >> app.winY >> app.winW >> app.winH >> mx;
            app.winMax = mx != 0;
            if (ls.fail() || app.winW <= 0 || app.winH <= 0 ||
                app.winW > 32767 || app.winH > 32767) {
                app.winW = app.winH = 0;
                app.winMax = false;
            }
        }
        else if (key == "rbflat")      { ls >> v; app.rbFlat = v != 0; }
        else if (key == "rbadv")       { ls >> v; }   // the drawer is gone: read, drop
        else if (key == "rbtree")      { ls >> v; app.rbTree = v != 0; }
        // absent from a prefs file written before the toggle existed, which is
        // exactly right: the default this initialises to IS natural
        else if (key == "rbnatural")   { ls >> v; app.rbNatural = v != 0; }
        // Board row 136. Validated on the way in rather than clamped: the only
        // two values are 0 and 1, and a hand-edited 7 is not a gesture - the
        // honest answer to it is the default, which is also today's behaviour.
        else if (key == "folderclick") { ls >> v; if (v == 0 || v == 1) app.folderClick = v; }
        // #309, validated for folderclick's reason: two values, and anything
        // else gets the default rather than a guess.
        else if (key == "histdrag")    { ls >> v; if (v == 0 || v == 1) app.histDragMode = v; }
        else if (key == "histzoomrange") { ls >> v; app.histZoomSetsRange = v != 0; }
        // #320, validated like folderclick: 0 overlay, 1 side by side, and
        // anything else is the default. A prefs file from before the key has no
        // line, so an upgrading user gets overlay - the ruling's default.
        else if (key == "temporallayout") { ls >> v; if (v == 0 || v == 1) app.temporalLayout = v; }
        // THE KEYS WHOSE VALUE IS THE REST OF THE LINE, because a path may
        // contain spaces. This list is the gate: a key missing from it never
        // reaches the chain below, however carefully that chain handles it.
        // `fontpath` was missing (review), so its `else if` twelve lines down
        // was dead code and appearance.fontPath written into prefs.txt did
        // nothing at all - while two of the font messages named prefs.txt as a
        // way to set it. Measured: prefs-only `fontpath` was ignored and the
        // search fell through to meiryo.
        else if (key == "remoteexe" || key == "remoteurl" ||
                 key == "rbookmark" || key == "rbrecent" || key == "sessionrecent" ||
                 key == "pythonexe" || key == "readerfor" || key == "readerdir" ||
                 key == "readerplace" || key == "repourl" || key == "editor" ||
                 key == "fontpath") {
            std::string s;
            std::getline(ls, s);
            while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(0, 1);
            while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
            if (s.empty()) continue;
            if      (key == "remoteexe") app.remoteExe = s;
            // The prefs LAYER for the two keys settings.inc owns the variables
            // for. Not applied to those variables here: loadSettings() runs
            // next and is the one place that resolves file-over-prefs for them.
            else if (key == "repourl")   g_prefsBase.repoUrl = s;
            else if (key == "editor")    g_prefsBase.editorCmd = s;
            else if (key == "fontpath")  g_prefsBase.fontPath = s;
            else if (key == "remoteurl") app.lastRemoteUrl = s;
            else if (key == "rbookmark") app.rbBookmarks.push_back(s);
            // Appended in file order (most recent first) through the same rule
            // a new entry obeys - one row per file, SESSION_RECENT_MAX at most -
            // so a hand-edited file cannot grow the menu and a second loadPrefs
            // in one process (the selftests do that) cannot double it.
            else if (key == "sessionrecent") sessionRecentAppend(app.sessionRecents, s);
            else if (key == "pythonexe") app.pythonExe = s;
            // The one folder that "readerplace" replaced (§4.13.2). Still read,
            // and read as the FIRST place, so an existing prefs.txt keeps
            // finding the readers it was finding yesterday. It is not written
            // back under this key, so the migration completes on the next save
            // - and it is deduplicated, because loadPrefs is called twice in one
            // process by the selftests and appending would double the list.
            else if (key == "readerdir" || key == "readerplace") {
                bool dup = false;
                for (const auto& q : app.readerPlaces) if (q == s) dup = true;
                if (!dup && app.readerPlaces.size() < 32) app.readerPlaces.push_back(s);
            }
            else if (key == "readerfor") {
                // The cap is enforced on the way IN as well as on the way out:
                // a prefs file edited by hand (or written by a future version
                // with a larger cap) must not grow this list without bound.
                size_t tab = s.find('\t');
                if (tab == std::string::npos || app.readerMemo.size() >= 64) continue;
                app.readerMemo.push_back({ s.substr(0, tab), s.substr(tab + 1) });
            }
            else if (app.rbRecents.size() < 10) app.rbRecents.push_back(s);
        }
        else if (!key.empty()) g_prefsUnknownKeys.push_back(key);
    }
    app.themeVariant = std::clamp(app.themeVariant, 0, 1);
    app.themeAccent = std::clamp(app.themeAccent, 0, ui_theme::accentCount() - 1);
    app.seqLoadMode = std::clamp(app.seqLoadMode, 0, 2);
}

// ---- input adapters: running one, and remembering which one ------------------
// docs/features/adapters/input-adapters.md §4.12 / §4.13. The viewer never goes looking for an
// adapter and never applies one it was not told to apply: everything below
// starts from a spec the user chose, or from the record of a choice they made
// earlier. That is the whole trust model, and it is why there is no search path.
static const size_t READER_MEMO_MAX = 64;      // §4.12: bounded, LRU
static std::string selfExePath();              // fwd: the harness sits beside the binary

// How many times Python was actually started for a load. The cache's promise is
// "a second open does not re-run it", and a promise about a thing that does not
// happen can only be tested by counting it.
static int g_adapterRuns = 0;

static std::string readerFileOf(const std::string& spec) {
    size_t c = spec.rfind(':');
    return c == std::string::npos ? spec : spec.substr(0, c);
}
static std::string readerFuncOf(const std::string& spec) {
    size_t c = spec.rfind(':');
    return c == std::string::npos ? std::string("load") : spec.substr(c + 1);
}

static std::string readerFor(const std::string& path) {
    for (const auto& m : app.readerMemo) if (m.path == path) return m.spec;
    return {};
}

static void rememberReader(const std::string& path, const std::string& spec) {
    for (size_t i = 0; i < app.readerMemo.size(); i++)
        if (app.readerMemo[i].path == path) { app.readerMemo.erase(app.readerMemo.begin() + (long)i); break; }
    app.readerMemo.insert(app.readerMemo.begin(), { path, spec });   // most recent first
    if (app.readerMemo.size() > READER_MEMO_MAX) app.readerMemo.resize(READER_MEMO_MAX);
    savePrefs();
}

static void forgetReader(const std::string& path) {
    for (size_t i = 0; i < app.readerMemo.size(); i++)
        if (app.readerMemo[i].path == path) {
            app.readerMemo.erase(app.readerMemo.begin() + (long)i);
            savePrefs();
            return;
        }
}

// The harness that runs adapters. Searched relative to the binary and the
// working directory - never guessed at, and its absence is reported as itself.
static std::string runAdapterScript() {
    std::error_code ec;
    std::vector<std::filesystem::path> roots;
    std::filesystem::path exe = pathFromUtf8(selfExePath());
    if (!exe.empty()) {
        std::filesystem::path d = exe.parent_path();
        for (int i = 0; i < 3 && !d.empty(); i++) { roots.push_back(d); d = d.parent_path(); }
    }
    roots.push_back(std::filesystem::current_path(ec));
    for (const auto& r : roots) {
        std::filesystem::path p = r / "tools" / "import" / "run_adapter.py";
        if (std::filesystem::exists(p, ec)) return p.u8string();
    }
    return {};
}

// THE COMMAND A READER RUN IS, and there is one place it is spelled (board 304
// review P3-4). Three callers need it and they must all get the same words:
// openWithReader's asynchronous door (which builds it on the job thread), its
// synchronous door, and readerCommandLine - the picker's "this will run" line,
// whose entire purpose is to be the command that then runs.
//
// It was three spellings before this, and the picker's was ALREADY WRONG: it
// showed `py script spec src -o <cache>.npz`, from the days when the harness
// wrote an npz, while what ran was `py -u script spec src --stream`. A display
// that exists to prevent surprises was itself the surprise, in §4.13's own
// words - "not a paraphrase - the thing that will be executed".
//
//   -u        unbuffered. Without it Python holds print() in a buffer until it
//             exits, so a reader that reports its progress reports all of it at
//             the end, which is the one moment the progress is worthless.
//   --stream  the result comes back on stdout, framed, and the run captures
//             stdout straight to the output path. No npz is written and none is
//             read: the zip container cost 1.45 ms per MB of pixels for nothing.
static std::vector<std::string> readerArgv(const std::string& py, const std::string& script,
                                           const std::string& spec, const std::string& src) {
    return { py, "-u", script, spec, src, "--stream" };
}

// ---- where readers are looked for (docs/features/adapters/input-adapters.md §4.13.2) ----------
// The ruling on issue #51 (2026-08-10): 「reader のファイルもしくはフォルダを
// 登録できるようにすればよいですかね.」 Before it the search path was ONE user
// folder plus one hard-coded folder beside the harness, so a person with
// readers in two places - a project's, a team share, the one odd file in a
// scratch directory - simply could not be found. Now the places are a LIST, a
// place is a file or a folder, and the list is the user's, in their order.
static const size_t READER_PLACES_MAX = 32;

struct ReaderPlace {
    std::string path;
    bool shipped = false;      // the adapters beside the harness; always last
    bool exists  = false;      // a registered place that has gone away is REPORTED
    bool isDir   = false;
    int  readers = 0;          // .py files in it, when it is a folder that is there
};

// What a place offers. A folder offers every .py in it (sorted, so the list a
// user reads is the list twice running); a file offers itself, whatever it is
// called - they registered that file, and second-guessing the name here would
// be this function inventing a rule the user did not ask for.
static std::vector<std::string> readersInPlace(const ReaderPlace& p) {
    std::vector<std::string> out;
    if (!p.exists) return out;                  // nothing, and the caller says so
    if (!p.isDir) { out.push_back(p.path); return out; }
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(pathFromUtf8(p.path), ec)) {
        if (!e.is_regular_file(ec) || e.path().extension() != ".py") continue;
        out.push_back(e.path().u8string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

static ReaderPlace statReaderPlace(const std::string& path, bool shipped) {
    ReaderPlace p;
    p.path = path;
    p.shipped = shipped;
    std::error_code ec;
    auto st = std::filesystem::status(pathFromUtf8(path), ec);
    p.exists = std::filesystem::exists(st);
    p.isDir  = std::filesystem::is_directory(st);
    if (p.exists) p.readers = (int)readersInPlace(p).size();
    return p;
}

// Every place, IN SEARCH ORDER: the registered ones first, in the order the user
// registered them, and the folder that ships with the viewer last.
//
// Why registered-first. The shipped adapters are examples, and the tree they sit
// in is what an update replaces. If shipped won, an update that added a
// `npz_keys.py` would take that name away from the user's own `npz_keys.py` -
// their readings would change with nobody having touched a setting. The other
// way round an update can never shadow anything: yours beats ours, always. It
// is also the only order that leaves an override possible at all, since a
// packaged install may be read-only.
//
// Why the user's own order rather than alphabetical or newest-first: it is the
// only order they can both see AND control, and first-match-wins is only
// answerable when the order holds still.
static std::vector<ReaderPlace> readerSearchPath() {
    std::vector<ReaderPlace> out;
    for (const auto& p : app.readerPlaces) out.push_back(statReaderPlace(p, false));
    std::string script = runAdapterScript();
    if (!script.empty())
        out.push_back(statReaderPlace(
            (pathFromUtf8(script).parent_path() / "adapters").u8string(), true));
    return out;
}

// "Here is where I looked" - a LIST, not a single guess. §3.2's rule for
// anything that cannot be found is that the program says what it looked for, and
// for a search path that means every place, in order, with what is in each and
// WHICH ONES ARE NOT THERE ANY MORE. A registered folder that has gone away is
// the failure this report exists for: dropping it silently would leave a user
// staring at a viewer that stopped finding readers it found last week.
static std::string readerPlacesReport(const std::vector<ReaderPlace>& places) {
    size_t reg = 0;
    for (const auto& p : places) if (!p.shipped) reg++;
    std::string s = "  looked in " + std::to_string(places.size()) + " place(s): " +
                    std::to_string(reg) + " registered, in the order they were registered" +
                    (places.size() > reg ? ", then the one that ships with the viewer" : "") +
                    ":\n";
    if (places.empty()) s += "    (none - no place has been registered and this build "
                             "has no tools/import/adapters beside it)\n";
    int n = 0;
    for (const auto& p : places) {
        std::string what = !p.exists
            ? std::string("MISSING - registered, but not there now")
            : p.isDir ? ("folder, " + std::to_string(p.readers) + " reader(s)")
                      : std::string("file");
        if (p.shipped) what += ", ships with the viewer";
        s += "    " + std::to_string(++n) + ". " + dispPath(p.path) + "  (" + what + ")\n";
    }
    return s;
}

// A panel redraws at the frame rate, and a place can be a share that has gone
// away - a stat() on one of those blocks for seconds. Walking up to 32 of them
// sixty times a second would wedge the window on exactly the machine this
// feature exists for. So the DRAWING side reads a snapshot refreshed at most
// twice a second, or the moment the list itself changes: a reader saved in an
// editor still shows up within half a second, so §4.13.0's loop is untouched,
// and a button press is never waiting on a timer. Only the drawing uses this -
// resolving a reader for a run takes the live answer, every time.
static unsigned g_readerPlacesRev = 0;      // bumped by every edit to the list
struct ReaderPlaceView { ReaderPlace place; std::vector<std::string> readers; };
static const std::vector<ReaderPlaceView>& readerPlacesForUi() {
    static std::vector<ReaderPlaceView> cache;
    static double at = -1e9;
    static unsigned rev = (unsigned)-1;
    double t = nowSec();
    if (rev != g_readerPlacesRev || t - at > 0.5) {
        cache.clear();
        for (const auto& p : readerSearchPath()) cache.push_back({ p, readersInPlace(p) });
        at = t;
        rev = g_readerPlacesRev;
    }
    return cache;
}

// The result of looking a reader up by name. `shadowed` is not decoration: under
// first-match-wins the answer to "which acme.py ran?" is a fact about the ORDER,
// and an order that decides in silence is the guess this repo refuses everywhere
// else.
struct ReaderLookup {
    std::string file;                     // resolved; empty means it was not found
    std::string place;                    // the place it came from
    std::vector<std::string> shadowed;    // the same name, later in the order
    std::string why;                      // the whole refusal, when file is empty
};

static bool readerSpecNamesAPath(const std::string& f) {
    return f.find('/') != std::string::npos || f.find('\\') != std::string::npos;
}

// Turn the FILE half of a spec into a path that exists, or into the sentence
// saying why not.
//
// A spec that names a PATH is used as it stands. That is what the memory holds
// (§4.12), so registering a place can never change how an already-remembered
// file opens: registration is additive BY CONSTRUCTION, not by promise.
//
// A spec that is a BARE NAME is looked up along the search path, and the FIRST
// MATCH WINS. The alternative - refusing on a name collision - was rejected
// because it makes registering a place a DESTRUCTIVE act: add a folder that
// happens to hold a `util.py` and every already-working `util.py` stops. What
// the collision gets instead is a name: the loser is listed, here and in the
// panel, so "why did that one run?" always has an answer.
static ReaderLookup resolveReaderFile(const std::string& spec) {
    ReaderLookup r;
    std::string want = readerFileOf(spec);
    std::vector<ReaderPlace> places = readerSearchPath();
    std::error_code ec;
    if (readerSpecNamesAPath(want)) {
        if (std::filesystem::is_regular_file(pathFromUtf8(want), ec)) { r.file = want; return r; }
        // The remembered reader is gone - the other half of what issue #51 asked
        // ("リーダのファイルが消えたとき憶えている対応をどうするか"). We do NOT
        // quietly run a different file of the same name: §4.13 says only an
        // explicitly chosen reader runs, and a substitution made behind the
        // user's back is precisely that. Name the candidate and let them pick it
        // - one click, and the pick re-remembers this file against what ran.
        std::string base = baseName(want);
        std::vector<std::string> also;
        for (const auto& p : places)
            for (const auto& f : readersInPlace(p))
                if (baseName(f) == base) also.push_back(f);
        r.why = base + ": the reader this file was opened with is not there any more\n"
                "  " + dispPath(want) + "  (remembered, gone)\n" + readerPlacesReport(places);
        if (!also.empty()) {
            r.why += "  a file named " + base + " IS registered:\n";
            for (const auto& f : also) r.why += "    " + dispPath(f) + "\n";
            r.why += "  choose it in the Reader panel - nothing runs until you do";
        } else {
            r.why += "  register the file, or the folder it moved to: Reader panel > "
                     "where readers are looked for > Add file... / Add folder...";
        }
        return r;
    }
    for (const auto& p : places)
        for (const auto& f : readersInPlace(p))
            if (baseName(f) == want) {
                if (r.file.empty()) { r.file = f; r.place = p.path; }
                else r.shadowed.push_back(f);
            }
    if (!r.file.empty()) return r;
    r.why = want + ": no registered place holds a reader by that name\n" +
            readerPlacesReport(places) +
            "  register the file, or the folder it is in: Reader panel > "
            "where readers are looked for > Add file... / Add folder...";
    return r;
}

// Registering is additive and idempotent, and it refuses a path that is not
// there RIGHT NOW - the one moment we can tell the user something useful about
// it. (A place that vanishes later is reported by readerPlacesReport, not
// dropped: the user put it there, and a share that is offline this morning is
// back this afternoon.)
static bool registerReaderPlace(const std::string& path, std::string* why) {
    std::string p = dispPath(path);
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    std::error_code ec;
    if (p.empty() || !std::filesystem::exists(pathFromUtf8(p), ec)) {
        if (why) *why = "not there: " + dispPath(path);
        return false;
    }
    for (const auto& q : app.readerPlaces)
        if (q == p) { if (why) *why = "already registered: " + p; return false; }
    if (app.readerPlaces.size() >= READER_PLACES_MAX) {
        if (why) *why = "the search path holds " + std::to_string(READER_PLACES_MAX) +
                        " places already - remove one first";
        return false;
    }
    app.readerPlaces.push_back(p);
    g_readerPlacesRev++;
    savePrefs();
    return true;
}

static void unregisterReaderPlace(size_t i) {
    if (i >= app.readerPlaces.size()) return;
    app.readerPlaces.erase(app.readerPlaces.begin() + (long)i);
    g_readerPlacesRev++;
    savePrefs();
}

// The order is a setting, so it has to be editable where it is visible.
static void moveReaderPlace(size_t i, int delta) {
    long j = (long)i + delta;
    if (i >= app.readerPlaces.size() || j < 0 || j >= (long)app.readerPlaces.size()) return;
    std::swap(app.readerPlaces[i], app.readerPlaces[(size_t)j]);
    g_readerPlacesRev++;
    savePrefs();
}

static uint64_t adapterHash(const std::string& s, uint64_t h = 1469598103934665603ull) {
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

// §4.12's cache key, in full: the source and the adapter, each by identity AND
// by mtime, plus the function and the module's VERSION. Editing the adapter
// changes its mtime, so the next open re-runs it; nothing else has to be
// remembered to notice, and no timestamp comparison decides anything on its own.
static std::string adapterCacheKey(const std::string& src, const std::string& spec) {
    std::error_code ec;
    std::filesystem::path sp = pathFromUtf8(src);
    uint64_t srcMtime = 0, srcSize = 0;
    auto t = std::filesystem::last_write_time(sp, ec);
    if (!ec) srcMtime = (uint64_t)t.time_since_epoch().count();
    // A folder is a legal source (§4.1), and its identity comes from its
    // CHILDREN (#218 review). The directory's own mtime was the whole of it
    // here, and it moves when a child is added or removed and not when one is
    // rewritten - so re-running a reader over a capture directory whose files
    // had all been replaced returned the previous pixels out of this cache.
    //
    // adapter::folderIdentity is the same helper the peer's key uses, which is
    // the point: two ends that disagreed about whether a directory had changed
    // would be a bug that only appeared over a link. No identity, no cache -
    // an empty key, which openWithReader reads as "write it to a temp and read
    // it back", so the reader still runs and nothing stale can be found.
    std::string folderId;
    const bool folder = std::filesystem::is_directory(sp, ec) && !ec;
    if (folder) {
        srcMtime = 0;                    // the very number that was the defect
        if (!adapter::folderIdentity(src, folderId)) return {};
    } else {
        auto s = std::filesystem::file_size(sp, ec);
        if (!ec) srcSize = (uint64_t)s;
    }
    std::string af = readerFileOf(spec);
    uint64_t adMtime = 0;
    auto at = std::filesystem::last_write_time(pathFromUtf8(af), ec);
    if (!ec) adMtime = (uint64_t)at.time_since_epoch().count();
    std::string key = src + "|" + std::to_string(srcMtime) + "|" + std::to_string(srcSize) +
                      "|" + (folder ? "dir:" + folderId : std::string("file")) +
                      "|" + af + "|" + std::to_string(adMtime) + "|" + readerFuncOf(spec) +
                      "|" + adapter::moduleVersion(af);
    char hex[24];
    snprintf(hex, sizeof hex, "%016llx", (unsigned long long)adapterHash(key));
    return hex;
}

static std::string adapterCacheDir() {
    std::string cfg = viewerConfigDir();
    if (cfg.empty()) return {};
    std::error_code ec;
    std::filesystem::path d = pathFromUtf8(cfg) / "adapter-cache";
    std::filesystem::create_directories(d, ec);
    return d.u8string();
}

// ---- the four sentences a run that did not work produces -------------------
//
// Pulled out of readerFinish when the SAME four became reachable from a peer
// (issue #180, docs/features/remote/remote-reader-design.md §6). `where` is "" for this machine
// and " on <host>" for a peer, and it is the only difference: the same failure
// must not get two sentences depending on which end hit it, and naming the
// machine is what makes the remote ones actionable at all - "which python is
// missing" is unanswerable without it.
//
// The FIX differs and is passed in for that reason: locally it is this
// program's Settings, on a peer it is VIEWER_SERVE_PYTHON where viewer-serve
// runs. Sending someone to a settings window on the wrong machine is worse than
// saying nothing.
static std::string readerNoPythonText(const std::string& where, const std::string& why,
                                      const std::string& fix) {
    return "no Python to run the reader with" + where + ": " + why + " (" + fix + ")";
}
static std::string readerNotStartedText(const std::string& where, const std::string& fail) {
    return "could not start the reader" + where + ": " + fail;
}
static std::string readerTimedOutText(const std::string& where) {
    return "the reader did not finish" + where + " (stopped after 5 minutes)";
}
static std::string readerUnreadableText(const std::string& where, const std::string& detail) {
    return "the reader ran" + where + " and returned, but the viewer could not read "
           "what it produced:\n\n" + detail;
}

// Run `spec` over `src` and open what it wrote. Returns "" on success; on
// failure the string is the adapter's OWN message wherever there is one (§4.9),
// because a message we invent in its place is a message the author cannot fix.
static std::string readerFinish(const std::string& src, const std::string& spec,
                                const std::string& out,
                                const std::vector<std::string>& argv,
                                const adapter::Run& r,
                                const FrameSource& originStat,
                                VstreamPre* pre = nullptr,
                                const std::string& preErr = std::string(),
                                bool stopped = false);            // fwd: the tail, shared
// The reader's OUTPUT, read and decoded on the JOB's own thread - the last
// thing the thread does before it says done, and the thing stage 1 could not
// move (issue #232 stage 2; see App::ReaderJob::vpre for the measurements).
//
// Only for a run that WORKED. readerFinish's table of refusals - cancelled, not
// started, timed out, exited non-zero - comes first and comes from the run, and
// decoding the truncated file a failed run left behind would produce a second
// and worse sentence about a failure that already has the adapter's own.
// WHICH THREAD last read a reader's output, whether the cache was what answered,
// and how many times it has happened. Probes, and they are the only thing a
// headless selftest can assert about a freeze that is about to not happen: the
// id must differ from the UI thread's (stage 2 design §4). Outside the job
// because the job is gone by the time a test can look - the same reason
// g_readerStarts is a counter and not a field.
// ATOMIC, all three: they are written by the JOB's thread and read by the UI's
// (review P2-6). Only one job runs at a time, so there is no contention to
// resolve - what atomicity buys here is that the read is defined at all, which a
// probe a selftest asserts on has to be.
static std::atomic<std::thread::id> g_readerDecodeThread;
static std::atomic<bool> g_readerDecodeCacheHit{ false };
static std::atomic<int> g_readerDecodes{ 0 };
// ...and the same two facts about WHERE THE INTERPRETER WAS LOOKED FOR (board
// 304). Same shape and the same reason as the three above: the claim is "the
// numpy probe is no longer on the UI thread", a headless test cannot watch a
// window fail to freeze, and the only thing it can watch is which thread asked.
// g_readerPythonAsks counts the ASKS through this door; adapter::pythonProbes()
// counts the ones that actually started a Python, which is the 113 ms - the two
// together are what tell "the first open probed, on the job's thread" from "the
// second open asked a cache".
static std::atomic<std::thread::id> g_readerPythonThread;
static std::atomic<int> g_readerPythonAsks{ 0 };

static void readerJobDecode(App::ReaderJob* j) {
    if (j->cancel.load()) return;
    if (!j->cacheHit && (!j->r.started || j->r.timedOut || j->r.cancelled || j->r.exit != 0))
        return;
    j->decodeThread = std::this_thread::get_id();
    g_readerDecodeThread.store(j->decodeThread);
    g_readerDecodeCacheHit.store(j->cacheHit);
    g_readerDecodes.fetch_add(1);
    auto pre = std::make_shared<VstreamPre>();
    j->vdecErr = vstreamDecode(j->out, j->src, *pre, &j->cancel);
    if (j->vdecErr.empty()) j->vpre = std::move(pre);
    j->decoded = true;
}
static std::string openWithReader(const std::string& src, const std::string& specIn,
                                  bool allowCache = true,
                                  App::ReaderJob* job = nullptr) {
    // Whatever happens, the panel gets the whole of it (§4.13.0).
    app.readerRan = true;
    app.readerLastOk = false;
    app.readerLastSpec = specIn;
    app.readerLastOut.clear();
    // §4.13.2: the reader is located BEFORE Python is started, so "there is no
    // such reader" arrives as a sentence naming every place we looked, rather
    // than as a traceback out of the harness about a module it could not import.
    ReaderLookup look = resolveReaderFile(specIn);
    if (look.file.empty()) { app.readerLastOut = look.why; return look.why; }
    const std::string spec = look.file + ":" + readerFuncOf(specIn);
    app.readerLastSpec = spec;
    if (!look.shadowed.empty()) {
        // First match won. Say which one, and which ones it beat - the durable
        // record of a decision the ORDER made rather than the user.
        std::string m = "reader " + baseName(look.file) + ": " + dispPath(look.file) +
                        " won (registered first); also in";
        for (const auto& s : look.shadowed) m += " " + dispPath(s);
        logMsg(m);
    }
    // identity BEFORE the bytes (§6.2): the reader is about to read the origin
    // file for however long it takes - the docs it produces bind to THIS stat
    FrameSource originStat;
    originStat.path = src;
    statSourceFile(originStat);
    std::string script = runAdapterScript();
    if (script.empty())
        return "cannot find tools/import/run_adapter.py - the adapter harness ships "
               "with the viewer and this build cannot see it";

    std::string cacheDir = adapterCacheDir();
    std::string cached;
    // An EMPTY key is adapterCacheKey saying this input has no identity it can
    // establish - a folder it could not walk (#218 review). There is then no
    // cache file to look for and none to write: `cached` stays empty and the
    // run below goes to a temp, which is exactly the uncached path.
    const std::string ckey = adapterCacheKey(src, spec);
    if (!cacheDir.empty() && !ckey.empty())
        // .vstream, not .npz: the cache now holds the framed stream, and an npz
        // left by an older build must not be handed to the stream reader. A
        // stale one is simply not found, so the reader runs again.
        cached = (pathFromUtf8(cacheDir) / (ckey + ".vstream")).u8string();
    std::error_code ec;
    if (allowCache && !cached.empty() && std::filesystem::exists(pathFromUtf8(cached), ec)) {
        // §7 stage 5: the second open does not start Python. The key already
        // covers the adapter's mtime, so "cached" cannot mean "stale".
        //
        // A HIT STILL GETS A THREAD (issue #232 stage 2). It used to finish
        // right here, synchronously, "because there is nothing to wait for" -
        // and that was true of the child and false of the work: reading the
        // .vstream and turning 480 MB into documents is 592 ms of a window
        // answering nothing, with no Python involved at all. The thread is
        // short and that is fine; what matters is that the window answers
        // through it. pollReader lands it, by the same door a real run lands.
        if (job) {
            job->src = src; job->spec = spec; job->out = cached;
            job->startedAt = nowSec();
            job->srcMtime = originStat.mtime;
            job->srcFsize = originStat.fsize;
            job->cacheHit = true;
            app.readerLastOut = "reading what " + baseName(readerFileOf(spec)) +
                                " left in the cache ...\n";
            App::ReaderJob* j = job;
            j->th = std::thread([j]() {
                readerJobDecode(j);
                j->done.store(true);
            });
            return {};
        }
        std::string lerr = loadViewerStream(cached, spec, src, originStat);
        if (lerr.empty()) {
            rememberReader(src, spec);
            app.readerLastOk = true;
            app.readerLastOut = "read from cache - the reader was not re-run.\n"
                                "Edit the reader and press Load again to re-run it.";
            return {};
        }
        std::filesystem::remove(pathFromUtf8(cached), ec);   // unreadable: earn it again
    }

    std::string out = cached;
    if (out.empty()) {
        std::filesystem::path t = std::filesystem::temp_directory_path(ec);
        char nm[64];
        snprintf(nm, sizeof nm, "viewer_adapter_%llx.vstream",
                 (unsigned long long)adapterHash(src + spec));
        out = (t / nm).u8string();
    }
    std::error_code tec;
    std::filesystem::path td = std::filesystem::temp_directory_path(tec);
    char sn[64];
    snprintf(sn, sizeof sn, "viewer_reader_%llx", (unsigned long long)adapterHash(src + spec));
    // stdout IS the payload now, so it goes straight to `out` -- the cache
    // path when there is one, a temp otherwise. Nothing reads it back as text:
    // that would be the 755 MB std::string captureStdout=false exists to avoid.
    // stderr still lands in a file, because that is the summary and the
    // reader's own prints, which the panel shows and tails while it runs.
    const std::string& outFile = out;
    std::string errFile = (td / (std::string(sn) + ".err")).u8string();
    if (job) {
        // Asynchronous: the window keeps drawing and pollReader() picks this up.
        // The wait, THE READ and now THE INTERPRETER SEARCH are off-thread; what
        // is left on the UI thread is the landing, which touches images and GL
        // and nothing else (#232 stage 2, board 304).
        job->src = src; job->spec = spec; job->out = out;
        job->outFile = outFile; job->errFile = errFile;
        job->script = script;
        // WHICH PYTHON was configured, frozen NOW - the same discipline
        // rfEnqueue uses for remoteExe. The UI thread owns app.pythonExe and
        // Settings may rewrite it while this job runs; a job that read it from
        // the thread would be reading a std::string being assigned.
        job->pythonExe = app.pythonExe;
        job->startedAt = nowSec();
        job->srcMtime = originStat.mtime;  // identity before bytes, carried
        job->srcFsize = originStat.fsize;  // across the asynchronous run
        app.readerLastOut = "running " + baseName(readerFileOf(spec)) + " ...\n";
        App::ReaderJob* j = job;
        j->th = std::thread([j]() {
            // WHICH INTERPRETER, and it is asked HERE (board 304). It is asked
            // after the cache, not before (#232 stage 2): a hit answers without
            // starting Python at all, and this door was starting one to find out
            // which one not to start. Now it is also asked off the UI thread,
            // because the first call in a process IS a Python start - 113 ms, and
            // the reader-miss median freeze was 143 ms with 3 of 9 runs over the
            // 150 ms target. The reader is still located BEFORE Python is reached
            // (§4.13.2, further up, still on the UI thread), and the sentence a
            // missing interpreter produces is unchanged: pollReader says it.
            j->probeThread = std::this_thread::get_id();
            g_readerPythonThread.store(j->probeThread);
            g_readerPythonAsks.fetch_add(1);
            std::string why;
            const std::string py = adapter::findPython(j->pythonExe, why);
            if (py.empty()) {
                j->pyWhy = why;
                j->noPython.store(true);
                j->done.store(true);
                return;
            }
            // A Stop pressed while the probe was running. findPython takes no
            // cancel flag - it cannot, the answer is process-wide and cached -
            // so the flag is read here instead, before anything is started. The
            // wait is the probe's own, which is what the UI thread used to pay
            // with no Stop at all.
            if (j->cancel.load()) { j->done.store(true); return; }
            // ONE spelling of the command, shared with the synchronous door and
            // with the picker's "this will run" line (readerArgv).
            j->argv = readerArgv(py, j->script, j->spec, j->src);
            // §4.13: THE EXACT COMMAND, RECORDED BEFORE IT RUNS. The record is
            // made on this thread, one statement before the spawn, and that
            // satisfies the rule - which is about ORDER ("before the run") and
            // not about which thread keeps the note (Fable, board 304). The UI
            // half is pollReader: it logs this line and puts it above the live
            // output the first time it sees the flag, so "what did it actually
            // start?" is answerable while it is still running and after the fact.
            j->argvReady.store(true);
            j->r = adapter::run(j->argv, 300000, &j->cancel, j->outFile, j->errFile, false);
            // ...and on, without handing the thread back: the stream the child
            // just wrote is read and decoded HERE, before the UI is told this
            // job is done. readerJobDecode says why it is this thread's work.
            readerJobDecode(j);
            j->done.store(true);
        });
        return {};
    }
    // THE SYNCHRONOUS DOOR - selftests and the command line, which have no frame
    // to hold up. The probe stays on the calling thread here for exactly that
    // reason, and the two halves still say the same sentences because the
    // sentences live in one place (readerNoPythonText, readerFinish).
    std::string why;
    const std::string py = adapter::findPython(app.pythonExe, why);
    if (py.empty())
        return readerNoPythonText("", why,
                                  "set one in Settings, or install numpy for the one you have");
    std::vector<std::string> argv = readerArgv(py, script, spec, src);
    logMsg("reader: " + adapter::showCommand(argv));
    g_adapterRuns++;
    adapter::Run r = adapter::run(argv, 300000, nullptr, outFile, errFile, false);
    std::string fin = readerFinish(src, spec, out, argv, r, originStat);
    std::filesystem::remove(pathFromUtf8(errFile), tec);
    return fin;
}

// Everything after the process has run. Shared by the synchronous path
// (selftests, session restore) and the asynchronous one the UI uses, so the two
// cannot drift into reporting the same failure differently.
//
// `pre` / `preErr` are the .vstream read the job's thread already did
// (readerJobDecode). Null and empty means "read it here", which is the
// synchronous path: identical work, identical sentences, one thread later.
// `stopped` is the JOB's cancel flag; see the first line of the body.
static std::string readerFinish(const std::string& src, const std::string& spec,
                                const std::string& out,
                                const std::vector<std::string>& argv,
                                const adapter::Run& r,
                                const FrameSource& originStat,
                                VstreamPre* pre, const std::string& preErr,
                                bool stopped) {
    // A STOP IS A STOP, whichever half of the job noticed it (review P2-1).
    // adapter::Run::cancelled is raised only while the CHILD is alive
    // (core/adapter.cpp) - so a Stop pressed AFTER it exited, while the
    // .vstream was being decoded, used to arrive here as an ordinary decode
    // failure and be reported as "the reader ran and returned, but the viewer
    // could not read what it produced ... check what load() returns". That
    // blames the reader's author for the user's own button.
    //
    // And a Stop that lands in the gap between the child's exit and
    // readerJobDecode leaves NO decode at all - no vpre, no vdecErr - so
    // without this the read below would run `loadViewerStream` HERE, on the UI
    // thread, in full: the Stop ignored and issue #232's whole residual back on
    // the one path stage 2 exists to clear.
    if (r.cancelled || stopped || preErr == "stopped") {
        app.readerLastOut += "\nstopped.\n";
        return "the reader was stopped";
    }
    if (!r.started) {
        const std::string s = readerNotStartedText("", r.fail);
        app.readerLastOut = s + "\n" + adapter::showCommand(argv);
        return s + "\n  " + adapter::showCommand(argv);
    }
    if (r.timedOut) {
        const std::string s = readerTimedOutText("");
        app.readerLastOut = s + "\n" + adapter::showCommand(argv) + "\n" + r.err;
        return s + "\n  " + adapter::showCommand(argv);
    }
    if (r.exit != 0) {
        // The adapter's exception message, unchanged. run_adapter.py has already
        // printed the traceback with the failing line; passing it through is the
        // entire point of §4.9, and summarising it would remove the only part
        // that says which line of their file was wrong.
        std::string msg = r.err.empty() ? r.out : r.err;
        while (!msg.empty() && (msg.back() == '\n' || msg.back() == '\r')) msg.pop_back();
        if (msg.empty()) msg = "the reader exited with status " + std::to_string(r.exit) +
                               " and said nothing";
        // The panel gets it WHOLE - every frame of the traceback, with the file
        // and line that raised. The toast gets the same string, but the panel is
        // where it can be read, and that is the point of §4.13.0.
        app.readerLastOut = msg;
        return msg;
    }
    // The bytes are already documents when a job thread read them; otherwise
    // they are read now. Either way this is the same call and the same failure.
    std::string lerr = preErr;
    if (lerr.empty()) lerr = loadViewerStream(out, spec, src, originStat, pre);
    if (!lerr.empty()) {
        // The one failure that used to leave the panel EMPTY. The reader ran and
        // exited 0, so it is not the reader's traceback that is wrong - what it
        // returned is something this viewer cannot read. Every other failure
        // above fills readerLastOut; this one returned without doing it, so the
        // panel said "refused it" over a blank box and Copy copied nothing.
        // That is also the path a first reader most often takes.
        app.readerLastOut = readerUnreadableText("", lerr) +
                            "\n\nthe reader itself did not fail - check what load() returns "
                            "(the layer type, the shape, the dtype).\n" +
                            adapter::showCommand(argv);
        return lerr;
    }
    rememberReader(src, spec);
    app.readerLastOk = true;
    // §4.11: the harness writes one line to stderr counting what it read and
    // what it skipped, and the viewer relays it VERBATIM. It counts both
    // directions, so paraphrasing it is how a skipped axis becomes invisible.
    std::string sum = r.err;
    while (!sum.empty() && (sum.back() == '\n' || sum.back() == '\r')) sum.pop_back();
    // What the reader PRINTED, kept on a success as well as on a failure. print()
    // goes to stdout, which used to be read and then dropped whenever the run
    // worked - so the one thing an author adds to see what their reader is doing
    // was visible only when it crashed.
    std::string said = r.out;
    while (!said.empty() && (said.back() == '\n' || said.back() == '\r')) said.pop_back();
    app.readerLastOut = sum.empty() ? std::string("the reader wrote no summary") : sum;
    if (!said.empty())
        app.readerLastOut += "\n\n--- the reader printed ---\n" + said;
    size_t lastLine = sum.find_last_of('\n');
    if (lastLine != std::string::npos) sum = sum.substr(lastLine + 1);
    if (!sum.empty()) {
        fprintf(stderr, "adapter: %s\n", sum.c_str());
        toast(sum);
    }
    return {};
}

// Whatever is in the file now. The child is still writing it, so a short read
// is normal and not an error - this is a tail, not a load.
static std::string readerTail(const std::string& path) {
    std::ifstream f(pathFromUtf8(path), std::ios::binary);
    if (!f) return {};
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return s;
}

// The peer half of the reader door, defined in open_dispatch.inc (it needs
// ensureUiSession and the tree builder). Declared here because startReader and
// pollReader are the two ends of ONE job and the panel must not learn which
// machine a reader is running on - the difference is a branch, not a mode.
static bool isRemoteUrl(const std::string& s);
static std::string remoteReaderPrepare(const std::string& url, const std::string& specIn,
                                       std::string& spec, std::string& host,
                                       std::string& rpath, int& port, std::string files[3]);
static std::string remoteReaderLand(const std::string& url, const std::string& spec,
                                    const std::string& host, const remote::ReaderRun& run);

// How many reader RUNS were started through this door. The point of issue #232
// stage 1 is that a path stopped taking the synchronous door, and "it did not
// happen" is only testable by counting the thing that replaced it: a headless
// selftest cannot watch a window fail to freeze, but it can watch this move.
static int g_readerStarts = 0;

// Start a reader without waiting for it. The panel shows how long it has been
// running, what it has printed so far, and a Stop.
//
// `blame` is what a failure is prefixed with; see App::ReaderJob::blame.
static void startReader(const std::string& src, const std::string& spec,
                        const std::string& blame = {}) {
    if (app.rdJob) {
        // Already running. The Reader panel's Load cannot get here (it is
        // disabled while a job is up), so this is a LOOP over several paths -
        // and a loop that opened five files before must still open five.
        // Asking for what is already running or already waiting is folded in
        // rather than queued twice: a double-click that landed twice, or the
        // same file named twice in one multi-select, is one open. The identity
        // is the PATH - a remote job keeps the url it was asked for in `url`
        // and the peer's own path in `src`, and it is the url that was asked
        // for. Which reader is not part of the question: only one is
        // remembered per path, and the panel's Load is disabled meanwhile.
        if ((app.rdJob->remote ? app.rdJob->url : app.rdJob->src) == src) return;
        for (const auto& w : app.rdQueue) if (w.src == src) return;
        app.rdQueue.push_back({ src, spec, blame });
        toast(baseName(src) + ": waiting for the reader ahead of it");
        return;
    }
    g_readerStarts++;
    if (isRemoteUrl(src)) {
        // A REMOTE run, and the thread opens a session of its OWN. Not
        // app.uiSession, for that session's two documented reasons: a 300 s
        // round trip would hold the UI's frame, and two threads framing
        // requests into one ssh stdin desynchronise the stream permanently.
        app.readerRan = true;
        app.readerLastOk = false;
        app.readerLastSpec = spec;
        app.readerLastOut.clear();
        auto j = std::unique_ptr<App::ReaderJob>(new App::ReaderJob());
        std::string rpath;
        std::string e = remoteReaderPrepare(src, spec, j->spec, j->host, rpath, j->port,
                                            j->files);
        if (!e.empty()) { app.readerLastOut = e; toast(blame + e, true); return; }
        j->remote = true;
        j->src = rpath;
        j->url = src;
        j->blame = blame;
        j->startedAt = nowSec();
        app.readerLastOut = "running " + baseName(readerFileOf(j->spec)) + " on " +
                            (j->host.empty() ? std::string("the local peer") : j->host) +
                            " ...\n";
        app.rdJob = std::move(j);
        App::ReaderJob* p = app.rdJob.get();
        const std::string exe = (p->host.empty() && app.remoteExe.empty())
                                    ? app.exePath
                                    : (app.remoteExe.empty()
                                           ? std::string(REMOTE_HOME) + "/viewer-serve"
                                           : app.remoteExe);
        p->th = std::thread([p, exe]() {
            remote::Session s;
            s.setAbort(&p->cancel);
            s.setExplainFailure(true);   // its own thread, and p->rerr is shown
            std::string serr;
            if (!s.startOn(p->host, p->port, exe, serr)) {
                p->rok = false;
                p->rerr = "remote: " + serr;
            } else {
                p->rok = s.readerRun(p->src, readerFuncOf(p->spec), p->files, p->rrun,
                                     p->rerr);
            }
            s.stop();
            p->done.store(true);
        });
        return;
    }
    app.rdJob.reset(new App::ReaderJob());
    app.rdJob->blame = blame;
    std::string e = openWithReader(src, spec, true, app.rdJob.get());
    // A failure before the THREAD was reached finishes with no thread: there is
    // nothing to wait for and nothing to stop. That is now only "no such reader"
    // and "no adapter harness beside this build" - the two answers that come from
    // looking, not from running. A CACHE HIT used to be in this sentence and no
    // longer is (it gets a thread of its own, because reading the .vstream is
    // where its 592 ms went, issue #232 stage 2); "no Python with numpy" left it
    // too, for the same kind of reason - finding out costs 113 ms of starting a
    // Python, so the finding out moved onto the thread and the refusal now
    // arrives through pollReader (board 304).
    if (!app.rdJob->th.joinable()) {
        app.rdJob.reset();
        if (!e.empty()) toast(blame + e, true);
    }
}

// The queue in front of the one door. Taken one per frame, from pollReader, so
// that a drop of ten files runs ten readers in a row with the window answering
// between them - and never recursively out of startReader, whose stack would
// then be as deep as the drop was wide.
static void startNextQueuedReader() {
    if (app.rdJob || app.rdQueue.empty()) return;
    const App::ReaderWait w = app.rdQueue.front();
    app.rdQueue.erase(app.rdQueue.begin());
    startReader(w.src, w.spec, w.blame);
}

// Called once per frame. Until the child exits this only refreshes what it has
// printed; the loading itself happens here, on the UI thread, when it is done.
static void pollReader() {
    if (!app.rdJob) { startNextQueuedReader(); return; }
    App::ReaderJob* j = app.rdJob.get();
    if (j->remote) {
        // No tail: a RUN is ONE round trip, so the harness's stderr arrives
        // whole at the end (§6's named v1 limit). The panel says what machine
        // it is waiting on, and the timer beside it is the progress.
        if (!j->done.load()) return;
        j->th.join();
        const std::string url = j->url, spec = j->spec, host = j->host;
        const bool rok = j->rok;
        const std::string rerr = j->rerr;
        const std::string blame = j->blame;
        const remote::ReaderRun run = j->rrun;
        app.rdJob.reset();
        // The landing is on THIS thread and through app.uiSession, because it
        // builds documents and touches GL - the same split the local half has
        // between its worker and readerFinish.
        std::string e = rok ? remoteReaderLand(url, spec, host, run) : rerr;
        if (!rok) app.readerLastOut = rerr;
        if (!e.empty()) toast(blame + e, true);
        return;
    }
    // §4.13's UI half (board 304). The job thread built argv and published it
    // one statement before spawning the child, so the first poll that sees the
    // flag is the first moment this thread can say the line - and it says it
    // BEFORE it shows a byte of what the child printed, because `head` goes in
    // front of the tail below. Once: the Messages panel de-duplicates, but the
    // count would not.
    //
    // THE RUN IS COUNTED HERE TOO, for the same reason it is said here: the
    // number g_adapterRuns holds is "how many times Python was started for a
    // load", the job thread knows that one statement earlier than this one, and
    // an int written by the job thread and read by every selftest on this one
    // would be a race for the sake of one frame's latency.
    if (j->argvReady.load() && !j->cmdShown) {
        j->cmdShown = true;
        g_adapterRuns++;
        const std::string cmd = adapter::showCommand(j->argv);
        logMsg("reader: " + cmd);
        j->head = "running " + baseName(readerFileOf(j->spec)) + " ...\n" + cmd + "\n";
        app.readerLastOut = j->head;
        j->shown = 0;                   // ...and the tail is re-shown under it
    }
    if (!j->done.load()) {
        // errFile only: outFile is the payload, and tailing binary into a
        // text panel would show the pixels as mojibake.
        std::string live = readerTail(j->errFile);
        if (live.size() != j->shown) {
            j->shown = live.size();
            app.readerLastOut = j->head.empty()
                ? ("running " + baseName(readerFileOf(j->spec)) + " ...\n") : j->head;
            app.readerLastOut += live;
        }
        return;
    }
    j->th.join();
    // NO INTERPRETER. The same sentence the synchronous door returns, from the
    // same helper - it simply arrives a pump later, because the probe that
    // produces it is now the job thread's (board 304). The PANEL gets it as well
    // as the toast: §4.13.0 is that the panel holds the whole of what happened,
    // and this failure used to leave it empty because openWithReader returned
    // before it set a word.
    if (j->noPython.load() && !j->cancel.load()) {
        const std::string s = readerNoPythonText(
            "", j->pyWhy, "set one in Settings, or install numpy for the one you have");
        const std::string blame = j->blame;
        app.readerLastOut = s;
        app.rdJob.reset();
        toast(blame + s, true);
        return;
    }
    FrameSource jStat;                     // the stat openWithReader took at start
    jStat.mtime = j->srcMtime;
    jStat.fsize = j->srcFsize;
    if (j->cacheHit) {
        // THE CACHE ANSWERED, and the thread that just ended is the one that
        // read it. All that is left here is the landing and the sentence - the
        // same two the synchronous form says, one pump later (openWithReader).
        const std::string src = j->src, spec = j->spec, blame = j->blame, cached = j->out;
        // STOPPED IS NOT UNREADABLE (review P1-1). readerJobDecode returns at
        // once on a cancel (no vpre, no vdecErr) and vstreamDecode answers
        // "stopped" if the Stop lands mid-decode - so without this the branch
        // below read an empty `lerr` as "the cache could not be read", DELETED
        // THE CACHE FILE and started the reader for real. A Stop that deletes
        // work and then does the work is the opposite of a Stop, and it is the
        // one outcome the cache exists to avoid. Asked before the landing, so
        // nothing lands either - the same promise the open worker makes.
        if (j->cancel.load() || j->vdecErr == "stopped") {
            app.readerLastOut += "\nstopped.\n";
            app.rdJob.reset();
            toast(blame + "the reader was stopped", true);
            return;
        }
        std::string lerr = j->vdecErr;
        if (lerr.empty() && j->vpre) lerr = loadViewerStream(cached, spec, src, jStat,
                                                            j->vpre.get());
        else if (lerr.empty()) lerr = "the cache was not read";
        app.rdJob.reset();
        if (lerr.empty()) {
            rememberReader(src, spec);
            app.readerLastOk = true;
            app.readerLastOut = "read from cache - the reader was not re-run.\n"
                                "Edit the reader and press Load again to re-run it.";
            return;
        }
        // Unreadable: EARN IT AGAIN. The same two lines the synchronous form had
        // - delete the cache and run the reader for real - except that the run
        // is now a new job rather than the rest of this function, so it arrives
        // one pump later and with its own timer and Stop.
        std::error_code rec;
        std::filesystem::remove(pathFromUtf8(cached), rec);
        startReader(src, spec, blame);
        return;
    }
    std::string e = readerFinish(j->src, j->spec, j->out, j->argv, j->r, jStat,
                                 j->vpre.get(), j->vdecErr, j->cancel.load());
    const std::string blame = j->blame;
    std::error_code ec;
    std::filesystem::remove(pathFromUtf8(j->errFile), ec);
    app.rdJob.reset();
    if (!e.empty()) toast(blame + e, true);
}

// Drive a started reader to the end on THIS thread. The frame loop is the only
// other caller of pollReader, and a run with no frame loop - a selftest, or the
// command line before the window exists - would otherwise leave the job hanging
// and the file unopened. The waiting is the ONLY thing this puts back: the job,
// the cancel flag and readerFinish are the same ones the window drives, so a
// test that calls this is testing the path the user takes.
static void waitForReader() {
    while (app.rdJob || !app.rdQueue.empty()) {
        pollReader();
        if (app.rdJob && !app.rdJob->done.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

// §4.13: only an explicitly chosen adapter runs, and the first time a given one
// is used the user sees the EXACT command. Not a paraphrase - the thing that
// will be executed, so that "what is this about to run?" has a real answer.
static bool readerNeedsConfirming(const std::string& spec) {
    for (const auto& s : app.readerShown) if (s == spec) return false;
    return true;
}
static void readerConfirmed(const std::string& spec) {
    if (readerNeedsConfirming(spec)) app.readerShown.push_back(spec);
}
static std::string readerCommandLine(const std::string& src, const std::string& spec) {
    std::string why;
    // ...IfKnown: this is drawn EVERY FRAME while the picker is open, and the
    // picker is open in the same window that has to keep answering while a
    // reader runs (board 304). It still probes when nobody else is - §4.13's
    // display must work before the first run of the process - but it will not
    // wait behind a job thread's probe; it says so and asks again next frame.
    std::string py = adapter::findPythonIfKnown(app.pythonExe, why);
    std::string script = runAdapterScript();
    if (py.empty()) return "(" + why + ")";
    if (script.empty()) return "(run_adapter.py not found next to this build)";
    // The command shown must be the command run, so it carries the RESOLVED
    // reader (§4.13.2). A bare name here would show a line that is not what
    // starts, which is the one thing this display exists to prevent.
    ReaderLookup look = resolveReaderFile(spec);
    if (look.file.empty()) return "(no such reader - see the Reader panel)";
    // ...and from the SAME builder the run uses, for the same reason one line up.
    // This display used to spell its own argv and had drifted: it showed
    // `-o <cache>.npz` when what runs is `-u ... --stream` (readerArgv).
    return adapter::showCommand(
        readerArgv(py, script, look.file + ":" + readerFuncOf(spec), src));
}

// ---- Open in new window (todo-open item 28) ---------------------------------
// A second, INDEPENDENT viewer: separate process, separate cur(), separate
// panels - the route the decision record chose over generalising cur(). The
// spawn is a pure argv builder plus a detached exec, kept apart so
// --newwin-selftest can assert the exact command line without starting one.
static std::string selfExePath() {
#if defined(_WIN32)
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return std::filesystem::path(buf).u8string();
#elif defined(__APPLE__)
    // No /proc on macOS: dyld answers, the same call plugin_host::exeDir makes.
    // Until this branch existed the macOS fallback below was argv[0], and the
    // --localbrowse-selftest child (argv[0] = `./viewer` from a foreign cwd)
    // is what noticed - on the macOS runner, with Windows and Linux green
    // (#289). canonical(): dyld may hand back a symlink or a `./` segment.
    uint32_t sz = 0;
    _NSGetExecutablePath(nullptr, &sz);
    std::vector<char> buf(sz + 1, 0);
    if (sz && _NSGetExecutablePath(buf.data(), &sz) == 0) {
        std::error_code ec;
        std::filesystem::path p = std::filesystem::canonical(buf.data(), ec);
        return (ec ? std::filesystem::path(buf.data()) : p).u8string();
    }
#else
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n > 0) { buf[n] = 0; return buf; }
#endif
    // The OS would not say. app.exePath is what main() fell back to when THIS
    // query failed at startup - argv[0], right unless the cwd changed - and
    // never anything else, so the two cannot disagree (#289).
    return app.exePath;
}

// The command line that makes "the same image look the same" in the child:
// - a stack passes its HEAD file, and --stack always regroups the numbered
//   siblings there without the picker;
// - the CFA interpretation rides along when one is set (pattern before --cfa,
//   which reads best; parseCli accepts either order);
// - --window-offset 40,40 cascades the child off its parent;
// - --secondary makes the child's prefs read-only (see savePrefs).
// Remote docs pass their ssh:// url - the CLI already parses it. Pure on
// purpose: the selftest asserts the exact argv this returns.
static std::vector<std::string> newWindowArgv(const ImageDoc* d) {
    if (!d) return {};
    const ImageDoc* head = d;
    if (d->seqId != 0)                 // a stack reopens from its head file
        for (const auto& o : app.images)
            if (o && o->seqId == d->seqId && o->seqIndex < head->seqIndex)
                head = o.get();
    std::string target = !head->src->remoteUrl.empty() ? head->src->remoteUrl : head->src->path;
    if (target.empty()) return {};     // nothing on disk behind this row
    std::vector<std::string> av{ selfExePath(), "--secondary",
                                 "--window-offset", "40,40" };
    if (d->seqId != 0) { av.push_back("--stack"); av.push_back("always"); }
    if (d->cfa != 0) {
        av.push_back("--bayer-pattern");
        av.push_back(CFA_PATTERNS[d->cfaPattern & 3]);
        av.push_back("--cfa");
        av.push_back(d->cfa == 2 ? "quad" : "bayer");
    }
    av.push_back(target);
    return av;
}

#if defined(_WIN32)
// CreateProcessW takes ONE string: quote an argument the way CommandLineToArgvW
// unquotes one (backslashes double before a quote; the quote itself escapes).
static std::wstring quoteArgW(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
    std::wstring r = L"\"";
    size_t bs = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { bs++; continue; }
        if (c == L'"') { r.append(bs * 2 + 1, L'\\'); r += L'"'; bs = 0; continue; }
        r.append(bs, L'\\'); bs = 0; r += c;
    }
    r.append(bs * 2, L'\\');
    r += L'"';
    return r;
}
#endif

// Detached on purpose: no inherited handles (a pipe rides along and ties the
// child's lifetime to ours), its own process group, no console tie - closing
// the window that spawned it must never take the child down. outPid is for the
// selftest, which has to prove the child actually starts under these flags.
static bool spawnDetached(const std::vector<std::string>& av,
                          unsigned long* outPid = nullptr) {
    if (av.empty()) return false;
#if defined(_WIN32)
    std::wstring cmd;
    for (const auto& a : av) {
        if (!cmd.empty()) cmd += L' ';
        cmd += quoteArgW(pathFromUtf8(a).wstring());
    }
    std::vector<wchar_t> cl(cmd.begin(), cmd.end());
    cl.push_back(0);                       // CreateProcessW may write into it
    STARTUPINFOW si{}; si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(pathFromUtf8(av[0]).wstring().c_str(), cl.data(),
                        nullptr, nullptr, FALSE /* inherit NO handles */,
                        CREATE_NEW_PROCESS_GROUP | DETACHED_PROCESS,
                        nullptr, nullptr, &si, &pi))
        return false;
    if (outPid) *outPid = (unsigned long)pi.dwProcessId;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);              // hold nothing of the child's
    return true;
#else
    // double fork: the grandchild reparents to init, so no zombie ever waits on
    // this process and no signal of ours reaches it
    std::vector<char*> args;
    for (const auto& a : av) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    std::unique_lock<std::mutex> spawnLk(processSpawnMutex());   // spawn_lock.h
    pid_t mid = fork();
    if (mid > 0) spawnLk.unlock();
    if (mid < 0) return false;
    if (mid == 0) {
        setsid();
        pid_t gc = fork();
        if (gc == 0) { execv(args[0], args.data()); _exit(127); }
        _exit(gc > 0 ? 0 : 1);
    }
    int st = 0;
    waitpid(mid, &st, 0);
    if (outPid) *outPid = 0;               // the grandchild's pid is not observable
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
#endif
}

static void openInNewWindow(const ImageDoc* d) {
    std::vector<std::string> av = newWindowArgv(d);
    if (av.empty()) {
        toast("no file behind this row - it cannot reopen in a new window", true);
        return;
    }
    if (!spawnDetached(av)) {
        toast("could not start a new window", true);
        return;
    }
    const std::string& target = av.back();
    if (target.compare(0, 6, "ssh://") == 0) {
        // the cost is visible: a second window is a second ssh session
        std::string host, rp;
        remote::parseUrl(target, host, rp);
        toast("new window: opens its own connection to " + host);
    } else {
        toast("opening " + baseName(target) + " in a new window");
    }
}

// Pre-rendered session text and a file already open for it. A SIGSEGV handler may
// be running on a corrupted heap: allocating, opening files, or touching ImGui
// there is how a crash-recovery feature turns into a hang. Everything expensive
// happens while the process is still healthy; the handler only write()s.
static std::string g_crashText;
static int g_crashFd = -1;

static void refreshCrashSnapshot() {
    if (app.images.empty()) { g_crashText.clear(); return; }
    std::ostringstream os;
    writeSessionTo(os);
    g_crashText = os.str();
}

// NOT INHERITED (#319, measured). A windowed start spawns a child that lives as
// long as it does - `viewer --serve --serve-readers`, the local reader peer -
// and a child started with inherited handles holds its own copy of this one.
// releaseCrashFileFor then closes OUR copy and the rename still meets an open
// file: every autosave of a windowed run on Windows failed "Permission denied"
// and left the 0-byte file this open had created, so the next start had no
// session to come back to. _O_NOINHERIT / O_CLOEXEC keep the fd this process's
// alone; --startup-selftest S6 asserts the flag.
static void openCrashFile() {
    std::string p = autosavePath();
    if (p.empty()) return;
#if defined(_WIN32)
    g_crashFd = _wopen(pathFromUtf8(p).wstring().c_str(),
                       _O_CREAT | _O_RDWR | _O_BINARY | _O_NOINHERIT,
                       _S_IREAD | _S_IWRITE);
#else
    g_crashFd = open(pathFromUtf8(p).c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
#endif
}

// The two halves of the handshake saveSession performs around the rename; the
// reasoning is written out at their forward declarations, beside the writer
// that needs them. Answering "is this the file we hold open" by PATH and not by
// identity is on purpose: a false negative costs a failed save that reports
// itself and leaves the old file whole, which is the outcome this whole change
// is about, while stat()-ing the target on every autosave would buy nothing.
static bool releaseCrashFileFor(const std::string& path) {
    if (g_crashFd < 0 || path.empty() || path != autosavePath()) return false;
#if defined(_WIN32)
    _close(g_crashFd);
#else
    close(g_crashFd);
#endif
    g_crashFd = -1;                 // the handler checks this: it now writes nothing
    return true;
}

static void retakeCrashFile() { openCrashFile(); }

static void crashHandler(int sig) {
    static volatile sig_atomic_t inHandler = 0;
    if (!inHandler) {
        inHandler = 1;
        // ONE LINE, UNCONDITIONALLY, before anything else is attempted.
        //
        // The session write below needs a snapshot that does not exist until
        // documents are open, and this handler is now armed long before that:
        // main() arms it before the font atlas is baked, because a font file is
        // the first UNTRUSTED input this process reads and stb_truetype cannot
        // be made safe against a truncated one. A crash with nothing to save
        // still has to leave a mark - without it a start-up crash is
        // indistinguishable from a silent exit, which is exactly what the
        // truncated-font crash looked like from the outside (exit 139, no
        // output at all).
        //
        // Built by hand rather than with snprintf: a signal handler may be
        // running on a corrupted heap, and only write() is safe here.
        {
            char line[64];
            int n = 0;
            // SIGTERM IS NOT A CRASH (review P3). It is what a window manager,
            // a service stop or `kill` sends to ask a process to go away, and
            // this handler is registered for it so the session still gets
            // written - but calling it "crashed" sends a reader looking for a
            // defect that did not happen.
            const char* head = (sig == SIGTERM) ? "\nviewer: asked to stop (signal "
                                                : "\nviewer: crashed on signal ";
            for (const char* q = head; *q; q++) line[n++] = *q;
            int v = sig < 0 ? 0 : sig;
            char d[8]; int dn = 0;
            if (v == 0) d[dn++] = '0';
            while (v > 0) { d[dn++] = (char)('0' + v % 10); v /= 10; }
            while (dn > 0) line[n++] = d[--dn];
            if (sig == SIGTERM) line[n++] = ')';
            line[n++] = '\n';
#if defined(_WIN32)
            _write(2, line, (unsigned)n);
#else
            ssize_t ign0 = write(2, line, (size_t)n); (void)ign0;
#endif
        }
        if (g_crashFd >= 0 && !g_crashText.empty()) {
            const char* p = g_crashText.data();
            size_t n = g_crashText.size();
#if defined(_WIN32)
            _lseek(g_crashFd, 0, SEEK_SET);
            while (n) { int w = _write(g_crashFd, p, (unsigned)n); if (w <= 0) break; p += w; n -= (size_t)w; }
            _chsize(g_crashFd, (long)g_crashText.size());
            _commit(g_crashFd);
#else
            lseek(g_crashFd, 0, SEEK_SET);
            while (n) { ssize_t w = write(g_crashFd, p, n); if (w <= 0) break; p += w; n -= (size_t)w; }
            if (ftruncate(g_crashFd, (off_t)g_crashText.size()) != 0) { /* best effort */ }
#endif
            // SIGTERM IS NOT A CRASH HERE EITHER (review round 5 P2). The
            // branch at the top of this handler was given its own word and
            // this one was not, so a window manager's stop printed "viewer:
            // asked to stop (signal 15)" and then "viewer crashed" immediately
            // under it - one handler contradicting itself in two lines.
            //
            // THE AXIS IS EVERY STRING IN THIS HANDLER THAT NAMES THE EVENT,
            // not the line a review pointed at: there are exactly two, the
            // head above and this one, and a third has to be written as a
            // branch from the start or it will be the next of these.
            static const char crashed[] =
                "\nviewer crashed; session written to the autosave file\n";
            static const char stopped[] =
                "\nviewer stopped; session written to the autosave file\n";
            const bool term = (sig == SIGTERM);
            const char* msg = term ? stopped : crashed;
            const size_t mn = (term ? sizeof stopped : sizeof crashed) - 1;
#if defined(_WIN32)
            _write(2, msg, (unsigned)mn);
#else
            ssize_t ign = write(2, msg, mn); (void)ign;
#endif
        }
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

// The doc a session line names, by §6.2's identity minus the disk baseline -
// (path, member). A container (and a reader's result) is ONE unit: the first
// line that names its file rebuilds the whole tree, and the loader leaves
// cur() on whichever doc it happened to finish with, so neither that line nor
// any later one can assume cur() is the doc it is about.
//
// `from` is what keeps a file legitimately opened TWICE in one session apart:
// a line that opened something looks only among the docs IT added, and only a
// line that opened nothing (the already-here dedupe) searches the whole list.
// A stack's frames all share both halves of the key; the first of them is
// where the line's display state goes, and loadSession spreads it over the
// stack from there. Previews are never in a session and never a target.
static int sessionDocAt(const std::string& path, const std::string& member, size_t from) {
    for (int i = (int)from; i < (int)app.images.size(); i++) {
        const ImageDoc* d = app.images[i].get();
        if (d->preview || d->src->path != path || d->src->member != member) continue;
        return i;
    }
    return -1;
}

// ---- session lines that have to wait for the doc they describe --------------
// See App::RestoreWait. One entry per doc, because both lines are about the
// same arrival: a second line for a doc already waiting fills in its other
// half rather than queueing behind it.
static App::RestoreWait& restoreWaitFor(const ImageDoc& im) {
    for (auto& w : app.restoreWait) if (w.uid == im.uid) return w;
    App::RestoreWait w;
    w.uid = im.uid;
    w.doc = im.name;
    app.restoreWait.push_back(std::move(w));
    return app.restoreWait.back();
}
// Has the stack `im` heads stopped arriving? Its rescan is not queued, not
// running, and no decoded frame of it is waiting to land. A single image whose
// rescan is still queued is not settled either: it is about to be a stack.
static bool ownRangeStackSettled(const ImageDoc& im) {
    for (const auto& r : app.seqRestore) if (r.uid == im.uid) return false;
    if (im.seqId == 0) return true;
    if (app.seqRunning && app.seqLoadingId == im.seqId) return false;
    return !seqReadyPending();
}
// Give frame `k` of `im`'s stack its own range. False = not yet (the stack is
// still arriving); true = answered, which includes the refusal - a frame that
// is not in a settled stack is said, into the session's report when the line is
// still being read (rep), as a toast when it is answered later.
// While the session is still being read, a single image is never answered: its
// `seqload` line, which makes it a stack, comes after this one.
static bool applyOwnRangeNow(const ImageDoc& im, int k, float b, float w, SessionReport* rep) {
    if (!ownRangeStackSettled(im) || (rep && im.seqId == 0)) return false;
    ImageDoc* f = nullptr;
    if (im.seqId > 0)
        for (int idx : framesOfSeq(im.seqId))
            if (app.images[idx]->seqIndex == k) { f = app.images[idx].get(); break; }
    if (!f) {
        const std::string why = "framerange: frame " + std::to_string(k) + " not in stack";
        if (rep) rep->note(LK_LineRejected, why);
        else toast(im.name + ": " + why, true);
        return true;
    }
    f->rangeOwn = true;
    f->black = b; f->white = w;
    f->texDirty = true;
    return true;
}
static void parkRestoreWait(const ImageDoc& im, int seqFrame) {
    restoreWaitFor(im).seqFrame = seqFrame;
}
static void parkRestoreWait(const ImageDoc& im, int x, int y, int w, int h,
                            bool fromSession = true) {
    App::RestoreWait& e = restoreWaitFor(im);
    e.cx = x; e.cy = y; e.cw = w; e.ch = h;
    e.cropFromSession = fromSession;
}

// Drained from the frame loop, right after the remote fetch pump - so a frame
// that landed this frame is acted on in the same one, and a headless run
// (which advances only while something is pending) keeps turning until these
// are gone. See the `working |=` list in core/main.cpp.
static void pumpRestoreWaits() {
    for (size_t i = 0; i < app.restoreWait.size();) {
        App::RestoreWait& w = app.restoreWait[i];
        ImageDoc* im = nullptr;
        for (auto& q : app.images) if (q->uid == w.uid) { im = q.get(); break; }
        if (!im) { app.restoreWait.erase(app.restoreWait.begin() + i); continue; }  // closed: nothing to say
        // "nothing more is coming" is the fetcher's own idle, which is what
        // watch.inc's busy test already uses. Asked ONCE per entry and applied
        // to both halves, so a stack that stopped growing and a fetch that
        // never completed are given up on in the same frame rather than one
        // pump apart.
        const bool quiet = app.rfPending <= 0;
        bool done = true;

        if (w.seqFrame >= 0) {
            bool found = false;
            if (im->seqId != 0)
                for (int idx : framesOfSeq(im->seqId))
                    if (app.images[idx]->seqIndex == w.seqFrame) {
                        selectImage(idx); found = true; break;
                    }
            if (found) w.seqFrame = -1;
            else if (quiet) {
                toast(w.doc + ": this session was left on frame " +
                      std::to_string(w.seqFrame) + ", and that frame did not come "
                      "back - showing what did", true);
                w.seqFrame = -1;
            } else done = false;
        }

        if (!w.ownRanges.empty()) {
            if (ownRangeStackSettled(*im) && quiet) {
                for (const auto& o : w.ownRanges)
                    applyOwnRangeNow(*im, o.seqIndex, o.black, o.white, nullptr);
                w.ownRanges.clear();
            } else done = false;
        }

        if (w.cw > 0) {
            // Not `quiet`: this one has a precise signal of its own. The crop
            // is refused for exactly one reason (remoteStep > 1) and the fetch
            // that clears it either lands or records remoteErr, so waiting on
            // the fetcher's idle would give up on a doc whose frame arrives a
            // moment later in a busy queue.
            const char* whose = w.cropFromSession ? "the crop this session saved"
                                                 : "the recipe's crop";
            if (im->src->remoteStep <= 1) {
                if (cropInPlace(*im, w.cx, w.cy, w.cw, w.ch)) {
                    if (im == cur()) app.fitRequested = true;
                } else {
                    toast(w.doc + ": " + whose + " could not be applied", true);
                }
                w.cw = 0;
            } else if (!im->src->remoteErr.empty()) {
                toast(w.doc + ": the full frame never arrived, so " + whose +
                      " was not applied", true);
                w.cw = 0;
            } else done = false;
        }

        if (done) app.restoreWait.erase(app.restoreWait.begin() + i);
        else i++;
    }
}

// reportOut, when given, receives the SessionReport for this LOAD: what the
// file asked for that the restore could not do (board row 126). The two toasts
// at the bottom of this function used to be the whole of it, and neither could
// be asked for by a caller.
static std::string loadSession(const std::string& path,
                              SessionReport* reportOut = nullptr) {
    SessionReport rep;
    std::vector<uint8_t> buf;
    if (!readFileBytes(path, buf)) return "cannot read session file";
    std::string text((const char*)buf.data(), buf.size());
    std::istringstream ss(text);
    std::string line;
    if (!std::getline(ss, line) || line.rfind("viewer-session", 0) != 0)
        return "not a viewer session file";
    // A safety net, not the capture: main() freezes the prefs layer right after
    // loadPrefs() and every windowed run therefore arrives here with it already
    // active. This still catches the paths that never went through main()'s
    // startup - the windowless selftests - and it is deliberately a no-op when
    // the layer is already frozen, because the values here are the EFFECTIVE
    // ones and freezing them now would be the leak all over again.
    if (!g_prefsBaseActive) capturePrefsBase();
    closeAll();                    // stops the loader and empties every open
                                   // queue: orphan frames from a previous load
                                   // must not graft onto the restored list
    // A container/reader rebuild inside the replay re-declares its sets; their
    // Refs must wait for the gate (see g_sessionRestoring at its definition),
    // or every save/load cycle grows a twin of each referenced stack.
    g_sessionRestoring = true;
    app.anns.clear();
    app.selectedAnn = 0;
    app.annRev++;
    // a session without tchart lines (every file before #314) is ONE chart on
    // the default axis - what such a session always showed
    app.tcharts.assign(1, App::TemporalChart{});
    bool tchartsFromFile = false;
    // the seqaxis triple being read (#314): vals and unit wait here until the
    // name line closes the axis, which then lands on the stack (or its queued
    // restore) by NAME - replacing one of that name, adding otherwise
    App::NamedAxis pendAxis;
    bool pendAxisOk = false;
    // A stack whose image line carries seqaxis lines gets the SESSION's axes,
    // in the session's order, INSTEAD of what its file declared: the file was
    // re-read before these lines (a .vnz's timestamps / covariates land on
    // open), and merging would bring back an axis the user removed and move
    // the default (axes[0]) to the file's. A stack with no seqaxis lines keeps
    // the file's axes. These are the stacks already cleared for it.
    std::vector<int> axesFromSession;
    std::vector<std::string> failures;   // reported as one summary, not one toast each
    // The member list a `stackmember` block is accumulating for the NEXT
    // `seqload` line (docs/reference-design.md §5.2, board row 267). Read
    // BEFORE seqload, because seqload acts the moment it is read - it queues the
    // rescan, or for a peer folder attaches the stack there and then - so a
    // member list arriving after it would have nothing left to change.
    // (seqIndex, path); sorted by seqIndex when it is consumed, so the order the
    // stack comes back in is the order it was saved in and not the order the
    // lines happen to sit in.
    std::vector<std::pair<int, std::string>> pendingMembers;
    // ...and the other loss this file can suffer: the image line opened, but
    // the STACK around it could not be rebuilt, so what came back is one frame
    // where the session recorded many. Counted separately because it is a
    // different sentence - the picture is here, the stack is not.
    std::vector<std::string> stackFailures;
    int selAnnIndex = -1;
    float zoom = 0; ImVec2 center(0, 0); int current = 0;
    int pendingLut = -1;
    std::string pendingMember;         // .npz array name for the next image line
    std::string pendingReaderHint;     // #179 C: names a reader, NEVER runs one
    int pendingMaterializedIssuer = -1; // -1 legacy/unknown, otherwise KeyedRef::Kind
    uint64_t pendingMaterializedRun = 0;// 0 legacy/unknown; otherwise file-scoped occurrence
    int pendingRead = NR_NATIVE;       // §3.3 reading for the next image line
    bool lastImageOk = false;         // seqload applies to the image just loaded
    bool haveView = false;
    // Old sessions may omit either display line. An absent or malformed line
    // must not create a new Session claim. If the current value was already
    // Session-owned, both value and claim remain: the reader has always left an
    // omitted value intact, and changing only its badge would make it untrue.
    bool gammaFromSession = false, gridFromSession = false;
    // "current" is an ordinal over saved image lines; a line can expand into a
    // whole stack, so resolve it to a real index once that line is fully applied
    // (seqframe, which picks the frame, comes after the image line).
    int lineOrd = -1, wantCurrent = -1, resolvedCurrent = -1;
    int curSeries = -1;               // index into app.seriesRestore, -1 = outside a block
    int curSet = -1;                  // index into app.aSetRestore, same shape
    bool capturing = false;
    // Which cross-reference line a `refmember` would qualify. The three lines
    // that name a doc from ELSEWHERE in the file - cmpslot, stackavg/stacksum,
    // seriesmember/seriessum/seriesframe - speak paths, and two image members
    // of one .npz are one path; the member is the other half of §6.2's identity
    // and the ONLY thing that tells them apart. It rides as a companion line
    // (stackavggen's shape) rather than as a field, because appending a field
    // to a line whose last field is a path would make an older viewer read
    // "path member" as the path and lose the reference outright - where an
    // unknown KEY is simply skipped, and that viewer resolves by path exactly
    // as it does today. Strictly the line DIRECTLY above: a qualifier that can
    // drift onto a different line is not a key.
    enum { RM_NONE, RM_SLOT, RM_AVG, RM_SERIES, RM_DETREND };
    int refFor = RM_NONE;
    auto settleCurrent = [&]() {
        if (capturing) { resolvedCurrent = app.current; capturing = false; }
    };
    auto restOfLine = [](std::istringstream& ls) {
        std::string p; std::getline(ls, p);
        while (!p.empty() && (p[0] == ' ' || p[0] == '\t')) p.erase(0, 1);
        while (!p.empty() && (p.back() == '\r' || p.back() == '\n')) p.pop_back();
        return p;
    };
    // ---- WHICH MATERIALISATION RUN a line belongs to (#219 review) ----------
    //
    // One reader run rebuilds every document that file produced and the session
    // carries one line per document, so a line whose doc is already here must
    // not run the reader a second time. That question used to be asked as "is
    // any open image's path this one", which is right for ONE group and wrong
    // for two: the Reader panel's Load is repeatable, so a session can hold the
    // same path (or the same url) twice, as two independent groups with their
    // own ranges, LUTs and crops. Every line of the second group then found the
    // FIRST group's documents, skipped its run, and resolved onto them - the
    // second set of documents never came back, and its saved state overwrote
    // the first set's.
    //
    // So it is asked per GROUP and per OCCURRENCE instead: a line belongs to the
    // newest run of its path that still has an UNCLAIMED LINE for the member it
    // names. When there is none - because the previous group's documents are all
    // spoken for - the reader runs again, and that second run is what makes the
    // second Load come back as a second group.
    //
    // "Unclaimed LINE", not "unclaimed document", and that distinction is the
    // whole of it: a stack contributes exactly ONE line to the file (isSavedLine
    // - the frame it was left on) while contributing N documents to app.images,
    // and its frames share both halves of (path, member). Counting documents
    // therefore lets a three-frame group answer three lines, so the second Load
    // of a stack-producing reader still found room in the first group and never
    // ran. A line claims the whole stack it lands on; the run is used up when
    // every stack and every lone document in it is spoken for.
    //
    // Both doors, deliberately: codex's補足2 - the local branch had the same
    // path-only test as the remote one, so the two would have disagreed about
    // what a repeated Load restores to.
    struct MaterializedRestoreRun {
        std::string path;
        int issuer = remote::KeyedRef::FromReader;
        uint64_t savedRun = 0;        // additive session occurrence; zero = legacy heuristic
        size_t from = 0;             // where in app.images this run's documents start
        size_t to = 0;               // one run never borrows a later issuer/group's docs
        std::vector<int> takenSeq;   // ...which of its STACKS a line already holds
        std::vector<int> takenDoc;   // ...and which of its lone docs, by index
    };
    std::vector<MaterializedRestoreRun> materializedRuns;
    // The first document of the unclaimed line for (path, member) in the NEWEST
    // matching run, or -1 when no slot remains. For a legacy savedRun==0 line
    // that means "start a new group"; for a named run it means the occurrence
    // is missing/exhausted and the caller deliberately does NOT rebuild it.
    // The FIRST, because that is
    // where a line's display state goes and loadSession spreads it over the
    // stack from there - the same rule sessionDocAt states for the plain case.
    auto materializedSlot = [&](const std::string& path, const std::string& member,
                                int issuer, uint64_t savedRun,
                                MaterializedRestoreRun** runOut) -> int {
        for (size_t i = materializedRuns.size(); i-- > 0;) {
            MaterializedRestoreRun& r = materializedRuns[i];
            if (r.path != path || r.issuer != issuer) continue;
            if (savedRun != 0 && r.savedRun != savedRun) continue;
            if (runOut) *runOut = &r;
            for (int k = (int)r.from; k < (int)r.to; k++) {
                const ImageDoc* d = app.images[k].get();
                if (d->preview || d->src->path != path || d->src->member != member ||
                    d->src->materializedIssuer != issuer) continue;
                const std::vector<int>& t = d->seqId != 0 ? r.takenSeq : r.takenDoc;
                const int id = d->seqId != 0 ? d->seqId : k;
                if (std::find(t.begin(), t.end(), id) != t.end()) continue;
                return k;
            }
            return -1;               // legacy: new group; named run: exhausted/error
        }
        return -1;
    };
    auto materializedSlotTake = [&](const std::string& path, const std::string& member,
                                    int issuer, uint64_t savedRun) {
        MaterializedRestoreRun* run = nullptr;
        const int at = materializedSlot(path, member, issuer, savedRun, &run);
        if (at >= 0 && run) {
            const ImageDoc* d = app.images[at].get();
            if (d->seqId != 0) run->takenSeq.push_back(d->seqId);
            else               run->takenDoc.push_back(at);
        }
        return at;
    };
    while (std::getline(ss, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string key; ls >> key;
        const int refTarget = refFor;   // only the line DIRECTLY above may be qualified
        refFor = RM_NONE;
        if      (key == "gamma") {
            double candidate = 0;
            float gamma = 0;
            if ((ls >> candidate) && displayGammaValue(candidate, gamma)) {
                app.dispGamma = gamma;
                gammaFromSession = true;
            }
        }
        else if (key == "grid")  {
            int g = app.showGrid ? 1 : 0;
            if (ls >> g) { app.showGrid = g != 0; gridFromSession = true; }
        }
        else if (key == "zoom")  { ls >> zoom; haveView = true; }
        else if (key == "center")  ls >> center.x >> center.y;
        else if (key == "current") ls >> wantCurrent;
        else if (key == "linkrange") { int on = 0; ls >> on >> app.linkBlack >> app.linkWhite;
                                       app.linkRange = on != 0; }
        // the stack's rule (#321): 0 each frame fits itself, 1 one range - the
        // numbers "Auto per frame" / "Per stack" always wrote. 2 (the comment's
        // old "everything") was never a mode any control set, and main drew
        // every image at its own saved range under it - which is one range
        // with the link left as `linkrange` says; anything else is not a rule
        // and leaves the one in force.
        else if (key == "rangescope") {
            int r = -1; ls >> r;
            if (r == RR_EachFrame || r == RR_OneRange) app.rangeRule = r;
            else if (r == 2) app.rangeRule = RR_OneRange;
        }
        // Each half checked on its own, and each left alone when the file
        // cannot answer for it: a session written by a newer build (or hand
        // -edited) must not be able to set a target of 0, which divides, or a
        // flavour index that names nothing. The locals start at what the
        // program already holds, so a short line is a no-op rather than a
        // reset (#252).
        else if (key == "autoflavor") {
            int fl = app.autoFlavor, bm = app.medBlackMode;
            float tg = app.medTarget, bv = app.medBlackValue;
            ls >> fl >> tg >> bm >> bv;
            if (fl >= AF_MinMax && fl <= AF_Median)  app.autoFlavor = fl;
            if (tg > 0.0f && tg < 1.0f)              app.medTarget = tg;
            if (bm >= MB_Value && bm <= MB_MinPct)   app.medBlackMode = bm;
            if (std::isfinite(bv))                   app.medBlackValue = bv;
        }
        else if (key == "cmpfollow") { int on = 1; ls >> on; app.compareFollowFrame = on != 0; }
        // 0..3 (3 = each side fits itself, #301). A value this build does not
        // know keeps the current mode rather than landing on an unnamed one.
        else if (key == "cmprange") { int m = -1; ls >> m;
                                      if (m >= 0 && m <= 3) app.compareRangeMode = m; }
        else if (key == "cmpslot")  { int fi = -1; ls >> fi;
                                      std::string pth; std::getline(ls, pth);
                                      if (!pth.empty() && pth[0] == ' ') pth.erase(0, 1);
                                      if (!pth.empty()) {
                                          app.cmpSlotRestore.push_back({ fi, pth, {} });
                                          refFor = RM_SLOT;
                                      } }
        // The member half of the three path-keyed cross-references above/below
        // (see refFor): it qualifies the line it follows and nothing else.
        else if (key == "refmember") {
            std::string m = restOfLine(ls);
            if (m.empty()) continue;
            if (refTarget == RM_SLOT && !app.cmpSlotRestore.empty())
                app.cmpSlotRestore.back().member = m;
            else if (refTarget == RM_AVG && !app.avgRestore.empty())
                app.avgRestore.back().member = m;
            else if (refTarget == RM_DETREND && !app.dtRestore.empty())
                app.dtRestore.back().member = m;
            else if (refTarget == RM_SERIES && curSeries >= 0 &&
                     !app.seriesRestore[curSeries].members.empty())
                app.seriesRestore[curSeries].members.back().member = m;
        }
        // pre-tri-state prefs: the old bool maps onto "B uses A's" / "each own".
        // NOT onto the new default - it records a choice somebody actually made.
        else if (key == "cmpshare") { int on = 1; ls >> on; app.compareRangeMode = on ? 1 : 0; }
        else if (key == "abstats") { ls >> app.abStatsLayout >> app.histPlane;
                                     app.abStatsLayout = std::clamp(app.abStatsLayout, 0, 2);
                                     app.histPlane = std::clamp(app.histPlane, -1, 3); }
        else if (key == "roichannel") ls >> app.roiChannel;
        else if (key == "projstatlayout") { int dp = -1, ar = 0, so = 0;
                                            ls >> app.projStatLayout >> dp >> ar >> so;
                                            app.projStatLayout = std::clamp(app.projStatLayout, 0, 2);
                                            app.projDecimals = std::clamp(dp, -1, 6);
                                            app.projAllRow = ar != 0;
                                            app.projStatOrder = std::clamp(so, 0, 1); }
        else if (key == "projection") { int h = 1, v = 1;
                                        ls >> app.projMode >> app.projYMode >> app.projYLo
                                           >> app.projYHi >> h >> v;
                                        app.showProjH = h != 0; app.showProjV = v != 0; }
        else if (key == "analysis") {
            int a = 0, r = 0;
            float rv = 0.5f;
            ls >> app.anaSel >> a;
            app.anaAuto = a != 0;
            if (ls >> r >> rv) { app.anaRefOn = r != 0; app.anaRef = rv; }   // >= this rev
        }
        else if (key == "histlog") { int on = 1; ls >> on; app.histLog = on != 0; }
        // #253. The fps is validated on the way IN, not only in the modal: a
        // hand-edited 0 or a NaN would otherwise reach the writer, which can
        // only refuse it - after the user has picked a file name.
        else if (key == "video") { float f2 = 0; int fmt = 0;
                                   if ((ls >> f2) && f2 > 0 && std::isfinite(f2)) app.videoFps = f2;
                                   if (ls >> fmt) app.videoFormat = std::clamp(fmt, 0, 1); }
        else if (key == "seriespanel") {   // Series Analysis panel settings (§3.3)
            int tp = 0, db = 0, fm = 0, wm = 0;
            double lo = 0, hi = 0;
            ls >> tp >> db >> fm >> wm >> lo >> hi;
            app.lin.tablePlane = std::clamp(tp, 0, 3);
            app.lin.snrDb = db != 0;
            app.lin.fitMethod = std::clamp(fm, 0, 1);
            app.lin.winMode = std::clamp(wm, 0, 2);
            if (std::isfinite(lo)) app.lin.winLo = lo;
            if (std::isfinite(hi)) app.lin.winHi = hi;
        }
        else if (key == "tchart") {        // one Temporal chart (#314)
            std::string kind;
            ls >> kind;
            App::TemporalChart c;
            if (kind == "frame") c.xKind = App::TemporalChart::XFrame;
            else if (kind == "axis") {
                c.xKind = App::TemporalChart::XNamed;
                c.xName = restOfLine(ls);
            } else if (kind != "default") {
                rep.note(LK_LineRejected, "tchart");
                continue;
            }
            if (!tchartsFromFile) { app.tcharts.clear(); tchartsFromFile = true; }
            if ((int)app.tcharts.size() < App::TemporalChart::kMax) app.tcharts.push_back(c);
        }
        // "npyaxis" is deliberately NOT parsed any more (§3.4): the flag it
        // restored no longer exists, and an old session's value falls through
        // the chain like any unknown key rather than being half-honoured.
        else if (key == "compare") { int ab = 0, fa = 0;
                                     ls >> app.compareMode >> app.wipeFrac >> app.splitFrac;
                                     if (ls >> app.diffGain >> ab) app.diffAbs = ab != 0;  // v2
                                     if (ls >> fa >> app.flipPeriod) app.flipAuto = fa != 0;  // v3
                                     app.compareMode = std::clamp(app.compareMode, 0, 4);
                                     app.flipPeriod = std::clamp(app.flipPeriod, 0.05f, 10.0f);
                                     app.wipeFrac = std::clamp(app.wipeFrac, 0.03f, 0.97f);
                                     app.splitFrac = std::clamp(app.splitFrac, 0.03f, 0.97f); }
        else if (key == "compareb") {   // "<frameIndex|-1> <name>"; v1 files: just a name
            std::streampos save = ls.tellg();
            int fi = -1;
            if (ls >> fi) { app.compareBSeq = fi; }
            else { ls.clear(); ls.seekg(save); app.compareBSeq = -1; }
            app.compareB = restOfLine(ls);
            app.compareBUid = 0;        // resolved by name+frame on first use
        }
        else if (key == "panels") {
            // trailing fields are optional: sessions written before a panel
            // existed keep their meaning, and its default stays put
            int a = 1, b = 1, c2 = 1, d2 = 1, e2 = 1, f2 = 1, g2 = 0, h2 = 0, i2 = 0, j2 = 0;
            ls >> a >> b >> c2 >> d2 >> e2 >> f2 >> g2 >> h2 >> i2 >> j2;
            app.showFiles = a != 0; app.showInspector = b != 0; app.showRois = c2 != 0;
            app.showAnalysis = d2 != 0; app.showHistogram = e2 != 0; app.showTemporal = f2 != 0;
            app.showProjection = g2 != 0; app.showSeriesAnalysis = h2 != 0; app.showRemote = i2 != 0;
            app.showSetAnalysis = j2 != 0;
        }
        else if (key == "rbplace") {
            // "<num> <url>": where a Browse instance stood (item 10, A5).
            // Reconnects asynchronously through that instance's own worker;
            // a failure shows inline in that instance, never a global dialog.
            int n = 1;
            ls >> n;
            sessionRestoreBrowsePlace(n, restOfLine(ls));
        }
        else if (key == "layout_begin") {
            std::string ini, l2;
            while (std::getline(ss, l2)) {
                if (l2.rfind("layout_end", 0) == 0) break;
                if (!l2.empty() && l2[0] == '|') l2.erase(l2.begin());
                while (!l2.empty() && (l2.back() == '\r' || l2.back() == '\n')) l2.pop_back();
                ini += l2;
                ini += "\n";
            }
            {   // sessions saved before the "Remote" -> "Browse###Remote"
                // rename: migrate the window entry or the panel undocks
                size_t p;
                while ((p = ini.find("[Window][Remote]")) != std::string::npos)
                    ini.replace(p, strlen("[Window][Remote]"), "[Window][Browse###Remote]");
                // ...and before "Linearity" -> "Series Analysis###Linearity"
                // (docs/analysis-layers.md §3.3 renamed the panel): same rule
                while ((p = ini.find("[Window][Linearity]")) != std::string::npos)
                    ini.replace(p, strlen("[Window][Linearity]"),
                                "[Window][Series Analysis###Linearity]");
            }
            // applied between frames: loading dock settings mid-frame is not safe
            app.pendingLayout = std::move(ini);
            app.resetLayout = false;   // otherwise the default rebuild wipes it
        }
        else if (key == "lut") ls >> pendingLut;   // applies to the next image line
        else if (key == "member") pendingMember = restOfLine(ls);
        else if (key == "readerhint") pendingReaderHint = restOfLine(ls);
        else if (key == "materializedissuer" || key == "remoteissuer") {
            // `remoteissuer` was used by a development build before the key was
            // generalised to local and remote materialisations.  Accepting it is
            // harmless and keeps those additive session files readable.
            const std::string issuer = restOfLine(ls);
            if (issuer == "reader")
                pendingMaterializedIssuer = remote::KeyedRef::FromReader;
            else if (issuer == "npz")
                pendingMaterializedIssuer = remote::KeyedRef::FromNpz;
            else
                pendingMaterializedIssuer = -1;  // malformed/unknown stays fail-safe legacy
        }
        else if (key == "materializedrun") {
            unsigned long long run = 0;
            pendingMaterializedRun = (ls >> run) ? (uint64_t)run : 0;
        }
        else if (key == "npyread") {              // §3.3, applies to the next image line
            int r = NR_NATIVE;
            ls >> r;
            pendingRead = (r >= NR_NATIVE && r <= NR_FCHW) ? r : NR_NATIVE;
        }
        else if (key == "selann") ls >> selAnnIndex;
        else if (key == "imgbatch") {   // batch of the image above, by name
            std::string nm = restOfLine(ls);
            if (!nm.empty() && lastImageOk && cur()) {
                int bid = batchReuse(nm);
                // A stack the file carries is already wholly managed by one
                // batch here (loadNpy/loadNpz/the container build it in one
                // call), and assigning cur() alone moved its representative
                // frame out on its own - the exact thing moveStackToBatch
                // exists to prevent. "close batch" then closed the whole stack
                // from either side, and the next autosave wrote the leaf batch
                // back, so one save/load cycle silently undid the move.
                // A FOLDER stack's siblings are not here yet (seqId == 0 at
                // this point); they inherit the head's batch at integration,
                // in pumpSequence.
                if (cur()->seqId != 0) moveStackToBatch(cur()->seqId, bid);
                else cur()->batchId = bid;
                app.imagesRev++;
            }
        }
        else if (key == "seqname") {    // user-given stack name (may contain spaces)
            std::string nm = restOfLine(ls);
            if (nm.empty() || !lastImageOk || !cur()) continue;
            if (cur()->seqId != 0) {
                if (App::SeqInfo* si2 = seqInfo(cur()->seqId)) si2->name = nm;
            } else {
                // a FOLDER stack: seqload queued a rescan and the SeqInfo will
                // not exist for many frames. Attach the name to that queued
                // entry instead of dropping it (which is what used to happen,
                // silently, for every renamed folder stack).
                for (auto it = app.seqRestore.rbegin(); it != app.seqRestore.rend(); ++it)
                    if (it->uid == cur()->uid) { it->name = nm; break; }
            }
        }
        // Playback rate and loop (#334), riding the image line exactly as
        // seqname does. A rate that is not positive and finite is "not chosen".
        else if (key == "seqplay") {
            double fps = 0; int loop = 1;
            if (!(ls >> fps) || !(fps > 0) || !std::isfinite(fps) || fps > 1000) fps = 0;
            if (!(ls >> loop)) loop = 1;
            if (!lastImageOk || !cur()) continue;
            if (cur()->seqId != 0) {
                if (App::SeqInfo* si2 = seqInfo(cur()->seqId)) {
                    si2->playFps = fps; si2->playLoop = loop != 0;
                }
            } else {
                for (auto it = app.seqRestore.rbegin(); it != app.seqRestore.rend(); ++it)
                    if (it->uid == cur()->uid) { it->playFps = fps; it->playLoop = loop != 0; break; }
            }
        }
        // The per-frame x axis, three additive keys riding the image line above
        // exactly as seqname does (SeqInfo now, or the queued restore entry for
        // a folder stack). STRICT values: an unreadable token drops the whole
        // axis - a plotted axis with an invented 0 in it is worse than none.
        else if (key == "seqaxisvals" || key == "seqaxisunit" || key == "seqaxisname") {
            if (!lastImageOk || !cur()) continue;
            App::SeqInfo* si2 = cur()->seqId != 0 ? seqInfo(cur()->seqId) : nullptr;
            App::SeqRestore* sr = nullptr;
            if (!si2)
                for (auto it = app.seqRestore.rbegin(); it != app.seqRestore.rend(); ++it)
                    if (it->uid == cur()->uid) { sr = &*it; break; }
            if (!si2 && !sr) continue;
            if (key == "seqaxisvals") {
                std::vector<double> vals;
                bool bad = false;
                std::string tok;
                while (ls >> tok) {
                    char* end = nullptr;
                    double v = strtod(tok.c_str(), &end);
                    if (!end || *end != '\0' || !std::isfinite(v)) { bad = true; break; }
                    vals.push_back(v);
                }
                pendAxis = App::NamedAxis{};
                pendAxisOk = !bad && !vals.empty();
                if (!pendAxisOk) {
                    fprintf(stderr, "session: seqaxisvals unreadable - x axis dropped\n");
                    rep.note(LK_LineRejected, "seqaxisvals");
                } else pendAxis.vals = std::move(vals);
            } else if (key == "seqaxisunit") {
                pendAxis.unit = restOfLine(ls);
            } else {
                pendAxis.name = restOfLine(ls);
                if (pendAxisOk) {
                    if (si2) {
                        if (std::find(axesFromSession.begin(), axesFromSession.end(),
                                      si2->id) == axesFromSession.end()) {
                            si2->axes.clear();
                            axesFromSession.push_back(si2->id);
                        }
                        si2->putAxis(std::move(pendAxis));
                    } else {
                        bool put = false;
                        for (App::NamedAxis& a : sr->axes)
                            if (App::SeqInfo::sameName(a.name, pendAxis.name)) {
                                a = pendAxis; put = true;
                            }
                        if (!put) sr->axes.push_back(pendAxis);
                    }
                }
                pendAxis = App::NamedAxis{};
                pendAxisOk = false;
            }
        }
        // MIGRATION of the old per-stack level. saveSession has never written
        // this key (verified over the whole history: no commit ever emitted
        // it), so it fires only for hand-written or third-party files. Note the
        // old reader also required cur()->seqId != 0, which is FALSE for a
        // folder stack at parse time - it could only ever have worked for an
        // in-file frame axis. This one keys on the PATH, which works for both,
        // and turns into a series only where there is a sweep to speak of.
        else if (key == "seqlevel") {
            // STRICTLY, like the seriesmember branch below. `ls >> lv` stores
            // 0.0 on a failed extraction (C++11 onward), so "notanumber", "1e",
            // "-" and a bare "seqlevel" all sailed through the isfinite guard as
            // a hard measurement at ZERO - and zero here is not a missing point,
            // it is the DARK stack: migrateLegacyLevels gives the series the
            // "lx" prefill so it is fittable out of the box, and linRecompute
            // then anchors the offset on it and MEASURES read noise in a stack
            // nobody declared dark. This branch exists ONLY for hand-written and
            // third-party files, which is precisely the input that carries
            // unparseable text. An unreadable legacy level is no legacy level;
            // a batch of them migrates to nothing, which is what the canon says
            // (値は「読めなければ未設定」... 0 ではない).
            double lv = parseSeriesValue(restOfLine(ls).c_str());
            if (lastImageOk && cur() && !cur()->src->path.empty() && std::isfinite(lv))
                app.seqLevelLegacy.push_back({ cur()->src->path, lv });
        }
        // A computed frame's RECIPE: "the mean of the stack whose first frame is
        // this path". Collected here and resolved after everything is open, for
        // exactly the reason the series block gives below - and taken again
        // rather than reloaded, because there is no file holding the answer.
        else if (key == "stackavg") {
            app.avgRestore.push_back({ restOfLine(ls), {}, FOLD_MEAN, false, 0, 0, {} });
            refFor = RM_AVG;                      // a `refmember` may follow
        }
        else if (key == "stacksum") {
            app.avgRestore.push_back({ restOfLine(ls), {}, FOLD_SUM, false, 0, 0, {} });
            refFor = RM_AVG;
        }
        // A preprocessor product's RECIPE (docs/analysis-layers.md §5): the
        // stage's spec, then the SOURCE stack's head path. Resolved after
        // everything is open, like the average above and for the same reason.
        // An older viewer skips the key and opens the session without the
        // product - which is the correct failure: it cannot make one.
        else if (key == "detrend") {
            App::DetrendRestore r;
            int div = 0;
            ls >> r.spec.method >> r.spec.degree >> r.spec.block >> div;
            r.spec.divide = div != 0;
            r.path = restOfLine(ls);
            if (!r.path.empty() && r.spec.method != DTR_NONE) {
                app.dtRestore.push_back(std::move(r));
                refFor = RM_DETREND;               // a `refmember` may follow
            }
        }
        else if (key == "detrendname") {
            if (!app.dtRestore.empty()) app.dtRestore.back().name = restOfLine(ls);
        }
        // The recipe's generation record (§10.2): count, input tuple digest,
        // and when the saved picture was computed. Attaches to the recipe line
        // just above (the writer keeps them adjacent); a record with no recipe
        // to attach to is dropped, exactly like any other unparseable line -
        // and a recipe WITHOUT a record (an older session) restores with no
        // generation claim, which is the correct silence: it cannot state a
        // change it never recorded.
        else if (key == "stackavggen") {
            if (!app.avgRestore.empty()) {
                auto& r = app.avgRestore.back();
                int cnt = 0; std::string hex;
                ls >> cnt >> hex;
                if (cnt > 0 && !hex.empty()) {
                    r.srcCount = cnt;
                    r.srcDigest = strtoull(hex.c_str(), nullptr, 16);
                    r.when = restOfLine(ls);
                    r.hasGen = true;
                }
            }
        }
        // ---- series (系列) block: collected here, RESOLVED later -------------
        // Nothing can be looked up yet - a folder stack is still one loose image
        // with a queued rescan behind it. See resolveSeriesRestore.
        else if (key == "series") {
            App::SeriesRestore r;
            r.name = restOfLine(ls);
            app.seriesRestore.push_back(std::move(r));
            curSeries = (int)app.seriesRestore.size() - 1;
        }
        else if (key == "seriesend") curSeries = -1;
        else if (key == "seriesbatch") {
            if (curSeries >= 0) app.seriesRestore[curSeries].batchName = restOfLine(ls);
        }
        else if (key == "seriesparam") {
            if (curSeries >= 0) app.seriesRestore[curSeries].paramName = restOfLine(ls);
        }
        else if (key == "seriesunit") {
            if (curSeries >= 0) app.seriesRestore[curSeries].unit = restOfLine(ls);
        }
        else if (key == "serieskind") {
            if (curSeries >= 0) { int k = 0; ls >> k; app.seriesRestore[curSeries].kind = k; }
        }
        else if (key == "seriesmember" || key == "seriessum" || key == "seriesframe") {
            // "<value|-> <0|1> <path>". Three keys, one shape: a stack member
            // standing as mean / as sum, and a standalone frame member (§3.3).
            // Both fields as TEXT. A value this program cannot read is UNSET,
            // not 0: atof() turns "notanumber", "1e" or a half-written line into
            // a hard measurement at zero, which the fit then treats as the dark
            // stack. A loader is exactly where that must not be assumed.
            std::string v, inc;
            ls >> v >> inc;
            std::string p = restOfLine(ls);
            if (curSeries < 0) {
                // nothing to attach it to; the block header is what was lost
            } else if (p.empty()) {
                // The path is the LAST field, so a line cut short loses it FIRST
                // (a power loss during the autosave, the crash handler's short-
                // write break, a hand-edit). Such a line never becomes a member,
                // so nothing downstream can count it - which made it the one
                // silent drop left in a loader whose whole contract is that
                // there are none. Count it here and let the toast say so.
                app.seriesRestore[curSeries].truncated++;
            } else {
                double val = parseSeriesValue(v.c_str());
                if (v != "-" && !std::isfinite(val)) app.seriesRestore[curSeries].badValues++;
                int mk = key == "seriessum" ? 1 : key == "seriesframe" ? 2 : 0;
                app.seriesRestore[curSeries].members.push_back({ val, inc != "0", p, mk, {} });
                refFor = RM_SERIES;               // a `refmember` may follow
            }
        }
        // ---- analysisset block (docs/features/adapters/reader-analysisset.md §5.1): collected
        // here, resolved at the drain gate (resolveASetRestore). A reader-read
        // origin re-runs its reader through the image lines above, so the
        // adopt rule (§5.2) has both declarations in hand by the time it fires.
        else if (key == "analysisset") {
            App::ASetRestore r;
            r.name = restOfLine(ls);
            app.aSetRestore.push_back(std::move(r));
            curSet = (int)app.aSetRestore.size() - 1;
        }
        else if (key == "setend") curSet = -1;
        else if (key == "setbatch") {
            if (curSet >= 0) app.aSetRestore[curSet].batchName = restOfLine(ls);
        }
        else if (key == "setreader") {
            if (curSet >= 0) app.aSetRestore[curSet].readerSpec = restOfLine(ls);
        }
        else if (key == "setorigin") {
            if (curSet >= 0) app.aSetRestore[curSet].origin = restOfLine(ls);
        }
        else if (key == "setrole") {   // "<role> <kind> <batch>\t<key>" | "<role> unbound <reason>"
            if (curSet < 0) continue;
            std::string role, kind;
            ls >> role >> kind;
            App::ASetRestore::R rr;
            rr.role = role;
            rr.kind = kind;
            std::string rest = restOfLine(ls);
            if (kind == "unbound") {
                rr.reason = rest;      // restOfLine: the reason may contain anything
            } else if (kind == "stack" || kind == "frame" || kind == "series") {
                // TAB separates batch name from path / series name: both halves
                // can hold spaces, only one can hold a tab (the readerfor rule)
                size_t tab = rest.find('\t');
                if (tab == std::string::npos || tab + 1 >= rest.size()) {
                    // the key is the LAST field, so a cut line loses it first -
                    // counted, the seriesmember truncation rule
                    app.aSetRestore[curSet].truncated++;
                    continue;
                }
                rr.batchName = rest.substr(0, tab);
                rr.key = rest.substr(tab + 1);
            } else {
                // a kind from a future build: counted, never guessed at
                app.aSetRestore[curSet].truncated++;
                continue;
            }
            app.aSetRestore[curSet].roles.push_back(std::move(rr));
        }
        // ("linunit" was read here and is not any more: it is a PREFERENCE -
        //  the prefill a new series starts from - and prefs.txt is its owner,
        //  which is where it has always been written. No writeSessionTo has
        //  ever emitted this key, so no session in existence carries one; a
        //  session that did would be a document changing an application
        //  preference on the way in.)
        // A frame that keeps its own range (#321). Applied once the stack has
        // stopped arriving (pumpRestoreWaits): a frame that lands later copies
        // its stack's range from a frame already here, and an own range applied
        // first would be what it copied. A stack that is complete NOW (a frame
        // axis inside one file) is answered here, refusal included.
        else if (key == "framerange") {
            int k = -1; float b = 0, w = 0;
            if (!(ls >> k >> b >> w) || k < 0 || !(w > b) || !std::isfinite(b) || !std::isfinite(w)) {
                rep.note(LK_LineRejected, "framerange");
                continue;
            }
            if (!lastImageOk || !cur()) continue;
            if (!applyOwnRangeNow(*cur(), k, b, w, &rep))
                restoreWaitFor(*cur()).ownRanges.push_back({ k, b, w });
        }
        else if (key == "seqframe") {   // select the frame this stack was left on
            int want = 0; ls >> want;
            if (lastImageOk && cur() && cur()->seqId != 0) {
                bool found = false;
                for (int idx : framesOfSeq(cur()->seqId))
                    if (app.images[idx]->seqIndex == want) { selectImage(idx); found = true; break; }
                // A stack whose frames live on a peer has ONE of them here: the
                // rest were enqueued by openRemote and arrive over the next
                // seconds, and this parser runs to the end of the file long
                // before they do. So the frame this session was left on was
                // simply not among the frames that existed when the line was
                // read, the loop matched nothing, and the stack came back on
                // frame 0 with nothing said (verify-matrix G5).
                if (!found) {
                    parkRestoreWait(*cur(), want);
                    rep.note(LK_CropDeferred, cur()->name + ": frame " +
                                              std::to_string(want) + " not here yet");
                }
            }
        }
        // ---- an EXPLICIT membership, read back (§5.2, board row 267) -------
        // A stack whose membership was a DECISION (a derived subset, a
        // hand-picked open, a stack spanning two folders) used to come back as
        // "every sibling in the folder, wearing that stack's name": the writer
        // recorded no member list, so the reader's only move was the rescan, and
        // the frames the user excluded were re-admitted. These lines are that
        // list. They must be followed by the `seqload` that consumes them; a
        // block with no seqload after it is dropped by the reset at the end of
        // the image line, which is the same rule `member` and `readerhint`
        // already live by (one image line, one qualifier).
        else if (key == "stackmember") {
            int at = -1;
            ls >> at;
            std::string mp = restOfLine(ls);
            if (at >= 0 && !mp.empty()) pendingMembers.emplace_back(at, mp);
            else rep.note(LK_LineRejected, "stackmember");
        }
        else if (key == "seqload") {   // applies to the image loaded just above
            int on = 0; ls >> on;
            // Whatever `stackmember` block led up to this line, taken now: one
            // seqload consumes one list, and a list left over must not drift
            // onto the next stack (the `member` / `readerhint` rule).
            std::vector<std::pair<int, std::string>> mine;
            mine.swap(pendingMembers);
            std::sort(mine.begin(), mine.end());   // by saved seqIndex
            // only if that image actually loaded, and not when it is already a
            // stack (an in-file frame axis) - that would split it in two
            if (on && lastImageOk && cur() && !cur()->src->path.empty() && cur()->seqId == 0) {
                const std::string p = cur()->src->path;
                const bool isRemote = hasUrlScheme(p);
                // An EXPLICIT membership: the file says which frames this stack
                // is, so no rule is re-applied. Local only, because the writer
                // only writes these for a local stack (a peer folder stack's
                // membership is re-derived from the peer's own grouper, PR #117);
                // a list that arrived for a remote stack is refused out loud
                // rather than half-honoured.
                std::vector<std::string> explicitFiles;
                if (mine.size() >= 2) {
                    if (isRemote) {
                        rep.note(LK_LineRejected,
                                 baseName(p) + ": an explicit membership on a remote "
                                               "stack is not restored");
                    } else {
                        for (const auto& mm : mine) explicitFiles.push_back(mm.second);
                        // The head this line opened has to BE one of them, or the
                        // list is about some other stack and startSequenceLoad
                        // would silently put the head at index 0.
                        bool head = false;
                        for (const std::string& ef : explicitFiles)
                            if (ef == p) { head = true; break; }
                        if (!head) {
                            explicitFiles.clear();
                            rep.note(LK_LineRejected,
                                     baseName(p) + ": its stackmember list does not "
                                                   "contain it");
                        }
                    }
                } else if (mine.size() == 1) {
                    // one member is not a stack; refusing it out loud beats
                    // restoring a "stack" of one frame from a file that meant N
                    rep.note(LK_LineRejected,
                             baseName(p) + ": a one-member stackmember list");
                }
                if (!explicitFiles.empty()) {
                    // No pattern: an explicit list has no folder rule to name it
                    // by, and `seqname` (which the writer emits for every named
                    // stack) carries the display name onto the queued entry the
                    // way it already does for a rescan.
                    app.seqRestore.push_back({ cur()->uid, std::move(explicitFiles),
                                               std::string(), {}, {}, true });
                } else if (isRemote) {
                    // A folder stack whose frames live on a peer. Its siblings
                    // are a LISTING, and findSequenceSiblings below walks THIS
                    // filesystem: handed a url it returns nothing, so this
                    // branch used to fall through doing nothing and saying
                    // nothing. A thirty-frame sweep came back as one loose
                    // frame with its name and its hand-typed axis gone, its
                    // series member unresolvable, and a toast that read clean -
                    // while the same folder opened through File > Open restored
                    // perfectly, which made the difference look like the user's
                    // mistake. Ask the peer for the folder, exactly as the
                    // Browse row that opened it did, and hand the head to the
                    // one function that knows what a remote folder stack is.
                    std::vector<std::string> files;
                    std::string nm, why;
                    if (remoteSequenceSiblings(p, files, nm, why) && files.size() >= 2) {
                        std::string host, rp;
                        int port = 0;
                        remote::parseUrl(p, host, rp, &port);
                        attachRemoteStack(cur(), host, files, nm, port, 0);
                    } else {
                        stackFailures.push_back(why.empty() ? p + ": its folder could not "
                                                              "be listed" : why);
                    }
                } else {
                    std::string pat;
                    std::vector<std::string> files = findSequenceSiblings(p, pat);
                    // queued, not started: see App::seqRestore
                    if (files.size() >= 2)
                        app.seqRestore.push_back({ cur()->uid, std::move(files), pat,
                                                   {}, {} });
                    else
                        // the same silence, on this disk: the folder is gone or
                        // has lost its numbering, and the stack the file asked
                        // for is one frame now. Say which.
                        stackFailures.push_back(baseName(p) + ": no sibling frames beside "
                                                              "it any more");
                }
            }
        }
        else if (key == "ann") {
            App::Ann a; int vis = 1;
            ls >> a.type >> a.x >> a.y >> a.w >> a.h >> a.color >> vis;
            // v1 files stop here; v2 adds the band-toggle memory before the label
            std::streampos save = ls.tellg();
            if (!(ls >> a.prevX >> a.prevW >> a.prevY >> a.prevH)) {
                ls.clear(); ls.seekg(save);
                a.prevW = a.prevH = -1;
            }
            if (a.type < 0 || a.type > 1 || a.x < 0 || a.y < 0 || a.w < 0 || a.h < 0) {
                // reject malformed lines (would read out of bounds) - and SAY so:
                // a ROI that quietly fails to come back is a measurement whose
                // subject moved with nothing on screen to say it did
                rep.note(LK_LineRejected, "ann");
                continue;
            }
            a.color &= 7;
            a.visible = vis != 0;
            a.label = restOfLine(ls);
            if (a.label.empty()) a.label = a.type == 0 ? "ROI" : "P";
            a.id = app.nextAnnId++;
            app.anns.push_back(std::move(a));
            app.annRev++;
        }
        // legacy (pre-annotation sessions)
        else if (key == "pin") { int x = 0, y = 0; ls >> x >> y;
                                 if (x >= 0 && y >= 0) addAnn(1, x, y, 0, 0); }
        else if (key == "roi") { int x = 0, y = 0, w = 0, h = 0; ls >> x >> y >> w >> h;
                                 if (w > 0 && h > 0) addAnn(0, x, y, w, h); }
        else if (key == "image") {
            settleCurrent();              // the previous image line is done
            // A `stackmember` block belongs to the seqload of the image line it
            // followed. Reaching the NEXT image line with one still in hand means
            // no seqload consumed it, so it is dropped HERE rather than allowed
            // to drift onto the next stack - and the drop is said, because a
            // membership silently applied to the wrong stack is the defect this
            // whole key exists to fix, pointed the other way.
            if (!pendingMembers.empty()) {
                rep.note(LK_LineRejected, "a stackmember block with no seqload after it");
                pendingMembers.clear();
            }
            lineOrd++;
            float bk = 0, wt = 1; std::string kind;
            ls >> bk >> wt >> kind;
            std::string err;
            // WHICH file this line named, kept for the report: several of the
            // errors below are bare ("cannot read file"), and a list of bare
            // reasons cannot be acted on - which is half of what board row 126
            // was about. Set by each branch as it reads its path.
            std::string lineFile;
            const size_t docsBefore = app.images.size();   // "did this line open anything"
            int materializedIssuer = -1;  // ...and which unit rebuilds this line (#219)
            if (kind == "raw3" || kind == "raw2" || kind == "raw") {
                RawDialog d;
                int le = 1, col = 0;
                if (kind == "raw3") {
                    int ccx = 0, ccy = 0, ccw = 0, cch = 0;
                    ls >> d.dtype >> d.interp >> d.w >> d.h >> d.offset >> le >> d.cfaPattern >> col
                       >> ccx >> ccy >> ccw >> cch;
                    if (ccw > 0 && cch > 0 && (ccx != 0 || ccy != 0 || ccw != d.w || cch != d.h)) {
                        d.cropOn = true;
                        d.cropX = ccx; d.cropY = ccy; d.cropW = ccw; d.cropH = cch;
                    }
                } else if (kind == "raw2") {
                    ls >> d.dtype >> d.interp >> d.w >> d.h >> d.offset >> le >> d.cfaPattern >> col;
                } else {                     // legacy v1 line: combined format index + quad flag
                    int fmt = 0, quad = 0;
                    ls >> fmt >> d.w >> d.h >> d.offset >> le >> d.cfaPattern >> quad >> col;
                    if (fmt < 0 || fmt >= 12) { toast("session: bad raw format", true); continue; }
                    d.dtype = LEGACY_RAW_MAP[fmt][0];
                    d.interp = LEGACY_RAW_MAP[fmt][1];
                    if (quad && d.interp == RI_BAYER) d.interp = RI_QUAD;
                }
                d.littleEndian = le != 0;
                d.path = restOfLine(ls);
                lineFile = d.path;
                // A headerless frame that lived on a PEER. The line already
                // holds every field of the recipe - that is what raw3 IS - so
                // the restore has a declaration and never needs to ask; what it
                // needed was a door, and it was calling the LOCAL decoder on a
                // url (decodeRawFrame opens a file named "ssh://...", which
                // fails, so a saved remote raw doc could not come back).
                // 9 wrote this dispatch down and stage 4 shipped without it.
                // M2 holds either way: the session wins, no dialog, no binding.
                //
                // hasUrlScheme, NOT isPeerUrl (review #7): a local:// raw doc
                // is a url too - the peer that served it ran on this machine -
                // and decodeRawFrame cannot open a path spelled "local://..."
                // any more than one spelled "ssh://...", so that line came
                // back as "cannot open" for every session that held one.
                // openRemote's own #111 block decides which reader a local://
                // url belongs to; this door's job is only to stop handing a url
                // to the local decoder.
                if (hasUrlScheme(d.path)) {
                    const rp::RawWire rw = rawWireFrom(d);
                    if (openRemote(d.path, false, 0, NR_NATIVE, &rw)) {
                        // the crop the line recorded is re-applied to what came
                        // back, because the wire carries none (3.2) - and it is
                        // applied the way the npy3 branch below applies its own:
                        // cropInPlace REFUSES while the source is a decimated
                        // preview, and G10 (PR #177) is the record of what
                        // ignoring that `false` cost. Same situation, same
                        // answer, no second mechanism.
                        if (d.cropOn && cur() &&
                            !cropInPlace(*cur(), d.cropX, d.cropY, d.cropW, d.cropH)) {
                            parkRestoreWait(*cur(), d.cropX, d.cropY, d.cropW, d.cropH);
                            rep.note(LK_CropDeferred, cur()->name);
                        }
                    } else {
                        err = "cannot reopen " + d.path;
                    }
                } else {
                    err = loadRaw(d);
                }
                if (err.empty() && cur()) cur()->cfaColorize = col != 0;
            } else if (kind == "npy2" || kind == "npy3") {
                int cfa = 0, pat = 0, col = 0, ccx = 0, ccy = 0, ccw = 0, cch = 0;
                ls >> cfa >> pat >> col;
                if (kind == "npy3") ls >> ccx >> ccy >> ccw >> cch;
                std::string p = restOfLine(ls);
                lineFile = p;
                // an .npz member must go back through the zip reader; loadNpy
                // would fail the magic check and the array would silently vanish
                std::string lowp = p;
                std::transform(lowp.begin(), lowp.end(), lowp.begin(),
                               [](unsigned char c) { return (char)std::tolower(c); });
                bool isNpz = lowp.size() > 4 && lowp.compare(lowp.size() - 4, 4, ".npz") == 0;
                bool isRemote = hasUrlScheme(p);
                // A document a READER produced on the peer (#180 stage 4). Its
                // pixels are not in the file the line names - they are what a
                // reader made out of that file, over there - so the native
                // reconnect below would hand back the origin's own array under
                // this line's settings, or nothing at all when (as is usual for
                // a file worth a reader) the peer cannot read it either.
                //
                // The rule is #179 ruling C, which the link does not move
                // (design §2.2): the MEMO runs a reader, a session never does.
                // The memo is this machine's record of a choice this user made,
                // and it is keyed on the whole url - so it answers "which
                // reader" here exactly as it does for a local file. The hint on
                // the line answers nothing; it only lets the failure say a name.
                //
                // The additive materializedissuer decides which door produced
                // this line. That is stronger than MEMBER: Reader and NPZ both
                // use __pixels_N, and the same url may sit in a stale memo from
                // some other day. Marker-less legacy sessions retain the old
                // conservative rules (remote reserved member; local memo), but
                // an explicit NPZ issuer never grants that memo authority over
                // this document.
                const bool remoteReaderDoc = isRemote &&
                    (pendingMaterializedIssuer == remote::KeyedRef::FromReader ||
                     (pendingMaterializedIssuer < 0 &&
                      pendingMember.rfind("__pixels_", 0) == 0));
                const std::string remoteMemo = remoteReaderDoc ? readerFor(p)
                                                               : std::string();
                if (remoteReaderDoc && !remoteMemo.empty()) {
                    // ONE run rebuilds every doc that reader produced, and the
                    // session carries one line per doc - the local door's
                    // reasoning (a six-frame series would otherwise come back
                    // six times over). Asked of THIS line's group, not of every
                    // image sharing the url: see materializedSlot (#219 review). The
                    // RUN itself is the one stage 1 built: the peer answers a
                    // repeat out of its cache, so a restore does not re-execute
                    // the reader/harness.  The peer still runs its one
                    // provenance probe to verify the producing environment.
                    materializedIssuer = remote::KeyedRef::FromReader;
                    MaterializedRestoreRun* knownRun = nullptr;
                    const bool already = materializedSlot(
                        p, pendingMember, materializedIssuer, pendingMaterializedRun,
                        &knownRun) >= 0;
                    const bool reuseRun = already ||
                        (pendingMaterializedRun != 0 && knownRun != nullptr);
                    err = reuseRun ? std::string() : openRemoteWithReader(p, remoteMemo);
                    if (!reuseRun && err.empty())
                        materializedRuns.push_back(MaterializedRestoreRun{
                            p, materializedIssuer, pendingMaterializedRun,
                            docsBefore, app.images.size(), {}, {} });
                } else if (remoteReaderDoc) {
                    // No memo: NAME it and stop. Not a picker, not a request -
                    // the peer is not even asked, because "may this reader run"
                    // is decided here (the memo) before "may readers run there"
                    // (the peer's --serve-readers) is ever put to it. The two
                    // sentences are the local pair one layer out; they differ
                    // only in saying where the reader would have had to run.
                    err = "this document was made by an input adapter running on "
                          "the peer, and " + p + " cannot be reopened without it";
                    if (!pendingReaderHint.empty())
                        err += " - this session records it as " + pendingReaderHint +
                               ". A session names a reader but never runs one, here "
                               "or on the peer: open it with that reader again if "
                               "you trust it, and this session will find it";
                    else
                        err += " - and this machine has no record of which one (that "
                               "record is per-machine and bounded). Open it with the "
                               "reader again, and this session will find it";
                } else if (isRemote) {
                    // a remote image has no local file to decode: reconnect
                    // instead - carrying the §3.3 reading the line recorded,
                    // which since #124 is a thing a remote document can have.
                    // A restore that dropped it would silently hand back the
                    // peer's own reading of an array the user had said was
                    // being read wrong, which is the one outcome §3.3 exists to
                    // prevent ("以後その doc はその読み方で扱われる").
                    // ...and WHICH member, when the url names a container
                    // (issue #217). openRemote routes a .npz to the SCAN door,
                    // which takes the member name for the reason loadNpz does:
                    // a session records one line per doc and must not reopen
                    // the whole picker to restore one array.
                    // An explicit NPZ issuer is already a declared door.  Call
                    // it directly so local:// does not fall through openRemote
                    // to openPath and rebuild the unit once per saved line.
                    bool opened = false;
                    if (pendingMaterializedIssuer == remote::KeyedRef::FromNpz) {
                        materializedIssuer = remote::KeyedRef::FromNpz;
                        MaterializedRestoreRun* knownRun = nullptr;
                        const bool already = materializedSlot(
                            p, pendingMember, materializedIssuer, pendingMaterializedRun,
                            &knownRun) >= 0;
                        const bool reuseRun = already ||
                            (pendingMaterializedRun != 0 && knownRun != nullptr);
                        // A new occurrence of the same URL is a new group; only
                        // another line in THIS run may reuse its whole-unit open.
                        opened = reuseRun || openRemoteNpz(p, pendingMember, false);
                        if (!reuseRun && opened)
                            materializedRuns.push_back(MaterializedRestoreRun{
                                p, materializedIssuer, pendingMaterializedRun,
                                docsBefore, app.images.size(), {}, {} });
                    } else {
                        opened = openRemote(p, false, 0, pendingRead, nullptr, nullptr,
                                            pendingMember);
                    }
                    // A Viewer container is one unit.  Its second saved line
                    // legitimately adds no docs: openRemoteNpz reports success
                    // after finding the already-rebuilt member, and the common
                    // existing-doc branch below applies this line's state.
                    err = opened ? "" : "cannot reopen " + p;
                } else {
                    // §4.12: a file that was read by an adapter is read by that
                    // adapter again when the session comes back. Without this
                    // the restore reaches for a member (__pixels_1) that only
                    // exists in the container the reader produces, and a session
                    // that cannot reopen what it saved is not a session.
                    const std::string rspec = readerFor(p);
                    const bool localReaderDoc =
                        pendingMaterializedIssuer == remote::KeyedRef::FromReader ||
                        (pendingMaterializedIssuer < 0 && !rspec.empty());
                    if (localReaderDoc && !rspec.empty()) {
                        // ONE reader run rebuilds every doc that file produced,
                        // but the session carries one line per doc. Run it for
                        // the first line of a GROUP and let the rest recognise
                        // their own pixels as already present - otherwise a
                        // six-frame series comes back six times over. Per group,
                        // not per path: the same file opened twice in one
                        // session is two groups (#219 review, codex 補足2).
                        materializedIssuer = remote::KeyedRef::FromReader;
                        MaterializedRestoreRun* knownRun = nullptr;
                        const bool already = materializedSlot(
                            p, pendingMember, materializedIssuer, pendingMaterializedRun,
                            &knownRun) >= 0;
                        const bool reuseRun = already ||
                            (pendingMaterializedRun != 0 && knownRun != nullptr);
                        err = reuseRun ? std::string() : openWithReader(p, rspec);
                        if (!reuseRun && err.empty())
                            materializedRuns.push_back(MaterializedRestoreRun{
                                p, materializedIssuer, pendingMaterializedRun,
                                docsBefore, app.images.size(), {}, {} });
                    } else if (localReaderDoc) {
                        err = "this document was made by an input adapter, and " + p +
                              " cannot be reopened without it";
                        if (!pendingReaderHint.empty())
                            err += " - this session records it as " + pendingReaderHint +
                                   ". A session names a reader but never runs one: "
                                   "open it with that reader again if you trust it, "
                                   "and this session will find it";
                        else
                            err += " - and this machine has no record of which one "
                                   "(that record is per-machine and bounded). Open it "
                                   "with the reader again, and this session will find it";
                    } else if (isNpz &&
                               pendingMaterializedIssuer == remote::KeyedRef::FromNpz) {
                        materializedIssuer = remote::KeyedRef::FromNpz;
                        MaterializedRestoreRun* knownRun = nullptr;
                        const bool already = materializedSlot(
                            p, pendingMember, materializedIssuer, pendingMaterializedRun,
                            &knownRun) >= 0;
                        const bool reuseRun = already ||
                            (pendingMaterializedRun != 0 && knownRun != nullptr);
                        err = reuseRun ? std::string() :
                            loadNpz(p, pendingMember, pendingRead, std::string(),
                                    std::string(), false);
                        if (!reuseRun && err.empty())
                            materializedRuns.push_back(MaterializedRestoreRun{
                                p, materializedIssuer, pendingMaterializedRun,
                                docsBefore, app.images.size(), {}, {} });
                    } else if (isNpz)
                        err = loadNpz(p, pendingMember, pendingRead);
                    else if (imagefile::forPath(p))
                        // a session that saved a .png must reopen a .png:
                        // loadNpy would fail its magic check and the document
                        // would come back as "cannot open", not as pixels.
                        // pendingMember carries the NAMED part when the format
                        // has any (an .exr layer), for the same reason loadNpz
                        // takes it: a session that saved one layer of six must
                        // not reopen six.
                        err = loadImageFile(p, pendingMember);
                    else
                        err = loadNpy(p, pendingRead);
                }
                // Point at the doc this line is ABOUT. For an ordinary file
                // that is the one doc (or the head frame) the call just added,
                // which is where cur() already is. For a container - or a
                // reader's result - one call rebuilds every doc the file holds,
                // and a later line adds nothing at all (the already-here
                // dedupe), so cur() is whichever doc the rebuild finished with:
                // without this, EVERY line of a two-stack container wrote its
                // range, LUT, mosaic reading and crop onto that same doc, the
                // last line won, and every other stack came back at the
                // container's defaults. A line whose member the rebuild did not
                // produce is a real loss - reported, never applied blind.
                if (err.empty()) {
                    if (app.images.size() > docsBefore) {
                        // it opened something: the line's doc is among what IT
                        // added, never among the docs already here (a file may
                        // legitimately be opened twice in one session). For a
                        // reader line the same sentence is said by the RUN:
                        // its slot, claimed so no later line can take it twice.
                        int at = materializedIssuer >= 0
                            ? materializedSlotTake(p, pendingMember, materializedIssuer,
                                                   pendingMaterializedRun)
                            : sessionDocAt(p, pendingMember, docsBefore);
                        if (at >= 0) selectImage(at);
                        else if (!pendingMember.empty()) {
                            // The line NAMED a member and that member is not
                            // among what this door produced. "Leave cur() where
                            // the loader put it" was the old answer and it is
                            // not good enough: everything below applies to
                            // cur(), so the line's range, LUT, mosaic reading
                            // and crop land on SOME OTHER DOCUMENT, and nothing
                            // says so. It is the same loss the branch below
                            // already reports; the two doors differ only in
                            // whether the file happened to be open already.
                            //
                            // The way this happens in practice (verify-matrix
                            // G6): the file was read by an ADAPTER, whose
                            // members are named __pixels_N, and the record of
                            // which adapter lives in prefs.txt - a bounded LRU
                            // on THIS machine. Move the session to another
                            // machine, or open 64 other files first, and the
                            // .npz behind it opens natively instead: real
                            // arrays, no __pixels_N, no error. So the reason
                            // is named when the member says so, because "that
                            // member is missing" would send the reader looking
                            // inside a file that is not the problem.
                            const bool fromReader = isRemote
                                ? remoteReaderDoc
                                : pendingMaterializedIssuer == remote::KeyedRef::FromReader ||
                                  (pendingMaterializedIssuer < 0 &&
                                   pendingMember.rfind("__pixels_", 0) == 0);
                            err = "member " + pendingMember + " is not in what " +
                                  p + " rebuilt";
                            if (fromReader && !pendingReaderHint.empty())
                                // #179 ruling C: the session NAMES its reader,
                                // and the viewer never runs one on a document's
                                // say-so - the memo (the user's own recorded
                                // choice, on this machine) is the only thing
                                // that runs a reader unprompted. The name goes
                                // in the report, where it turns "some reader"
                                // into an instruction that can be followed.
                                err += " - it was read by an input adapter; this "
                                       "session records it as " + pendingReaderHint +
                                       ". A session names a reader but never runs "
                                       "one: open the file with that reader again "
                                       "if you trust it, and this session will "
                                       "find it";
                            else if (fromReader)
                                err += " - it was read by an input adapter, and this "
                                       "build has no record of which one (that record "
                                       "is per-machine and bounded). Open it with the "
                                       "reader again, and this session will find it";
                        }
                    } else {
                        // it opened NOTHING and did not fail: the already-here
                        // dedupe. Only a doc that is already open can be meant -
                        // and for a reader line, only one in ITS OWN run, which
                        // is the whole of #219's fix: searching from 0 sent the
                        // second group's lines onto the first group's documents.
                        int at = materializedIssuer >= 0
                            ? materializedSlotTake(p, pendingMember, materializedIssuer,
                                                   pendingMaterializedRun)
                            : sessionDocAt(p, pendingMember, 0);
                        if (at >= 0) selectImage(at);
                        else err = (pendingMember.empty() ? std::string("the pixels")
                                                          : "member " + pendingMember) +
                                   " named by this line is not in what " + p + " rebuilt";
                    }
                }
                if (err.empty()) {
                    cur()->cfa = std::clamp(cfa, 0, 2);
                    cur()->cfaPattern = pat & 3;
                    cur()->cfaColorize = col != 0;
                    if (ccw > 0 && cch > 0 && (ccx != 0 || ccy != 0 || ccw != cur()->w || cch != cur()->h))
                        // The return value MATTERS. cropInPlace refuses while
                        // the source is the decimated preview - the
                        // full-resolution landing replaces data/w/h wholesale
                        // and knows nothing of crop bookkeeping - and a remote
                        // image over 1600 px IS that preview at this moment.
                        // Ignoring the `false` meant the saved crop disappeared
                        // with no message, on exactly the large images where a
                        // crop is worth saving (verify-matrix G10).
                        if (!cropInPlace(*cur(), ccx, ccy, ccw, cch)) {
                            parkRestoreWait(*cur(), ccx, ccy, ccw, cch);
                            rep.note(LK_CropDeferred, cur()->name);
                        }
                }
            } else {                          // legacy "npy"
                std::string p = restOfLine(ls);
                lineFile = p;
                err = loadNpy(p);
            }
            pendingMember.clear();
            pendingReaderHint.clear();    // same rule: one image line, one hint
            pendingMaterializedIssuer = -1; // one image line, one materialised issuer
            pendingMaterializedRun = 0;      // one image line, one materialisation occurrence
            pendingRead = NR_NATIVE;      // must not leak onto the next image
            if (!err.empty()) {
                // The file first, unless the reason already names it: "cannot
                // read file" on its own does not tell anybody WHICH file, and
                // the report quotes these strings verbatim.
                failures.push_back(
                    !lineFile.empty() && err.find(lineFile) == std::string::npos
                        ? lineFile + ": " + err
                        : err);
                lastImageOk = false;
                pendingLut = -1;          // must not leak onto the next image
                continue;
            }
            lastImageOk = true;
            cur()->black = bk; cur()->white = wt; cur()->texDirty = true;
            cur()->displayLut = pendingLut; pendingLut = -1;
            // ONE line per stack, and the line was written from the frame the
            // stack was left on (isSavedLine) - so for a stack the FILE carries
            // (an .npy frame axis, an .npz member, a container node) everything
            // above has just landed on frame 0, which is where the rebuild
            // leaves cur(). `seqframe` then selects the representative frame,
            // which is still holding its decode-time defaults: the user comes
            // back to the wrong range, the wrong LUT and the wrong mosaic
            // reading, with the saved ones sitting invisibly on a frame nobody
            // is looking at.
            //
            // Give the line to the whole stack, which is what the OTHER half of
            // the format already does: pumpSequence copies exactly these fields
            // from a folder stack's head onto every sibling as it lands. The
            // format cannot express a per-frame range (it writes one line), so
            // making both halves agree is the only reading of it that survives
            // a round trip.
            if (cur()->seqId != 0) {
                const ImageDoc* ref = cur();
                for (int idx : framesOfSeq(ref->seqId)) {
                    ImageDoc* d = app.images[idx].get();
                    if (d == ref) continue;
                    d->black = ref->black; d->white = ref->white;
                    d->displayLut = ref->displayLut;
                    d->cfa = ref->cfa; d->cfaPattern = ref->cfaPattern;
                    d->cfaColorize = ref->cfaColorize;
                    d->texDirty = true;
                }
            }
            if (lineOrd == wantCurrent) capturing = true;
        }
    }
    settleCurrent();                      // last image line in the file
    if (resolvedCurrent >= 0) current = resolvedCurrent;
    if (current >= 0 && current < (int)app.images.size()) app.current = current;
    if (haveView && !app.images.empty()) {
        app.view.zoom = std::clamp(zoom, 1.0f / 512, 256.0f);
        app.view.center = center;
        app.fitRequested = false;      // restored view wins over fit-on-load
    }
    // label counters must continue past the restored names, or the next ROI
    // collides and the analysis grid gets two identical column headers
    for (const auto& a : app.anns) {
        int n = atoi(a.label.c_str() + (a.type == 0 ? std::min<size_t>(4, a.label.size())
                                                    : std::min<size_t>(1, a.label.size())));
        if (a.type == 0) app.roiSeq = std::max(app.roiSeq, n);
        else app.poiSeq = std::max(app.poiSeq, n);
    }
    if (selAnnIndex >= 0 && selAnnIndex < (int)app.anns.size())
        app.selectedAnn = app.anns[selAnnIndex].id;
    else
        app.selectedAnn = 0;
    // The two lists the parser kept, into the ONE typed report - with the
    // reasons as the names, because "2 image(s) could not be restored" that does
    // not say which two is the report row 126 was opened about.
    for (const std::string& fl : failures) rep.note(LK_ImageNotRestored, fl);
    for (const std::string& sf : stackFailures) rep.note(LK_StackNotRebuilt, sf);
    rep.docs = (int)app.images.size();
    if (reportOut) *reportOut = rep;
    // ONE toast for the whole load and not one per kind - and it CONTAINS both
    // the kind phrase and the names, in one Messages entry: that is how
    // selftest.browse reads "came back as a single frame" together with the
    // file's own name, and it is the same thing a person needs in one place.
    const std::string det = rep.detail("not restored as saved");
    if (!det.empty()) {
        toast("session loaded: " + baseName(path) + " - " +
              std::to_string(rep.docs) + " doc(s) - " + det, true);
        fprintf(stderr, "session: %s\n", det.c_str());
    }
    g_sessionRestoring = false;        // deferred refs resolve at the drain gate
    if (gammaFromSession) settingsOriginSessionPath("appearance.displayGamma");
    if (gridFromSession)  settingsOriginSessionPath("appearance.pixelGrid");
    // ...and the per-frame watcher that turns a CHANGED setting into "this
    // machine chose it" is told that these two moved because a DOCUMENT was
    // opened, not because a hand touched a control. Without this line, loading a
    // session with a gamma in it would be indistinguishable from turning the
    // gamma knob, and the session's value would be written into prefs.txt one
    // frame later - the leak this phase closes, re-opened from the other side.
    settingsResyncGuiSnapshot();
    markAllTexDirty();                 // gamma may have changed
    return {};
}

// When an autosave was written, in the words the toast and the menu row use:
// local time to the minute. C++17 has no file_clock -> system_clock conversion,
// so the difference is anchored against "now" on both clocks (serve.cpp's
// unixMtime does the same), exact to well under the minute shown.
static std::string autosaveWhen(const std::string& path) {
    std::error_code ec;
    const auto ft = std::filesystem::last_write_time(pathFromUtf8(path), ec);
    if (ec) return "?";
    const auto sys = std::chrono::system_clock::now() +
                     std::chrono::duration_cast<std::chrono::system_clock::duration>(
                         ft - std::filesystem::file_time_type::clock::now());
    const time_t tt = std::chrono::system_clock::to_time_t(sys);
    struct tm tmv {};
#if defined(_WIN32)
    localtime_s(&tmv, &tt);
#else
    localtime_r(&tt, &tmv);
#endif
    char b[32];
    strftime(b, sizeof b, "%Y-%m-%d %H:%M", &tmv);
    return b;
}

// ---- a start opens the last session (#319) ---------------------------------
// A start with nothing named on its command line comes back where the last one
// left off: the autosave recoveryOfferIn picks - the newest one no LIVE window
// owns, so a second window never takes the first one's. Decided by a pure
// function of what main() knows right after parseCli, so every case is asserted
// (--startup-selftest) without a window; startupRestoreApply is the half that
// reads the file.
enum StartupRestoreWhy {
    SR_Open = 0,        // open `path`
    SR_Scripted,        // a selftest / --*-selftest / --bench / --no-window
    SR_NoSession,       // --no-session: start empty, the autosave is kept
    SR_CommandLine,     // the command line named something to open
    SR_NoAutosave,      // none, or every one is held by a live window
    SR_EmptyAutosave,   // 0 bytes
    SR_Broken,          // loadSession refused it - the APPLY's verdict, not the decision's
};
static const char* startupRestoreWhyName(StartupRestoreWhy w) {
    switch (w) {
    case SR_Open:          return "open";
    case SR_Scripted:      return "scripted run";
    case SR_NoSession:     return "--no-session";
    case SR_CommandLine:   return "command line names something to open";
    case SR_NoAutosave:    return "no autosave";
    case SR_EmptyAutosave: return "empty autosave";
    case SR_Broken:        return "broken autosave";
    }
    return "?";
}
struct StartupRestoreIn {
    bool scripted = false;     // main()'s scriptedRun
    bool noSession = false;    // --no-session (parseCli: g_cliNoSession)
    bool cliOpens = false;     // parseCli: g_cliNamesOpen
    std::string offer;         // recoveryOfferIn's answer ("" = none)
    uintmax_t offerBytes = 0;
};
struct StartupRestore {
    StartupRestoreWhy why = SR_NoAutosave;
    std::string path;          // set only when why == SR_Open
};
// In this order because the first true reason is the one a reader is owed: a
// scripted run never looks at the user's state at all, and an explicit flag
// outranks the inference "a file was named, so that is what this start is for".
static StartupRestore startupRestoreDecide(const StartupRestoreIn& in) {
    StartupRestore d;
    if (in.scripted)            d.why = SR_Scripted;
    else if (in.noSession)      d.why = SR_NoSession;
    else if (in.cliOpens)       d.why = SR_CommandLine;
    else if (in.offer.empty())  d.why = SR_NoAutosave;
    else if (in.offerBytes == 0) d.why = SR_EmptyAutosave;
    else { d.why = SR_Open; d.path = in.offer; }
    return d;
}
// What this start decided, kept for the selftest (which asserts on its own run)
// and for nobody else.
static StartupRestore g_startupRestore;
// Open what the decision named. A file that is not a session, or cannot be
// read, closes nothing (nothing is open yet) and is ONE line in Messages - the
// start is not the moment for an error toast over an empty window, and the file
// is left where it is for the user to look at. A lossy load has already put its
// own sentence on screen (what did not come back, by name); that one outranks
// this one, so this goes to Messages beside it, as openPath's session door does.
static void startupRestoreApply(StartupRestore& d) {
    if (d.why != SR_Open) return;
    const std::string when = autosaveWhen(d.path);
    SessionReport rep;
    const std::string err = loadSession(d.path, &rep);
    if (!err.empty()) {
        d.why = SR_Broken;
        logMsg("last session not restored: " + baseName(d.path) + ": " + err +
               " - started empty", true);
        return;
    }
    const std::string msg = "restored last session (autosave, " + when +
                            ") - start with --no-session to skip";
    if (rep.lost() > 0) logMsg(msg);
    else toast(msg);
}

// File > Recent Sessions' head row (#319): the autosave the start would open,
// for the times it did not - started with --no-session, or replaced since by
// something else. A row of its own, above a separator, and never one of
// sessionRecents (that list stays the sessions the user NAMED). label is empty
// when there is nothing to offer.
struct LastAutosaveRow { std::string label, path; };
static LastAutosaveRow lastAutosaveRow(const std::string& dir, unsigned long selfPid) {
    LastAutosaveRow r;
    r.path = recoveryOfferIn(dir, selfPid, nullptr);
    if (!r.path.empty()) r.label = "Last autosave (" + autosaveWhen(r.path) + ")";
    return r;
}
