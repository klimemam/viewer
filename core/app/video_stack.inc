// core/main.cpp から #include される断片。単独ではコンパイルしない。担当: ローダ
// ---- a VIDEO FILE as one stack (issue #335) ---------------------------------
//
// The decoding is core/videoread.cpp's (ffprobe + ffmpeg on PATH, external
// processes, never linked). What lives here is the part that knows about App:
//
//   * THE STACK HAS N FRAME DOCUMENTS AND FEW PIXELS. Every frame of the file
//     is a document from the moment the file opens - so the Files row says N,
//     the scrub bar spans N, a step is a step through the same framesOfSeq
//     every other stack uses, and #334's playback drives it with no special
//     case. Only the frames near the one on screen HOLD pixels. A frame that
//     does not has its shape and an empty buffer, which is the state every
//     whole-stack consumer already skips (the "previews lie" guards: Temporal,
//     Projection, the stack fold, set analysis, the plugins), and the one the
//     renderers now draw as canvas grey rather than read past.
//
//   * videoEnsure() IS THE ONLY WAY PIXELS ARRIVE. selectImage asks it for the
//     frame stepped onto, the frame loop asks it for every side on screen
//     (A, the followed B, the slots), and the montage asks it for each frame
//     it lays out. The decoder hands over every frame it decodes on the way -
//     a forward skip's intermediate frames, a backward step's chunk - and the
//     ones that are not resident yet land too, so a step back after a chunk
//     costs no process at all.
//
//   * EVICTION IS BY USE, PER STACK. The residency list is ordered by use,
//     touchTex's rule for the same reason: the frame that was needed last is
//     the one most likely to be needed next. The frame on screen and every
//     pinned compare seat are never evicted.
//
//   * WHAT IT IS SAYS ITSELF. FrameSource::provenance carries the one sentence
//     (videoread::provenanceFor), and the surfaces below - the Files row, the
//     status bar, the Inspector, the statistics panels' banner, the histogram
//     axis and the TSV exports - all print THAT string, so there is one
//     spelling of "these values are not DN".

// The frames of each video stack that hold pixels, least recently used first.
// Keyed by seqId; uids, never pointers (app.images reallocates).
static std::unordered_map<int, std::vector<uint64_t>> g_videoResident;
static const std::string& docProvenance(const ImageDoc* d);   // fwd (below)
// What --vread-selftest reads: how many frames videoEnsure decoded in total.
static long long g_videoDecodedFrames = 0;

// How many frames of one video stack may hold pixels. A share of the memory
// budget, bounded both ways: a 64x48 clip keeps its 96 neighbours, a 1080p RGB
// clip (25 MB a frame as float) keeps ~40 on a 16 GB machine and never fewer
// than 8 - the backward chunk needs room to land in.
// --vread-selftest's lever on the bound below: 0 = the bound as computed.
static size_t g_videoKeepOverride = 0;
static size_t videoKeepFrames(const videoread::Info& I) {
    if (g_videoKeepOverride) return g_videoKeepOverride;
    const size_t perFrame = std::max<size_t>(1, (size_t)I.w * I.h * I.ch * sizeof(float));
    const size_t share = std::min<size_t>((size_t)1 << 30, seqMemBudget() / 8);
    return std::clamp<size_t>(share / perFrame, 8, 96);
}
// How many frames a step BACKWARDS decodes in one go: half of what may stay,
// so the chunk and the frames ahead of it both survive the eviction after it.
static int videoBackChunk(const videoread::Info& I) {
    return (int)std::clamp<size_t>(videoKeepFrames(I) / 2, 1, 32);
}

// Are ffmpeg and ffprobe there? Asked by Browse for every row it draws, so it
// is remembered - for as long as PATH reads the same and at most two seconds,
// so a user who installs ffmpeg with the viewer open is answered correctly.
static double g_videoToolsAskedAt = -1e9;
static void videoToolsForget() { g_videoToolsAskedAt = -1e9; }   // a selftest moved the tools
static bool videoToolsHere() {
    static std::string lastPath;
    double& lastAt = g_videoToolsAskedAt;
    static bool last = false;
    const char* pe = getenv("PATH");
    const std::string p = pe ? pe : "";
    const double now = nowSec();
    if (p != lastPath || now - lastAt > 2.0) {
        last = videoread::toolsPresent();
        lastPath = p;
        lastAt = now;
    }
    return last;
}

