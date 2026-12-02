// core/main.cpp から #include される断片。単独ではコンパイルしない。担当: ローダ
// ---- --vread-selftest: a video FILE opened as one stack (issue #335) ----------
//
// Two halves, and the first one runs on every runner whatever is installed:
//
//   THE STAND-IN (always)   `<this binary> --fake-ffprobe / --fake-ffmpeg`
//       (videoread::runFake) is an ffprobe and an ffmpeg that understand
//       exactly the arguments core/videoread.cpp sends, over a text-headed
//       "video" whose frame k carries k in its first sample, packets in B-frame
//       decode order with one discarded packet ahead, and a GOP of 10 - and it
//       honours -noaccurate_seek by landing on the keyframe BEFORE the target,
//       which is what a keyframe-rounded seek does. So every claim about WHICH
//       frame arrives (forward from the pipe, a jump, steps back, a truncated
//       stream) is asserted here, on all three OSes, with no codec at all.
//   THE REAL TOOLS (where ffmpeg AND ffprobe are on PATH)   an H.264 mp4 and
//       an FFV1 mkv are MADE by that ffmpeg (30 frames, the frame number burnt
//       into the pixels), then opened through the same door. CI installs
//       ffmpeg on the three runners (.github/workflows/build.yml); a machine
//       without it says so on stderr and runs the first half only.
//
// Plus the refusal with the tools ABSENT, forced (VideoToolsAbsentForTest),
// so it is asserted on runners that do have ffmpeg too.
//
// NOGL: every assertion is a pixel value, a count or a string the panels draw.
static int vreadSelftest() {
    bool ok = true;
    auto check = [&](bool cond, const char* what) {
        fprintf(stderr, "vreadselftest: %-66s %s\n", what, cond ? "PASS" : "FAIL");
        if (!cond) ok = false;
    };
    auto has = [](const std::string& s, const char* sub) { return s.find(sub) != std::string::npos; };
    const std::string dir = selftestScratch("viewer_vread");
    const std::string fakeExe = app.exePath;

    // The stack the last open made, and frame k of it.
    auto stackOf = [&](const std::string& file) -> int {
        for (const App::SeqInfo& s : app.seqs) if (s.video && s.videoPath == file) return s.id;
        return 0;
    };
    auto selectFrame = [&](int seq, int k) -> ImageDoc* {
        for (int i = 0; i < (int)app.images.size(); i++)
            if (app.images[i]->seqId == seq && app.images[i]->seqIndex == k) {
                selectImage(i);
                pumpVideoStacks();
                return cur();
            }
        return nullptr;
    };
    auto resident = [&](int seq) {
        int n = 0;
        for (const auto& q : app.images) if (q->seqId == seq && !q->px().empty()) n++;
        return n;
    };
    auto spawnsOf = [&](int seq) {
        const App::SeqInfo* si = seqInfo(seq);
        return si && si->video ? si->video->spawns() : -1;
    };

    const std::string PROV = "decoded video (h264, yuv420p) — display-referred, not DN";

    // =================================================================== fake
    videoread::setProgramsForTest({ fakeExe, "--fake-ffmpeg" }, { fakeExe, "--fake-ffprobe" });
    videoToolsForget();
    {
        // ---- R1: what ffprobe said ------------------------------------------
        const std::string mp4 = dir + "/clip.mp4";
        std::string err;
        check(videoread::writeFakeVideo(mp4, 16, 12, 60, 30, 1, 10, "h264", "yuv420p", 0, err),
              "R0 the stand-in video is written");
        videoread::Info I;
        const bool pr = videoread::probe(mp4, I, err);
        fprintf(stderr, "vreadselftest: R1 probe ok=%d frames=%d fps=%.6g codec=%s pix=%s out=%s "
                        "lossless=%d prov=\"%s\" err=\"%s\"\n",
                (int)pr, I.frames, I.fps, I.codec.c_str(), I.pixFmt.c_str(), I.outPixFmt.c_str(),
                (int)I.lossless, I.provenance.c_str(), err.c_str());
        bool tOk = I.t.size() == 60;
        for (size_t k = 0; tOk && k < I.t.size(); k++) tOk = std::fabs(I.t[k] - k / 30.0) < 1e-6;
        check(pr && I.frames == 60, "R1 60 frames: the discarded packet is not counted");
        check(I.fps == 30.0 && tOk,
              "R1 30 fps, and the time axis is each frame's pts in PRESENTATION order");
        check(!I.lossless && I.ch == 3 && I.outPixFmt == "rgb24" && I.provenance == PROV,
              "R1 H.264 is decoded video: RGB, and the provenance sentence exactly");

        // ---- R2: one stack, N documents, few pixels ---------------------------
        closeAll();
        openPath(mp4);
        const int seq = stackOf(mp4);
        const App::SeqInfo* si = seqInfo(seq);
        check(seq != 0 && framesOfSeq(seq).size() == 60,
              "R2 the file opens as ONE stack of 60 frame documents");
        const App::NamedAxis* tax = si ? si->axis("time") : nullptr;
        check(si && si->sourceFps == 30.0 && stackPlayFps(si) == 30.0 && tax && tax->unit == "s" && tax->vals.size() == 60 &&
              std::fabs(tax->vals[59] - 59.0 / 30.0) < 1e-6,
              "R2 the stack carries fps and the `time (s)` axis (#314 NamedAxis)");
        check(cur() && cur()->seqId == seq && cur()->seqIndex == 0 && cur()->px().size() == 16 * 12 * 3 &&
              cur()->px()[0] == 0.0f, "R2 frame 1 is on screen with its pixels (sample 0 = 0)");
        check(resident(seq) == 1, "R2 ...and it is the ONLY frame holding pixels");
        const int sp0 = spawnsOf(seq);

        // ---- R3: forward steps read the open pipe ----------------------------
        bool fwd = true;
        for (int k = 1; k <= 5; k++) {
            gotoFrame(+1);
            pumpVideoStacks();
            if (!cur() || cur()->seqIndex != k || cur()->px().empty() || cur()->px()[0] != (float)k) fwd = false;
        }
        fprintf(stderr, "vreadselftest: R3 spawns %d -> %d\n", sp0, spawnsOf(seq));
        check(fwd, "R3 five forward steps land frames 2..6, each its own number");
        check(spawnsOf(seq) == sp0, "R3 ...without starting another ffmpeg (one long-lived pipe)");

        // ---- R4: a jump is an ACCURATE seek ----------------------------------
        ImageDoc* j = selectFrame(seq, 37);
        const float got17 = j && !j->px().empty() ? j->px()[0] : -1.0f;
        fprintf(stderr, "vreadselftest: R4 jump to frame 38 -> sample 0 = %g (spawns %d)\n",
                (double)got17, spawnsOf(seq));
        check(got17 == 37.0f, "R4 a jump to frame 38 lands frame 38, not its keyframe (31)");
        check(spawnsOf(seq) == sp0 + 1, "R4 ...through ONE new ffmpeg seeking to it");
        bool argsSeek = false;
        if (const App::SeqInfo* s2 = seqInfo(seq))
            for (size_t a = 0; a + 1 < s2->video->lastArgv().size(); a++)
                if (s2->video->lastArgv()[a] == "-ss" && s2->video->lastArgv()[a + 2] == "-i") argsSeek = true;
        check(argsSeek, "R4 ...whose -ss comes BEFORE -i (input seek, decoded up to the frame)");

        // ---- R5: steps back come from a chunk ---------------------------------
        const int spJ = spawnsOf(seq);
        bool back = true;
        for (int k = 36; k >= 31; k--) {
            gotoFrame(-1);
            pumpVideoStacks();
            if (!cur() || cur()->seqIndex != k || cur()->px().empty() || cur()->px()[0] != (float)k) back = false;
        }
        fprintf(stderr, "vreadselftest: R5 spawns %d -> %d over six steps back\n", spJ, spawnsOf(seq));
        check(back, "R5 six steps back land frames 37..32, each its own number");
        check(spawnsOf(seq) == spJ + 1,
              "R5 ...through ONE chunk read: the frames behind the first step were kept");

        // ---- R6: the resident set is bounded ----------------------------------
        g_videoKeepOverride = 8;
        for (int k = 0; k < 60; k++) selectFrame(seq, (k * 7) % 60);
        for (int k = 59; k >= 0; k--) selectFrame(seq, k);
        const int res = resident(seq);
        fprintf(stderr, "vreadselftest: R6 resident after a scrub with a bound of 8: %d\n", res);
        check(res > 0 && res <= 8, "R6 a scrub over the whole clip never holds more than the bound");
        check(cur() && cur()->seqIndex == 0 && cur()->px()[0] == 0.0f,
              "R6 ...and the frame on screen is always one of the ones holding pixels");
        g_videoKeepOverride = 0;

        // ---- R7: what it is, said everywhere a value is shown -----------------
        selectFrame(seq, 3);
        app.compareMode = App::CmpOff;
        const std::string banner = decodedVideoBannerText();
        const std::string axis = abHistXLabel(cur(), nullptr, app.hist[0]);
        const std::string bar = statusBarVideoMark();
        const std::string tsv = buildTemporalExport('\t');
        const std::string roi = buildRoiExport('\t');
        fprintf(stderr, "vreadselftest: R7 banner=\"%s\"\nvreadselftest: R7 axis=\"%s\"\n"
                        "vreadselftest: R7 bar=\"%s\"\n",
                banner.c_str(), axis.c_str(), bar.c_str());
        check(docProvenance(cur()) == PROV, "R7 every frame's source carries the provenance sentence");
        check(banner == PROV, "R7 the statistics panels' amber banner is that sentence");
        check(has(axis, PROV.c_str()), "R7 the histogram's x axis names it");
        check(has(bar, "decoded video") && has(bar, "not DN"), "R7 the status bar marks it");
        check(has(tsv, ("NOTE: side A: " + PROV).c_str()), "R7 the Temporal TSV carries it as a NOTE line");
        check(has(roi, ("NOTE: side A: " + PROV).c_str()), "R7 the ROI TSV carries it as a NOTE line");
        check(has(tsv, "clip.mp4 frame 4"), "R7 ...and cites the file and the frame, not \"-\"");
        std::weak_ptr<videoread::Decoder> wdec;
        if (const App::SeqInfo* s3 = seqInfo(seq)) wdec = s3->video;
        const bool hadDec = !wdec.expired();
        closeAll();
        check(hadDec && wdec.expired(), "R7 closing the stack ends its decoder (and its ffmpeg)");
    }
    {
        // ---- R8: a LOSSLESS codec is read as stored values --------------------
        const std::string mkv = dir + "/gray.mkv";
        std::string err;
        videoread::writeFakeVideo(mkv, 8, 6, 12, 25, 1, 4, "ffv1", "gray16le", 0, err);
        openPath(mkv);
        const int seq = stackOf(mkv);
        ImageDoc* f = selectFrame(seq, 9);
        fprintf(stderr, "vreadselftest: R8 ffv1 frame 10 sample 0 = %g, dtype %s, prov=\"%s\"\n",
                f ? (double)f->px()[0] : -1.0, f ? f->dtype.c_str() : "-", docProvenance(f).c_str());
        check(f && f->ch == 1 && f->dtype == "u16" && f->px()[0] == 9000.0f && f->px()[1] == 9001.0f,
              "R8 FFV1 16-bit grey: the stored values, exactly");
        check(f && docProvenance(f).empty() && decodedVideoBannerText().empty() &&
              statusBarVideoMark().empty(),
              "R8 ...and NO amber label: lossless values are DN, like a .y4m");
        check(!has(buildTemporalExport('\t'), "NOTE: side A: decoded video"),
              "R8 ...nor a provenance NOTE in the TSV");
        const App::SeqInfo* si = seqInfo(seq);
        check(si && si->sourceFps == 25.0 && stackPlayFps(si) == 25.0,
              "R8 its 25 fps reaches the stack: the playback default (#334)");
        closeAll();
    }
    {
        // ---- R9: a stream that ends early says n of N --------------------------
        const std::string cut = dir + "/cut.mp4";
        std::string err;
        videoread::writeFakeVideo(cut, 8, 6, 20, 30, 1, 5, "h264", "yuv420p", 12, err);
        openPath(cut);
        const int seq = stackOf(cut);
        // selectImage alone, not selectFrame: the frame loop's pump would trim
        // the stack before the frame could be looked at - which is R9's third
        // check, and it comes after.
        ImageDoc* f = nullptr;
        for (int i = 0; i < (int)app.images.size(); i++)
            if (app.images[i]->seqId == seq && app.images[i]->seqIndex == 15) { selectImage(i); f = cur(); }
        const std::string said = f ? f->src->remoteErr : std::string();
        fprintf(stderr, "vreadselftest: R9 frame 16 of a 12-frame stream: \"%s\"\n", said.c_str());
        check(f && f->px().size() == 8 * 6 * 3 && std::isnan(f->px()[0]),
              "R9 a frame the decoder cannot produce holds NaN, never an empty buffer");
        check(has(said, "12 of 20") && has(said, "ffmpeg:"),
              "R9 ...and says n of N with the decoder's own words");
        pumpVideoStacks();
        const App::SeqInfo* si = seqInfo(seq);
        const std::vector<int> fr = framesOfSeq(seq);
        check(fr.size() == 12 && si && si->expectedFrames == 20,
              "R9 the stack is trimmed to the 12 that decode and remembers 20 (Files: 12/20f)");
        check(!fr.empty() && has(app.images[fr.front()]->note, "12 of 20"),
              "R9 ...and every frame's note carries it");
        closeAll();
    }
    {
        // ---- R10: the door, the Browse gate and the remote sentence -----------
        check(viewerReadsName("x/clip.mp4") && viewerReadsName("x/clip.MOV"),
              "R10 with the tools present, Browse offers video rows locally");
        check(!isLoadableName("x/clip.mp4"),
              "R10 ...but Open Folder does not bundle clips into a stack");
        const std::string peer = imagefile::peerRefusal("x/clip.mp4");
        check(has(peer, "Copy the file to this machine") && has(peer, "VIEW-ONLY"),
              "R10 over a link the way out is to bring the file here");
    }

    // ================================================================= absent
    {
        VideoToolsAbsentForTest gone;
        closeAll();
        app.toast.clear();
        const std::string mp4 = dir + "/clip.mp4";
        openPath(mp4);
        const std::string msg = app.toast;
        fprintf(stderr, "vreadselftest: R11 no tools -> \"%s\"\n", msg.c_str());
        check(app.images.empty() && has(msg, "clip.mp4") && has(msg, "`ffmpeg` and `ffprobe` on PATH") &&
              has(msg, "VIEW-ONLY") && has(msg, "40 DN16") && has(msg, "out.y4m"),
              "R11 without ffmpeg the refusal names it, the view-only way in, and the y4m way");
        check(!viewerReadsName("x/clip.mp4") && has(viewerRefusalFor("x/clip.mp4"), "PATH"),
              "R11 ...and Browse dims the row with the same reason");
    }

    // ================================================================= real
    videoread::setProgramsForTest({}, {});
    videoToolsForget();
    const std::vector<std::string> ff = videoread::ffmpegArgv(), fp = videoread::ffprobeArgv();
    fprintf(stderr, "vreadselftest: ffmpeg on PATH: %s, ffprobe: %s\n",
            ff.empty() ? "(none)" : ff[0].c_str(), fp.empty() ? "(none)" : fp[0].c_str());
    if (ff.empty() || fp.empty()) {
        fprintf(stderr, "vreadselftest: SKIP the real-codec half: no ffmpeg/ffprobe on this "
                        "machine's PATH (CI installs both; see build.yml)\n");
    } else {
        auto runFf = [&](std::vector<std::string> args, std::string& why) {
            std::vector<std::string> a = ff;
            a.insert(a.end(), args.begin(), args.end());
            remote::Child c;
            c.setIdleTimeout(120);
            if (!c.start(a, why)) return false;
            std::string out;
            c.readAll(out, 1 << 20);
            const int code = c.wait(60);
            if (code != 0) why = "exit " + std::to_string(code) + ": " + c.stderrText();
            return code == 0;
        };
        const int W = 64, H = 48, N = 60;
        // ---- the H.264 clip: frame k is flat (4k, 255-4k, 128) ---------------
        const std::string rgb = dir + "/in.rgb";
        {
            std::ofstream o(pathFromUtf8(rgb), std::ios::binary);
            std::vector<uint8_t> fr((size_t)W * H * 3);
            for (int k = 0; k < N; k++) {
                for (size_t i = 0; i < (size_t)W * H; i++) {
                    fr[i * 3] = (uint8_t)(4 * k); fr[i * 3 + 1] = (uint8_t)(255 - 4 * k);
                    fr[i * 3 + 2] = 128;
                }
                o.write((const char*)fr.data(), (std::streamsize)fr.size());
            }
        }
        const std::string mp4 = dir + "/real.mp4";
        std::string why;
        std::vector<std::string> enc = { "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgb24",
                                         "-s", "64x48", "-r", "30", "-i", rgb, "-g", "10", "-bf", "2",
                                         "-pix_fmt", "yuv420p" };
        std::vector<std::string> x264 = enc;
        for (const char* s : { "-c:v", "libx264", "-crf", "10" }) x264.push_back(s);
        x264.push_back(mp4);
        std::string codec = "h264";
        if (!runFf(x264, why)) {
            fprintf(stderr, "vreadselftest: libx264 unavailable (%s) - the clip is MPEG-4 Part 2\n",
                    why.c_str());
            std::vector<std::string> m4 = enc;
            for (const char* s : { "-c:v", "mpeg4", "-q:v", "2" }) m4.push_back(s);
            m4.push_back(mp4);
            codec = "mpeg4";
            check(runFf(m4, why), "F0 ffmpeg made the lossy clip");
        }
        auto frameNo = [&](const ImageDoc* d) {
            if (!d || d->px().size() < 3) return -1;
            const size_t mid = ((size_t)(H / 2) * W + W / 2) * 3;
            return (int)std::lround((d->px()[mid] + (255.0f - d->px()[mid + 1])) / 8.0f);
        };
        videoread::Info I;
        std::string err;
        const bool pr = videoread::probe(mp4, I, err);
        fprintf(stderr, "vreadselftest: F1 probe ok=%d codec=%s pix=%s frames=%d fps=%.6g err=\"%s\"\n",
                (int)pr, I.codec.c_str(), I.pixFmt.c_str(), I.frames, I.fps, err.c_str());
        bool tOk = I.t.size() == (size_t)N;
        for (size_t k = 0; tOk && k < I.t.size(); k++) tOk = std::fabs(I.t[k] - k / 30.0) < 1e-3;
        check(pr && I.codec == codec && I.frames == N && std::fabs(I.fps - 30.0) < 1e-6 && tOk,
              "F1 the real clip: 60 frames, 30 fps, pts k/30");
        check(I.provenance == videoread::provenanceFor(codec, I.pixFmt) && !I.lossless,
              "F1 ...is decoded video and says so");
        closeAll();
        openPath(mp4);
        const int seq = stackOf(mp4);
        bool fw = frameNo(cur()) == 0;
        for (int k = 1; k <= 5; k++) { gotoFrame(+1); pumpVideoStacks(); if (frameNo(cur()) != k) fw = false; }
        check(seq != 0 && fw, "F2 forward steps: frames 1..6 carry their own numbers");
        const int spF = spawnsOf(seq);
        check(frameNo(selectFrame(seq, 37)) == 37 && spawnsOf(seq) == spF + 1,
              "F3 a SEEK to frame 38 (keyframes at 31, 41) is frame 38");
        bool bk = true;
        for (int k = 36; k >= 32; k--) { gotoFrame(-1); pumpVideoStacks(); if (frameNo(cur()) != k) bk = false; }
        check(bk, "F4 steps back: frames 37..33 carry their own numbers");
        check(frameNo(selectFrame(seq, 59)) == 59 && frameNo(selectFrame(seq, 0)) == 0,
              "F5 the last frame and back to the first");
        closeAll();

        // ---- the FFV1 clip: 16-bit grey, frame k sample i = 1000k + i --------
        const std::string raw = dir + "/in.gray16";
        {
            std::ofstream o(pathFromUtf8(raw), std::ios::binary);
            std::vector<uint8_t> fr((size_t)W * H * 2);
            for (int k = 0; k < N; k++) {
                for (size_t i = 0; i < (size_t)W * H; i++) {
                    const uint16_t v = (uint16_t)(1000 * k + i);
                    fr[i * 2] = (uint8_t)(v & 0xFF); fr[i * 2 + 1] = (uint8_t)(v >> 8);
                }
                o.write((const char*)fr.data(), (std::streamsize)fr.size());
            }
        }
        const std::string mkv = dir + "/real.mkv";
        check(runFf({ "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "gray16le", "-s", "64x48",
                      "-r", "30", "-i", raw, "-c:v", "ffv1", "-level", "3", "-g", "10", mkv }, why),
              "F6 ffmpeg made the FFV1 clip");
        openPath(mkv);
        const int sq = stackOf(mkv);
        auto exact = [&](const ImageDoc* d, int k) {
            if (!d || d->px().size() != (size_t)W * H) return false;
            for (size_t i = 0; i < d->px().size(); i += 97)
                if (d->px()[i] != (float)(uint16_t)(1000 * k + i)) return false;
            return true;
        };
        check(sq != 0 && exact(cur(), 0) && docProvenance(cur()).empty(),
              "F7 FFV1 frame 1: every value exactly as stored, and no amber label");
        check(exact(selectFrame(sq, 53), 53) && exact(selectFrame(sq, 45), 45) &&
              exact(selectFrame(sq, 7), 7),
              "F7 ...and frames 54, 46 (a seek back) and 8, exactly");
        closeAll();
    }

    fprintf(stderr, "vreadselftest: %s\n", ok ? "ALL PASS" : "FAILED");
    return ok ? 0 : 1;
}