// The tools ABSENT for as long as one of these lives, whatever PATH holds:
// the tests that assert the refusal must assert it on a runner that has
// ffmpeg installed too (.github/workflows/build.yml installs it).
struct VideoToolsAbsentForTest {
    VideoToolsAbsentForTest() { videoread::setProgramsForTest({ "" }, { "" }); videoToolsForget(); }
    ~VideoToolsAbsentForTest() { videoread::setProgramsForTest({}, {}); videoToolsForget(); }
};

// The sentence a local open of a video says when it cannot happen here:
// the measured reason, the ffmpeg way in, the honest way to measure.
static std::string videoLocalRefusal(const std::string& path) {
    return imagefile::videoRefusal(path, imagefile::VideoDoor::NoTools);
}

static std::string fmtFps(double f) {
    char b[32];
    snprintf(b, sizeof b, "%.6g fps", f);
    return b;
}

// The file a document's pixels came from, for an export's `path:` cell: the
// source's own path, or - for a frame of a video file, whose source carries
// none on purpose (videoOpenLand) - the video's.
static std::string docFileCited(const ImageDoc* d) {
    if (!d) return {};
    if (!d->src->path.empty()) return d->src->path;
    if (d->seqId != 0)
        if (const App::SeqInfo* si = seqInfo(d->seqId))
            if (si->video) return si->videoPath + " frame " + std::to_string(d->seqIndex + 1);
    return {};
}

// What an export writes about a side whose values are not DN: the NOTE line,
// in the register of the (stale) and reload notes beside it. "" for DN.
static std::string exportProvenanceNote(const std::string& letter, const ImageDoc* d) {
    const std::string& pv = docProvenance(d);
    if (pv.empty()) return {};
    return "NOTE: side " + letter + ": " + pv + " - every value from this side below is a "
           "decoded picture of the scene, not the sensor's numbers";
}

// The one string, or "" for values that are DN.
static const std::string& docProvenance(const ImageDoc* d) {
    static const std::string none;
    return d && d->src ? d->src->provenance : none;
}

static App::SeqInfo* videoSeqOf(const ImageDoc* d) {
    if (!d || d->seqId == 0) return nullptr;
    App::SeqInfo* si = seqInfo(d->seqId);
    return si && si->video ? si : nullptr;
}

static bool isVideoFrame(const ImageDoc* d) { return videoSeqOf(d) != nullptr; }

static void videoTouch(int seqId, uint64_t uid) {
    std::vector<uint64_t>& L = g_videoResident[seqId];
    auto it = std::find(L.begin(), L.end(), uid);
    if (it != L.end()) L.erase(it);
    L.push_back(uid);
}

// Give a frame its pixels back to nothing. projFrameFence first: a Projection
// frame-statistics worker may be reading this very buffer (issue #283).
static void videoDrop(ImageDoc* d) {
    projFrameFence(d->src.get());
    std::vector<float>().swap(d->src->data);
}

static void videoEvict(int seqId, size_t keep) {
    std::vector<uint64_t>& L = g_videoResident[seqId];
    if (L.size() <= keep) return;
    std::unordered_set<uint64_t> pinned;
    if (const ImageDoc* c = cur()) pinned.insert(c->uid);
    if (app.compareBUid) pinned.insert(app.compareBUid);
    for (uint64_t u : app.cmpExtra) pinned.insert(u);
    std::unordered_map<uint64_t, ImageDoc*> byUid;
    for (const auto& q : app.images) if (q->seqId == seqId) byUid[q->uid] = q.get();
    for (size_t i = 0; i < L.size() && L.size() > keep;) {
        if (pinned.count(L[i])) { i++; continue; }
        auto it = byUid.find(L[i]);
        if (it != byUid.end()) videoDrop(it->second);
        L.erase(L.begin() + (long)i);
    }
}

// Pixels into a frame document: measured, marked changed, put on the list.
static void videoLand(int seqId, ImageDoc* d, std::vector<float>&& px) {
    d->src->data = std::move(px);
    computeMinMax(*d);
    d->src->rev++;
    d->dataRev++;
    d->texDirty = true;
    d->src->remoteErr.clear();
    videoTouch(seqId, d->uid);
    g_videoDecodedFrames++;
}

// THE way a video frame gets pixels. true when `d` holds pixels afterwards (or
// is not a video frame at all, which needs nothing). A frame the decoder
// cannot produce is given NaN - "no value", which every statistic here already
// excludes and the hover prints as nan - so nothing downstream ever reads an
// empty buffer it was told had a shape; the reason is on the frame
// (src->remoteErr) and the stack is trimmed to what decodes by
// pumpVideoStacks, between frames.
static bool videoEnsureKeep(ImageDoc* d, bool evict) {
    App::SeqInfo* si = videoSeqOf(d);
    if (!si) return true;
    const int seq = d->seqId;
    if (!d->px().empty()) { videoTouch(seq, d->uid); return true; }
    std::shared_ptr<videoread::Decoder> dec = si->video;     // si dies on any reseat
    const videoread::Info& I = dec->info();
    std::unordered_map<int, ImageDoc*> byIndex;
    for (const auto& q : app.images) if (q->seqId == seq) byIndex[q->seqIndex] = q.get();
    std::string err;
    const bool ok = dec->fetch(d->seqIndex, videoBackChunk(I),
        [&](int idx, std::vector<float>&& px) {
            auto it = byIndex.find(idx);
            if (it == byIndex.end() || !it->second->px().empty()) return;
            videoLand(seq, it->second, std::move(px));
        }, err);
    if (!ok || d->px().empty()) {
        d->src->data.assign((size_t)d->w * d->h * d->ch, std::numeric_limits<float>::quiet_NaN());
        computeMinMax(*d);
        d->dataRev++;
        d->texDirty = true;
        d->src->remoteErr = err.empty() ? "the decoder produced no picture" : err;
        videoTouch(seq, d->uid);
        static std::string lastSaid;
        const std::string say = baseName(si->videoPath) + ": frame " +
                                std::to_string(d->seqIndex + 1) + ": " + d->src->remoteErr;
        if (say != lastSaid) { toast(say, true); lastSaid = say; }
    }
    if (evict) videoEvict(seq, videoKeepFrames(I));
    return ok;
}
static bool videoEnsure(ImageDoc* d) { return videoEnsureKeep(d, true); }

// Once per UI frame, before anything draws: every side on screen holds its
// pixels, and a stack whose stream turned out SHORTER than its packet count is
// trimmed to the frames that decode - with the expected count kept, so the
// Files row says n/N and every frame's note carries "n of N" (the canon's
// rule for a partial stack, docs/terminology.md).
static void pumpVideoStacks() {
    std::vector<int> trim;
    for (const App::SeqInfo& s : app.seqs)
        if (s.video && s.video->truncated() && s.expectedFrames == 0) trim.push_back(s.id);
    for (int seq : trim) {
        App::SeqInfo* si = seqInfo(seq);
        if (!si) continue;
        const int keep = si->video->readable();
        const std::string why = si->video->truncationText();
        si->expectedFrames = si->video->info().frames;
        std::vector<int> drop;
        const std::vector<int> fr = framesOfSeq(seq);
        for (int idx : fr) {
            ImageDoc* d = app.images[idx].get();
            if (d->seqIndex >= keep) drop.push_back(idx);
            else d->note += " " + why + ".";
        }
        if (keep > 0 && !drop.empty()) {
            closeImages(drop);
            toast(baseName(seqInfo(seq) ? seqInfo(seq)->videoPath : std::string()) + ": " + why, true);
        }
    }
    for (auto it = g_videoResident.begin(); it != g_videoResident.end();)
        it = seqInfo(it->first) ? std::next(it) : g_videoResident.erase(it);
    if (app.seqs.empty()) return;
    bool any = false;
    for (const App::SeqInfo& s : app.seqs) if (s.video) { any = true; break; }
    if (!any) return;
    videoEnsure(cur());
    if (app.compareMode != App::CmpOff) {
        videoEnsure(resolveB());
        for (const ResolvedSlot& rs : resolveSlots()) videoEnsure(rs.doc);
    }
}

// ---- opening one --------------------------------------------------------------
// The worker's half (OpenJob, off the UI thread): ffprobe, and frame 0, so the
// landing starts no process. Pure: it touches no App state.
static std::string videoOpenPrepare(const std::string& path, OpenPre& pre,
                                    const std::atomic<bool>* cancel) {
    videoread::Info I;
    std::string err;
    if (!videoread::probe(path, I, err, cancel)) return err;
    auto dec = std::make_shared<videoread::Decoder>(I);
    std::vector<float> f0;
    if (!dec->fetch(0, 1, [&](int idx, std::vector<float>&& px) { if (idx == 0) f0 = std::move(px); },
                    err))
        return "frame 1 could not be decoded: " + err;
    pre.video = dec;
    pre.videoFrame0 = std::move(f0);
    return {};
}

// The landing: N frame documents, frame 0 with its pixels, one stack.
static std::string videoOpenLand(const std::string& path, OpenPre* pre) {
    OpenPre own;
    if (!pre || !pre->video) {
        std::string err = videoOpenPrepare(path, own, nullptr);
        if (!err.empty()) return err;
        pre = &own;
    }
    std::shared_ptr<videoread::Decoder> dec = pre->video;
    const videoread::Info& I = dec->info();
    const std::string label = baseName(path);
    int batch = app.loadBatchId;
    if (!batch) {
        size_t sl = path.find_last_of("/\\");
        std::string dir = sl == std::string::npos ? std::string() : path.substr(0, sl);
        size_t s2 = dir.find_last_of("/\\");
        std::string leaf = s2 == std::string::npos ? dir : dir.substr(s2 + 1);
        batch = batchReuse(leaf.empty() ? "opened" : leaf, dir);
    }
    auto makeFrame = [&](int k) {
        auto d = std::make_unique<ImageDoc>();
        d->name = label;
        FrameSource& S = *d->src;
        // NO path on the source, deliberately. A path is what the reload
        // walk, Watch, the source registry and the session re-read pixels
        // through, and none of them can re-read a decoded frame: those doors
        // would refuse the .mp4 by name, or worse, share one frame's pixels
        // across two. The file is on the stack (SeqInfo::videoPath) and in the
        // note; the frame number is fileFrame.
        S.fileFrame = k;
        S.w = I.w; S.h = I.h; S.ch = I.ch;
        S.dtype = I.dtype;
        S.provenance = I.provenance;
        d->note = I.note;
        d->batchId = batch;
        d->syncMirrors();
        return d;
    };
    if (I.frames == 1) {
        auto d = makeFrame(0);
        d->src->data = std::move(pre->videoFrame0);
        addImage(std::move(d));
        return {};
    }
    App::SeqInfo info;
    info.id = app.nextSeqId++;
    info.name = label + "  (" + std::to_string(I.frames) + " frames)";
    info.video = dec;
    info.videoPath = path;
    info.sourceFps = I.fps;          // playback / export default (#334, #336)
    // The time axis (#314's NamedAxis): each frame's presentation time, from
    // the first frame. Temporal can plot against it, and a VFR file's uneven
    // clock is the file's own.
    App::NamedAxis ax;
    ax.name = "time";
    ax.unit = "s";
    ax.vals = I.t;
    info.putAxis(ax);
    app.seqs.push_back(info);
    auto head = makeFrame(0);
    head->src->data = std::move(pre->videoFrame0);
    head->seqId = info.id;
    head->seqIndex = 0;
    const int firstIdx = (int)app.images.size();
    addImage(std::move(head));
    const ImageDoc* ref = app.images[firstIdx].get();
    const float bk = ref->black, wt = ref->white;
    for (int k = 1; k < I.frames; k++) {
        auto doc = makeFrame(k);
        doc->seqId = info.id;
        doc->seqIndex = k;
        doc->black = bk; doc->white = wt;               // frames stay comparable
        doc->vmin = ref->vmin; doc->vmax = ref->vmax;   // until measured: frame 1's
        doc->uid = app.nextUid++;
        doc->texDirty = true;
        app.images.push_back(std::move(doc));
    }
    app.imagesRev++;
    if (App::SeqInfo* si = seqInfo(info.id)) si->lastImageIdx = firstIdx;
    g_videoResident[info.id] = { app.images[firstIdx]->uid };
    fprintf(stderr, "video stack: %s - %d frames (%dx%d %dch %s, %s, %s)%s\n", label.c_str(),
            I.frames, I.w, I.h, I.ch, I.codec.c_str(), I.pixFmt.c_str(),
            I.lossless ? "lossless: values as stored" : "decoded video",
            I.provenance.empty() ? "" : (" - " + I.provenance).c_str());
    return {};
}
