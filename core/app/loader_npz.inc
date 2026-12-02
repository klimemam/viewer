// core/main.cpp から #include される断片。単独ではコンパイルしない。担当: ローダ
// ---------------------------------------------------------------- .npz (zip)
// Minimal zip reader for npz: central-directory walk, stored (0) and deflate (8),
// with zip64 sizes. Inflate comes from miniz.
// npyRead: the recorded reading declaration (FrameSource::npyRead, §3.3) -
// reload must reproduce the interpretation the pixels were born under, which
// is why it is threaded through rather than read from any global.
static std::unique_ptr<ImageDoc> decodeNpyBuffer(const std::vector<uint8_t>& buf,
                                                 const std::string& path,
                                                 const std::string& displayName,
                                                 std::string& errOut, int frameIdx,
                                                 int& framesOut, int64_t& frameStrideOut,
                                                 int npyRead = 0 /*NR_NATIVE*/);
// The zip listing and the .npy header peek live in core/npzfile.h since issue
// #217: the PEER walks the same directory and peeks the same headers when it
// lists a container over the link (MSG_NPZ_SCAN), and two implementations of
// "what is in this file" is two answers to it (#71). What stays HERE is what
// those facts MEAN - the classification below, and the documents it opens.
using NpzEntry = nz::Entry;
using NpyHead  = nz::Head;
static bool npyPeekHeader(const std::vector<uint8_t>& buf, NpyHead& H, std::string& err) {
    return nz::peekHeader(buf, H, err);
}
static bool npzList(const std::vector<uint8_t>& buf, std::vector<NpzEntry>& out,
                    std::string& err) {
    return nz::list(buf, out, err);
}
static bool npzExtract(const std::vector<uint8_t>& zip, const NpzEntry& e,
                       std::vector<uint8_t>& out, std::string& err) {
    return nz::extract(zip, e, out, err);
}
static bool npzExtractPrefix(const std::vector<uint8_t>& zip, const NpzEntry& e,
                             size_t want, std::vector<uint8_t>& out, std::string& err) {
    return nz::extractPrefix(zip, e, want, out, err);
}

// "(24, 480, 640)" / "scalar" - the shape a human recognises from the script
// that wrote it, printed from the header and never from what we made of it.
// Defined in core/remote_proto.h so the peer prints a shape the same way this
// door does; a listing and a refusal that spell the same file differently is
// the confusion issue #71 was about, one level down.
static std::string npyShapeText(const std::vector<int64_t>& shape) {
    return rp::npyShapeText(shape);
}

// One .npy FILE on disk from a shape, a dtype and its bytes. v1.0 header, C
// order, padded to the 64-byte boundary numpy itself pads to.
//
// Shared rather than written twice: two selftests need fixtures of an exactly
// named shape, and both are testing the rule that reads the shape back - so a
// second copy of the header spelling would be a second thing that can be wrong
// in the direction that hides the fault. Returns the path it was handed.
static std::string npyWriteFile(const std::string& path, const char* descr,
                                const std::vector<int64_t>& shape,
                                const void* data, size_t nbytes) {
    std::string sh;
    if (shape.empty()) sh = "()";
    else if (shape.size() == 1) sh = "(" + std::to_string(shape[0]) + ",)";
    else {
        sh = "(";
        for (size_t i = 0; i < shape.size(); i++)
            sh += std::to_string(shape[i]) + (i + 1 < shape.size() ? ", " : "");
        sh += ")";
    }
    std::string hdr = std::string("{'descr': '") + descr +
                      "', 'fortran_order': False, 'shape': " + sh + ", }";
    hdr.append((64 - (10 + hdr.size() + 1) % 64) % 64, ' ');
    hdr += '\n';
    std::vector<uint8_t> out;
    const char magic[8] = { '\x93', 'N', 'U', 'M', 'P', 'Y', '\x01', '\x00' };
    out.insert(out.end(), magic, magic + 8);
    out.push_back((uint8_t)(hdr.size() & 0xff));
    out.push_back((uint8_t)(hdr.size() >> 8));
    out.insert(out.end(), hdr.begin(), hdr.end());
    const uint8_t* p = (const uint8_t*)data;
    out.insert(out.end(), p, p + nbytes);
    std::ofstream f(pathFromUtf8(path), std::ios::binary);
    f.write((const char*)out.data(), (std::streamsize)out.size());
    return path;
}

// ---- which axis is what -----------------------------------------------------
// docs/features/adapters/input-adapters.md §3: native reads FOUR shapes and refuses the rest by
// name. The decision is RANK and the LAST AXIS, and never the first axis's
// size. "A leading axis of 4 or less must be channels" is the guess that read
// (3,H,W) - three frames, an ordinary thing to save - as one 3-channel picture,
// and it could not be right in both of the two cases that actually occur. On
// the last axis the collision does not arise: an image three pixels wide is not
// a thing. THE EXCEPTION IS THE ONE WRITTEN DOWN, and there is only one.
//
// What a user cannot get from the shape, they SAY (§3.3, NpyRead below). That
// is a declaration, per file and visible on screen - which is what --npy-axis,
// one global flag for a whole run, could never be.

// A reading of an array. Never inferred beyond NR_NATIVE; the others exist only
// because someone chose them in the Inspector. VALUES ARE WRITTEN TO SESSIONS:
// append, never renumber.
//
// The numbers now live in core/remote_proto.h, because since protocol 9 a
// reading is also something this client SENDS (issue #124): the same four
// values name the same five readings on the peer (the fifth is typed-container
// internal), and two lists of those
// constants is exactly the shape of the bug #71 was. These names stay so that
// every call site reads unchanged.
enum NpyRead {
    NR_NATIVE = rp::NR_NATIVE,   // no choice recorded: §3.1 decides from rank + last axis
    NR_STACK  = rp::NR_STACK,    // leading axis is frames: (F,H,W) / (F,H,W,C)
    NR_HWC    = rp::NR_HWC,      // 3-D as ONE frame, channels last:  (H,W,C), C = 1..4
    NR_CHW    = rp::NR_CHW,      // 3-D as ONE frame, planes first:   (C,H,W), C = 1..4
    NR_FCHW   = rp::NR_FCHW,     // typed Stack only:                  (F,C,H,W), C = 1..4
};

// The four forms, spelled the way §3.2 spells them to a user.
//
// "C<=4", not "3|4": the rule is a CEILING (§3.1's table, and issue #71), and a
// refusal that still quotes 3|4 once (H,W,1) opens sends the next reader looking
// for a rule nobody implements.
//
// The sentence itself now lives in core/remote_proto.h, because core/serve.cpp
// has to say the SAME one - the peer refusing a shape and this loader refusing
// the same shape are the same message to the same reader, and two copies of it
// is how the two doors came to disagree in the first place (issue #71). This
// name stays as the local spelling of it so the call sites read unchanged.
static const char* const NPY_NATIVE_FORMS = rp::NPY_NATIVE_FORMS;

// Which axis is F/H/W/C under reading r, as indices into a shape of this rank.
// -1 = "this reading has no such axis". False = r does not apply to this rank,
// which is how impossible readings are kept off the menu (§3.3).
//
// The body moved to core/remote_proto.h with the enum, for the same reason: the
// menu is computed HERE and served THERE, so if the two ends disagreed about
// which axis "(C,H,W)" names, the viewer would show pixels under a label that
// is a lie. This name stays as the local spelling of it.
static bool npyReadAxes(size_t rank, int r, int& iF, int& iH, int& iW, int& iC) {
    return rp::npyReadAxes(rank, r, iF, iH, iW, iC);
}

// §3.1, entire: rank, then the last axis, then stop. NR_NATIVE for a rank that
// has no reading at all (1-D, 5-D and up) - the caller refuses those by name.
//
// The last axis is CHANNELS when it is 4 OR FEWER - not "3 or 4" (issue #71).
// This line used to test ==3||==4 while core/serve.cpp tested <=4, so the same
// file read one way through File > Open and another way through a peer: a mono
// (480,640,1) capture - which is just what img[:, :, None] and np.expand_dims
// produce - opened locally as 480 frames of 1x640, and remotely as one 640x480
// picture. The stack reading is the dangerous one, because inventing a frame
// axis invents a TIME axis: Temporal reported sigma_t = 36.2 DN for a frame
// whose real read noise was 5.0 DN, and the number came from the scene's
// vertical structure rather than the sensor. docs/terminology.md is the canon
// that settles it ("a frame has no time axis", and "if the implementation
// disagrees with this table it is a bug"), and every downstream ceiling in this
// codebase is already 1..4 rather than {3,4}. What this costs is a stack of
// frames 1 to 4 pixels wide, which §3.1 wrote off as not a real thing, and
// which §3.3 can say again per file anyway.
//
// The two lines that implement it moved to core/remote_proto.h alongside the
// axis rule and for the same reason - core/serve.cpp had a hand-written copy of
// this exact test, and a copy is what let "3|4" outlive the rule. The argument
// above is the record of WHY the ceiling is 4; the header is only where the
// comparison now lives.
static int npyNativeRead(const std::vector<int64_t>& shape) {
    return rp::npyNativeRead(shape);
}

// Registry identity (§6.2, declared above srcIdentityKey): the reading that
// actually decoded these pixels, with every spelling of "what native does"
// folded onto NR_NATIVE. A declaration that does not fit the shape decoded
// natively (npyLayout's fallback), so it keys natively too.
// External linkage since P6: state.h declares it and srcIdentityKey — inline
// there, callable from any TU — calls it, so a per-TU `static` no longer works.
// Still the one definition, in the main TU.
int npyKeyRead(const std::vector<int64_t>& shape, int npyRead) {
    if (npyRead == NR_NATIVE) return NR_NATIVE;
    int iF, iH, iW, iC;
    if (!npyReadAxes(shape.size(), npyRead, iF, iH, iW, iC)) return NR_NATIVE;
    return npyRead == npyNativeRead(shape) ? NR_NATIVE : npyRead;
}

// §3.2: name the shape that arrived, and name what native DOES read. A refusal
// that says only "cannot open" sends the reader nowhere, which is how a 1-D
// exposure vector stayed a one-pixel-tall image for as long as it did.
//
// §4.13, now attached: the third line of §3.2 is "choose a reader...", and THIS
// is the single place it hangs from - the same message that said no. The
// destination exists (openReaderPicker), and openPath raises it with this very
// text as the reason, so the refusal is the affordance rather than a dead end
// the user has to leave in order to act on.
static std::string npyNotNative(const std::vector<int64_t>& shape) {
    // The first two lines are rp::npyNotNativeText - the same two the peer
    // sends, from the same place. The third is this door's alone, and still is
    // after #124 gave the remote half §3.3: the reader picker is a modal
    // window and the peer has no window, and a refusal is a document that
    // never opened, so there is nothing on that side for the line to point at.
    // A promise is only worth making where it can be kept.
    return rp::npyNotNativeText(shape) +
           "\n  choose a reader to read it another way";
}

// The layout decision, lifted out of the decoder so the .npz picker can promise
// exactly what will happen. On success F/H/W/C and their strides describe the
// frame to read. npyRead is the user's declaration or NR_NATIVE.
static bool npyLayout(const std::vector<int64_t>& shape, const std::vector<int64_t>& strides,
                      int npyRead, int64_t& F, int64_t& sf,
                      int64_t& H, int64_t& W, int64_t& C,
                      int64_t& sh, int64_t& sw, int64_t& sc,
                      std::string& note, std::string& err) {
    F = 1; sf = 0; H = W = C = 1; sh = sw = sc = 0;
    const size_t rank = shape.size();
    auto addNote = [&](const std::string& s) { note = note.empty() ? s : note + ", " + s; };
    // A remembered choice that no longer fits (the file was rewritten with a
    // different rank) falls back to native and SAYS it did - restoring a session
    // must not quietly apply a reading to an array it cannot mean.
    //
    // Ahead of the rank switch, not inside the 3-or-4 arm where it used to sit,
    // so that rank 2 gets the sentence as well: (H,W) has no choice to make and
    // was silently ignoring a declaration. That silence became visible when the
    // peer learned to serve a declared reading (issue #124) - it has to give the
    // same answer as this door for the same file, and "one door says nothing,
    // the other refuses" is the disagreement #71 was.
    int r = npyRead;
    {
        int a, b, c, d;
        if (r != NR_NATIVE && !npyReadAxes(rank, r, a, b, c, d)) {
            addNote("re-read choice does not fit " + npyShapeText(shape) + "; read natively");
            r = NR_NATIVE;
        }
    }
    if (rank == 2) {                    // (H,W): one frame, one channel, no choice
        H = shape[0]; sh = strides[0];
        W = shape[1]; sw = strides[1];
    } else if (rank == 3 || rank == 4) {
        int iF, iH, iW, iC;
        if (r == NR_NATIVE) r = npyNativeRead(shape);
        npyReadAxes(rank, r, iF, iH, iW, iC);
        if (iF >= 0) { F = shape[iF]; sf = strides[iF]; }
        H = shape[iH]; sh = strides[iH];
        W = shape[iW]; sw = strides[iW];
        if (iC >= 0) { C = shape[iC]; sc = strides[iC]; }
        // The transposed reading is never native (§3.4 deleted the implicit
        // CHW->HWC), so when it happens it happened because someone asked.
        if (r == NR_CHW) addNote("planes first (C,H,W), as declared");
        if (r == NR_FCHW) addNote("planes first (F,C,H,W), as declared");
    } else {                            // 0-D, 1-D, 5-D and up: not a picture
        err = npyNotNative(shape);
        return false;
    }
    // EVERY axis has to be a real extent. W and H were bounded and F and C were
    // not, so (8,8,0) built an ImageDoc with ch=0 and (0,8,8,3) read H*W*C
    // values out of a payload holding none. A zero-length axis is not an image.
    if (F < 1 || H < 1 || W < 1 || C < 1) {
        err = "a zero-length axis in " + npyShapeText(shape) + ": no pixels in it";
        return false;
    }
    if (W > 32768 || H > 32768) { err = "unsupported image size"; return false; }
    // (F,H,W,C) is a native FORM; C > 4 is this viewer's own ceiling, so it is
    // said as a ceiling and not as "not a native form" - a different sentence
    // because it is a different refusal.
    if (C > 4) {
        err = rp::npyChannelCeilingText(shape, C);
        return false;
    }
    if (F > 1) addNote("frame axis");
    return true;
}

// "3 frames x 1 ch  (F,H,W)" - what a reading MAKES of this shape, in the
// wording §3.3 uses. Computed, so the menu can never offer a reading that this
// array cannot support.
static std::string npyReadLabel(const std::vector<int64_t>& shape, int r) {
    std::vector<int64_t> st(shape.size(), 1);       // strides are irrelevant here
    int64_t F, sf, H, W, C, sh, sw, sc;
    std::string note, err;
    if (!npyLayout(shape, st, r, F, sf, H, W, C, sh, sw, sc, note, err)) return {};
    const char* form = r == NR_HWC ? "(H,W,C)" : r == NR_CHW ? "(C,H,W)"
                     : r == NR_FCHW ? "(F,C,H,W)"
                     : shape.size() == 4 ? "(F,H,W,C)" : shape.size() == 3 ? "(F,H,W)" : "(H,W)";
    return std::to_string((int)F) + (F == 1 ? " frame x " : " frames x ") +
           std::to_string((int)C) + " ch  " + form;
}

// Every reading this shape permits, native first. One entry means there is
// nothing to choose and the Inspector shows no control (§3.3: impossible
// readings are not offered, and neither is a menu of one).
static std::vector<int> npyReadOptions(const std::vector<int64_t>& shape) {
    std::vector<int> out;
    int nat = npyNativeRead(shape);
    if (nat == NR_NATIVE) return out;               // a refused shape reads no way
    for (int r : { nat, (int)NR_STACK, (int)NR_HWC, (int)NR_CHW }) {
        bool dup = false;
        for (int o : out) if (o == r) dup = true;
        if (dup || npyReadLabel(shape, r).empty()) continue;
        out.push_back(r);
    }
    return out;
}

// Load a .npy; an array with a frame axis becomes one stack (塊), which is what
// the temporal analysis operates on.
static std::unique_ptr<ImageDoc> decodeNpyFrame(const std::string& path, std::string& errOut,
                                                int frameIdx, int& framesOut,
                                                int64_t& frameStrideOut,
                                                int npyRead = 0 /*NR_NATIVE*/);   // defined below
// C-order or Fortran-order strides in ELEMENTS. Defined in loader_npy_raw.inc,
// which is included after this file; npyDecodeFrames' `wanted` branch needs the
// same answer decodeNpyBuffer computes, and one spelling is the point.
static std::vector<int64_t> npyStridesOf(const std::vector<int64_t>& shape, bool fortran);

// The DECODE half of loadNpyBuffer, and not one line of it touches app state.
// Every frame of one .npy buffer, turned into a document and MEASURED - which
// is the expensive part of opening a file (a 480 MB u16 array is 960 MB of
// float32 written one sample at a time) and therefore the part issue #232
// stage 2 moves to a worker. loadNpyBuffer calls it when it was handed nothing,
// so the two doors run the same loop in the same order rather than two copies
// of it (§71: a second copy is a copy that drifts - this very frame loop
// already drifted once, see loadNpy).
//
// `cancel`, when given, is looked at between FRAMES and never inside one: half
// a frame is not a frame. A cancelled decode returns an error rather than a
// short stack, because a stopped open must land NOTHING - "n of N" is for a
// file that could not be read, not for a user who said stop.
//
// `wanted` names WHICH frames the caller has a use for, and it exists for the
// RELOAD walk (the 2026-09-28 report): a stack that is three frames of a
// 120-frame array must not decode 120 of them, and a single frame-axis
// membership must not decode frame 0 on the way to frame 7. Null = all of
// them, which is the OPEN's own answer and every existing caller's. Two things
// differ inside the branch, and both follow from the caller being different:
//   * the frame COUNT comes from the header rather than from frame 0's decode,
//     because the decode of a frame nobody asked for is the cost being removed;
//   * a frame that will not decode does NOT end the walk. An open turns the
//     first failure into "n of N" and stops, because a stack is a prefix; a
//     reload is asked about each membership separately and each one is owed its
//     own refusal.
static std::string npyDecodeFrames(const std::vector<uint8_t>& buf, const std::string& path,
                                   const std::string& displayName, int npyRead,
                                   OpenDecoded& out,
                                   const std::atomic<bool>* cancel = nullptr,
                                   const std::vector<int>* wanted = nullptr) {
    std::string err;
    if (wanted) {
        // How many frames THIS reading makes of this buffer, with no pixels
        // decoded: npyPeekHeader and npyLayout, the same two functions
        // decodeNpyBuffer consults for the same question, so the count cannot
        // disagree with the one a decode would have reported.
        NpyHead Hd;
        if (!npyPeekHeader(buf, Hd, err)) return err.empty() ? "decode failed" : err;
        // npyStridesOf, not a third copy of the arithmetic (review P3-15): the
        // comment above rests on "the same two functions decodeNpyBuffer
        // consults", and consulting them with strides computed somewhere else
        // is exactly the way that claim would stop being true.
        const std::vector<int64_t> strides = npyStridesOf(Hd.shape, Hd.fortran);
        int64_t F = 1, sf = 0, H = 1, W = 1, C = 1, sh = 0, sw = 0, sc = 0;
        std::string note, lerr;
        if (!npyLayout(Hd.shape, strides, npyRead, F, sf, H, W, C, sh, sw, sc, note, lerr))
            return lerr.empty() ? "decode failed" : lerr;
        out.frames = (int)F;
        out.docs.resize((size_t)F);
        out.errs.resize((size_t)F);
        for (int f : *wanted) {
            if (f < 0 || f >= (int)F) continue;   // out of range is the CALLER's
                                                  // refusal to word: it knows
                                                  // which membership asked
            if (out.docs[(size_t)f]) continue;    // asked for twice
            if (cancel && cancel->load()) return "stopped";
            std::string e2;
            int fr = 1;
            int64_t fs = 0;
            auto doc = decodeNpyBuffer(buf, path, displayName, e2, f, fr, fs, npyRead);
            if (!doc) {
                out.errs[(size_t)f] = e2.empty() ? std::string("decode failed") : e2;
                continue;
            }
            computeMinMax(*doc);                  // off the UI thread, as above
            out.docs[(size_t)f] = std::move(doc);
        }
        return {};
    }
    int frames = 1;
    int64_t fstride = 0;
    auto first = decodeNpyBuffer(buf, path, displayName, err, 0, frames, fstride, npyRead);
    if (!first) return err.empty() ? "decode failed" : err;
    // Measured HERE, off the UI thread, exactly as the sequence worker measures
    // its frames - and addImage is told `measured` below so it does not repeat
    // the pass. computeMinMax is pure (see its note in compare.inc).
    computeMinMax(*first);
    out.frames = frames;
    out.docs.resize((size_t)frames);
    out.errs.resize((size_t)frames);
    out.docs[0] = std::move(first);
    for (int f = 1; f < frames; f++) {
        if (cancel && cancel->load()) return "stopped";
        std::string e2;
        int fr = 1;
        int64_t fs = 0;
        auto doc = decodeNpyBuffer(buf, path, displayName, e2, f, fr, fs, npyRead);
        if (!doc) {
            // The first frame that would not decode ends the stack, and the
            // landing says "n of N" about it - which is what the synchronous
            // loop did, in this order, with this message.
            out.errs[(size_t)f] = e2.empty() ? std::string("decode failed") : e2;
            break;
        }
        computeMinMax(*doc);
        out.docs[(size_t)f] = std::move(doc);
    }
    return {};
}

// Shared by .npy files and .npz members: build a stack when the array has a
// frame axis, otherwise a single image. npyRead is the user's declaration
// (§3.3) and applies to EVERY frame of the stack, not just the one that opened.
//
// `pre` is a decode a worker already did (issue #232 stage 2). Null means "do
// it here", which is the synchronous door and what every existing caller gets.
static std::string loadNpyBuffer(const std::vector<uint8_t>& buf, const std::string& path,
                                 const std::string& displayName, int npyRead = 0 /*NR_NATIVE*/,
                                 bool forceStack = false, OpenDecoded* pre = nullptr) {
    OpenDecoded own;
    if (!pre) {
        std::string derr = npyDecodeFrames(buf, path, displayName, npyRead, own);
        if (!derr.empty()) return derr;
        pre = &own;
    }
    if (pre->docs.empty() || !pre->docs[0]) return "decode failed";
    const int frames = pre->frames;
    auto first = std::move(pre->docs[0]);
    std::string label = first->name;
    // A typed Stack remains a stack when F==1.  Layer identity is not inferred
    // from cardinality: dropping this SeqInfo loses its timestamps, its Series
    // member kind and its session identity.
    if (frames <= 1 && !forceStack) { addImage(std::move(first), true); return {}; }

    App::SeqInfo info;
    info.id = app.nextSeqId++;
    info.name = label + "  (" + std::to_string(frames) + " frames)";
    app.seqs.push_back(info);
    first->seqId = info.id;
    first->seqIndex = 0;
    int firstIdx = (int)app.images.size();
    addImage(std::move(first), true);
    const ImageDoc* ref = app.images[firstIdx].get();
    for (int f = 1; f < frames; f++) {
        auto doc = (size_t)f < pre->docs.size() ? std::move(pre->docs[(size_t)f])
                                                : std::unique_ptr<ImageDoc>();
        if (!doc) {
            const std::string e2 = (size_t)f < pre->errs.size() ? pre->errs[(size_t)f]
                                                                : std::string();
            toast(label + ": frame " + std::to_string(f) + ": " +
                      (e2.empty() ? std::string("decode failed") : e2), true);
            break;
        }
        doc->seqId = info.id;
        doc->seqIndex = f;
        doc->black = ref->black; doc->white = ref->white;   // frames stay comparable
        // ...and the batch, which addImage assigns to the HEAD frame only: these
        // go straight into app.images, so a stack built inside one file used to
        // have frame 0 in a batch and frames 1..N-1 in none (the folder path
        // already does this, in pumpSequence). A stack is in ONE batch.
        doc->batchId = ref->batchId;
        doc->texDirty = true;
        doc->uid = app.nextUid++;
        app.imagesRev++;
        app.images.push_back(std::move(doc));
    }
    for (auto& s : app.seqs)
        if (s.id == info.id) s.lastImageIdx = firstIdx;
    int got = 0;
    for (const auto& d : app.images) if (d->seqId == info.id) got++;
    // n of N, both numbers, when the frame loop broke early: the stack's NAME
    // still says "(N frames)" and the stack holds fewer, and a partially loaded
    // stack that does not say so is the silent lie docs/terminology.md forbids.
    if (got < frames) {
        for (auto& s : app.seqs)
            if (s.id == info.id)
                s.name = label + "  (" + std::to_string(got) + " of " +
                         std::to_string(frames) + " frames)";
        toast(label + ": " + std::to_string(got) + " of " + std::to_string(frames) +
              " frames loaded - the rest could not be decoded", true);
    }
    fprintf(stderr, "npy stack: %s - %d of %d frames (%dx%d %dch)\n", label.c_str(), got,
            frames, ref->w, ref->h, ref->ch);
    return {};
}

// ---- classifying an .npz's members (docs/features/adapters/npz-design.md §2.1) ----------------
// One element as a DOUBLE, byte order included - nz::elem, which core/serve.cpp
// reads the same bytes with. The name stays because the call sites are about
// .npy members; the decoding lives beside the header parse that says which
// order the bytes are in (#221 review).
static double npyElem(const std::vector<uint8_t>& buf, const NpyHead& H, size_t i) {
    return nz::elem(buf, H, i);
}

// A string member's value, so a "note" key can be SHOWN and not merely counted.
// numpy writes <U as UCS-4 and |S as bytes. Anything else is left empty, which
// reads as "not shown" - never as a guess at what the bytes meant.
static std::string npzTextValue(const std::vector<uint8_t>& buf, const NpyHead& H,
                                size_t cap = 120) {
    if (H.code.empty() || H.dataOff >= buf.size()) return {};
    // ONE element wide, not "to the end of the member". "<U8" and "|S8" carry
    // their item size in the descr, and reading past it walked into the next
    // element - so a (5,) array of strings printed element 0 with its neighbour
    // glued on, presented as if it were the whole array.
    size_t item = 0;
    for (size_t i = 1; i < H.code.size(); i++)
        if (H.code[i] >= '0' && H.code[i] <= '9') item = item * 10 + (size_t)(H.code[i] - '0');
    if (H.code[0] == 'U') item *= 4;                  // UCS-4
    size_t avail = buf.size() - H.dataOff;
    if (item && item < avail) avail = item;
    const uint8_t* p = buf.data() + H.dataOff;
    std::string s;
    if (H.code[0] == 'S') {
        for (size_t i = 0; i < avail && p[i]; i++) s += (char)p[i];
    } else if (H.code[0] == 'U') {
        for (size_t i = 0; i + 4 <= avail; i += 4) {
            uint32_t c; memcpy(&c, p + i, 4);
            if (H.be) c = ((c & 0xffu) << 24) | ((c & 0xff00u) << 8) |
                          ((c >> 8) & 0xff00u) | (c >> 24);
            if (!c) break;
            if (c < 0x80) s += (char)c;                       // UTF-8, so a
            else if (c < 0x800) { s += (char)(0xc0 | (c >> 6));       // non-ASCII
                                  s += (char)(0x80 | (c & 0x3f)); }   // note is
            else if (c < 0x10000) { s += (char)(0xe0 | (c >> 12));    // readable
                                    s += (char)(0x80 | ((c >> 6) & 0x3f));
                                    s += (char)(0x80 | (c & 0x3f)); }
            else { s += (char)(0xf0 | (c >> 18));
                   s += (char)(0x80 | ((c >> 12) & 0x3f));
                   s += (char)(0x80 | ((c >> 6) & 0x3f));
                   s += (char)(0x80 | (c & 0x3f)); }
        }
    }
    // cap 0 = uncapped: __refs_<i> JSON and other machine-read strings must
    // come back whole - the cap is for values a human reads in a list.
    if (cap && s.size() > cap) s = s.substr(0, cap - 3) + "...";
    return s;
}

// Every member, classified BY SHAPE, before anything is opened. This is the
// whole fix: the decision "is this pixels?" is made from the header, once, and
// a member that is not pixels can no longer become pixels by falling through
// into the image path.
//
// It takes FACTS (nz::Fact) rather than a zip, and that split is issue #217's
// (docs/features/remote/remote-reader-design.md §10.2). The facts can come from a file on this
// disk or from a MSG_NPZ_SCAN reply, and the vocabulary below - RImage / RAxis
// / RMeta / RAmbig / RBad, and every word a picker row shows - is computed from
// them HERE, once. So a member listed by a peer and the same member listed off
// this disk get the same role and the same sentence by construction: there is
// no second classifier to drift (#71 / #148).
static std::vector<NpzMember> npzClassify(const std::vector<nz::Fact>& facts) {
    std::vector<NpzMember> out;
    for (const nz::Fact& f : facts) {
        NpzMember m;
        m.entry = f.entry;
        m.name = f.name;
        m.shapeText = "?";
        m.dtype = "?";
        NpyHead H;
        std::string err = f.err;
        const bool got = err.empty() && npyPeekHeader(f.bytes, H, err);
        if (!got) {
            m.role = NpzMember::RBad;
            m.becomes = "not opened";
            m.why = err;
            out.push_back(std::move(m));
            continue;
        }
        m.shapeText = npyShapeText(H.shape);
        m.dtype = H.dtypeName.empty() ? H.descr : H.dtypeName;
        // The element COUNT is a product of numbers a header can declare freely.
        // (2305843009213693952,) wraps a size_t product to 0, which then passed
        // the "fits in the buffer" guard and reached reserve() as an uncaught
        // length_error. Every dim is checked, the product is checked, and the
        // result is checked against the bytes the LISTING says are there - so a
        // truncated member is refused in the scan and never promised.
        uint64_t n = 1;
        bool sane = true;
        for (int64_t d : H.shape) {
            if (d < 0) { sane = false; break; }
            if (d != 0 && n > UINT64_MAX / (uint64_t)d) { sane = false; break; }
            n *= (uint64_t)d;
        }
        uint64_t payload = 0;
        if (sane && H.esize > 0) {
            if (n > (UINT64_MAX - H.dataOff) / (uint64_t)H.esize) sane = false;
            else payload = n * (uint64_t)H.esize;
        }
        if (!sane || H.dataOff + payload > f.usize) {
            m.role = NpzMember::RBad;
            m.becomes = "not an image: truncated or impossible";
            m.why = "shape " + m.shapeText + " needs more bytes than the member holds";
            out.push_back(std::move(m));
            continue;
        }
        // The values live at the far end of the member, and only two roles ever
        // need them (metadata and axis candidates - never an image). Whoever
        // produced these facts already decided that, by the ONE rule in
        // nz::wantsValues, so this reads what is here and never reaches for
        // more: over a link there is nothing more to reach for.
        const bool haveVals = f.whole && f.bytes.size() >= H.dataOff + payload;
        if (H.esize == 0) {                       // strings, object arrays, ...
            m.role = NpzMember::RMeta;
            m.becomes = "metadata";
            m.why = "dtype " + H.descr + " is not pixels";
            if (f.whole) {
                m.text = npzTextValue(f.bytes, H);
                // an ARRAY of strings is not its first element: say which one
                // this is rather than passing element 0 off as the whole thing
                if (!m.text.empty() && n > 1)
                    m.text = "\"" + m.text + "\" (first of " + std::to_string(n) + ")";
                else if (!m.text.empty())
                    m.text = "\"" + m.text + "\"";
            }
            out.push_back(std::move(m));
            continue;
        }
        if (H.shape.empty()) {                    // a 0-D scalar is a number, not a picture
            m.role = NpzMember::RMeta;
            m.becomes = "metadata";
            m.why = "a scalar is not pixels";
            if (haveVals) m.text = fmtExact(npyElem(f.bytes, H, 0));
            out.push_back(std::move(m));
            continue;
        }
        if (H.shape.size() == 1) {                // THE defect: (N,) used to be H=1,W=N
            m.role = NpzMember::RAxis;
            m.becomes = "metadata";               // upgraded to "x axis" when a
            m.why = "a 1-D array is not pixels";  // stack of the same length opens
            // An axis has one value per frame, and a served stack tops out at
            // 2^20 frames - so a longer 1-D member cannot be one whatever else
            // is true of it, and is not worth carrying or inflating to find
            // out. The ceiling used to be 2^24 here and nz::INLINE_MAX_ELEMS is
            // 2^20; docs/features/remote/remote-reader-design.md §10.2 tightened it deliberately
            // when the rule was shared, and what changes on screen is the
            // wording of members that were called axis candidates and could
            // never have been promoted.
            if (n > nz::INLINE_MAX_ELEMS) {
                m.role = NpzMember::RMeta;
                m.why = "a 1-D array of " + std::to_string(n) + " values is not a frame axis";
            } else if (haveVals) {
                m.vals.reserve((size_t)n);
                for (uint64_t k = 0; k < n; k++)
                    m.vals.push_back(npyElem(f.bytes, H, (size_t)k));
            }
            out.push_back(std::move(m));
            continue;
        }
        std::vector<int64_t> shape = H.shape, strides(shape.size());
        if (H.fortran) { int64_t s = 1; for (size_t k = 0; k < shape.size(); k++) { strides[k] = s; s *= shape[k]; } }
        else           { int64_t s = 1; for (int k = (int)shape.size() - 1; k >= 0; k--) { strides[k] = s; s *= shape[k]; } }
        std::string note, lerr;
        int64_t F, sf, Hh, Ww, Cc, sh, sw, sc;
        // NR_NATIVE: the picker predicts what an Open will do, and an Open of a
        // member has no re-read declaration behind it yet (§3.3 restates a doc
        // that is already open, from the Inspector).
        if (!npyLayout(shape, strides, NR_NATIVE, F, sf, Hh, Ww, Cc, sh, sw, sc, note, lerr)) {
            // Named in one line, not merely counted: "not opened" tells a reader
            // nothing, and this member is the one that used to become a picture
            // by having its leading axes quietly thrown away.
            m.role = H.shape.size() > 4 ? NpzMember::RAmbig : NpzMember::RBad;
            m.becomes = H.shape.size() > 4
                            ? "not a native form: native reads " + std::string(NPY_NATIVE_FORMS)
                            : "not an image: " + lerr;
            m.why = lerr;
            out.push_back(std::move(m));
            continue;
        }
        m.role = NpzMember::RImage;
        m.frames = (int)F;
        m.w = (int)Ww; m.h = (int)Hh; m.ch = (int)Cc;
        m.selected = true;                       // pixels are what an Open is for
        m.becomes = F > 1 ? "stack of " + std::to_string((int)F) + " frames" : "frame";
        out.push_back(std::move(m));
    }
    return out;
}

// The local carrier: the facts come out of the zip in front of us.
static std::vector<NpzMember> npzScan(const std::vector<uint8_t>& zip,
                                      const std::vector<NpzEntry>& entries) {
    return npzClassify(nz::readFacts(zip, entries));
}

// WHAT AN .npz OPEN IS GOING TO DO, decided from the container alone - the
// reading (§4.11.1's `__viewer` mark or the plain members), what the members
// are, and whether ONE of them is the answer with no question asked. Cheap: a
// zip directory plus the members' headers, never their pixels.
//
// It exists as a value because TWO threads ask it (issue #232 stage 2). The
// open worker asks it to find the one member worth inflating and decoding
// before the UI thread lands anything; loadNpz asks it for the same decision it
// has always made. One answer, asked twice, rather than a worker guessing which
// member the landing will want - a worker that guessed wrong would decode twice
// and put the first member's pixels under the second one's name.
struct NpzPlan {
    bool container = false;          // the viewer container reading, not members
    std::vector<NpzMember> mem;      // every member, classified
    int images = 0;                  // ...how many of them are image-shaped
    int axes = 0;                    // ...and how many 1-D keys could be an axis
    std::string member;              // the ONE member to open, or "" - see below
};
static void npzPlanOf(const std::vector<uint8_t>& zip, const std::vector<NpzEntry>& entries,
                      const std::string& onlyMember, NpzPlan& P) {
    if (nz::hasContainerMark(entries)) { P.container = true; return; }
    P.mem = npzScan(zip, entries);
    if (P.mem.empty()) return;
    if (!onlyMember.empty()) {
        // A session line, or a §3.3 re-read: the member is named and there is
        // nothing to decide. A named member that is not an image is left to
        // loadNpz to refuse, by name and with the reason - so `member` stays
        // empty and nothing is decoded for it.
        for (const auto& m : P.mem)
            if (m.name == onlyMember && m.role == NpzMember::RImage) P.member = m.name;
        return;
    }
    for (const auto& m : P.mem) if (m.role == NpzMember::RImage) P.images++;
    // An axis CANDIDATE is a 1-D numeric member exactly as long as some image
    // member's frame count. Anything else 1-D stays metadata - and either way
    // it is never pixels.
    for (const auto& m : P.mem) {
        if (m.role != NpzMember::RAxis || m.vals.empty()) continue;
        for (const auto& im : P.mem)
            if (im.role == NpzMember::RImage && im.frames > 1 &&
                (size_t)im.frames == m.vals.size()) { P.axes++; break; }
    }
    // ONE image and nothing to decide: that member, no dialog. Everything else
    // - none, or several, or a key that could be an axis - is a QUESTION, and a
    // question is the UI thread's to ask, so nothing is pre-decoded for it.
    if (P.images == 1 && P.axes == 0)
        for (const auto& m : P.mem)
            if (m.role == NpzMember::RImage) { P.member = m.name; return; }
}

// Open ONE image-shaped member: the stack (or the frame) it makes, tagged with
// the array name so a session can come back to exactly this member.
// zipStat is the CALLER's stat of the zip, taken BEFORE its bytes were read:
// the multi-second member decode below is exactly the window an overwrite
// would exploit, and identity-before-bytes binds the OLD tuple to the OLD
// pixels - the safe direction (§6.2). Required, not defaulted: a zero stat
// would silently keep the member out of the registry.
//
// `pre`, when given, is the inflate AND the decode a worker already did for
// THIS member (issue #232 stage 2). The zip is then never touched here.
static std::string npzOpenMember(const std::string& path, const std::vector<uint8_t>& zip,
                                 const NpzEntry& e, const std::string& arrayName,
                                 int npyRead /*NR_NATIVE = 0*/,
                                 const FrameSource& zipStat,
                                 OpenDecoded* pre = nullptr) {
    std::vector<uint8_t> member;
    std::string mErr;
    if (!pre && !npzExtract(zip, e, member, mErr)) return mErr;
    size_t before = app.images.size();
    std::string lErr = loadNpyBuffer(member, path, baseName(path) + ":" + arrayName, npyRead,
                                     false, pre);
    if (!lErr.empty()) return lErr;
    const uint64_t materializedRunId = app.nextMaterializedRunId++;
    for (size_t k = before; k < app.images.size(); k++) {
        app.images[k]->src->member = arrayName;   // identity for session restore
        app.images[k]->src->materializedIssuer = remote::KeyedRef::FromNpz;
        app.images[k]->materializedRunId = materializedRunId;
        // Watch baseline (§2.1): the npz FILE is the local file these pixels
        // came from - src->path already names it; member keeps members
        // distinct in the registry tuple (§6.2). Identity is complete only
        // HERE (loadNpyBuffer knows no member name), so this is where the
        // member either joins a resident source or registers its own.
        // (Measured before registering: addImage inside loadNpyBuffer ran
        // computeMinMax while the source was still private.)
        app.images[k]->src->mtime = zipStat.mtime;   // the PRE-read stat:
        app.images[k]->src->fsize = zipStat.fsize;   // identity binds those bytes
        shareOrRegisterSource(*app.images[k]);
    }
    return {};
}

// Members that are not pixels, kept against the FILE so the Inspector can show
// them beside the frame that did open (docs/features/adapters/npz-design.md §4 item 3 - metadata
// は Inspector の Image 節に、開いた frame の隣。専用パネルは作らない).
static void npzRememberMeta(const std::string& path, const std::vector<NpzMember>& mem) {
    std::vector<std::pair<std::string, std::string>> items;
    for (const auto& m : mem) {
        if (m.role == NpzMember::RImage) continue;
        std::string v = m.text;
        if (v.empty() && m.role == NpzMember::RAxis)
            v = std::to_string(m.vals.size()) + " value(s)";
        items.emplace_back(m.name, m.shapeText + "  " + m.dtype + (v.empty() ? "" : "  = " + v));
    }
    for (auto& e : app.npzMeta)
        if (e.path == path) { e.items = std::move(items); return; }
    if (!items.empty()) app.npzMeta.push_back({ path, std::move(items) });
}

// What opened and what did not, BY NAME, in one line. Never silent in either
// direction: "3 member(s) skipped" without their names is how the one-pixel-tall
// exposure vector went unnoticed for as long as it did.
static std::string npzSummary(const std::string& path, const std::vector<NpzMember>& mem,
                              const std::vector<std::string>& openedNames,
                              int stacks, int stackFrames, int loneFrames,
                              const std::string& axisNote) {
    std::string s = baseName(path) + ": ";
    if (stacks || loneFrames) {
        s += "opened ";
        if (stacks) s += std::to_string(stacks) + " stack" + (stacks > 1 ? "s" : "") +
                         " (" + std::to_string(stackFrames) + " frames)";
        if (stacks && loneFrames) s += " + ";
        if (loneFrames) s += std::to_string(loneFrames) + " frame" + (loneFrames > 1 ? "s" : "");
    } else s += "opened nothing";
    if (!axisNote.empty()) s += ", " + axisNote;
    std::string notImg, notSel;
    int nNotImg = 0, nNotSel = 0;
    for (const auto& m : mem) {
        bool wasOpened = false;
        for (const auto& o : openedNames) if (o == m.name) { wasOpened = true; break; }
        if (wasOpened) continue;
        if (m.role == NpzMember::RImage) {
            nNotSel++;
            if (!notSel.empty()) notSel += ", ";
            notSel += m.name + " " + m.shapeText;
        } else {
            nNotImg++;
            if (!notImg.empty()) notImg += ", ";
            notImg += m.name + " " + m.shapeText + " -> " + m.becomes;
        }
    }
    if (nNotImg) s += ", " + std::to_string(nNotImg) + " member(s) not images: " + notImg;
    if (nNotSel) s += ", " + std::to_string(nNotSel) + " image member(s) not opened: " + notSel;
    return s;
}

// ---- the viewer container: an npz that declares its own layers ---------------
// docs/features/adapters/input-adapters.md §4.11. This is the ONE npz that does not have to be
// guessed at: the reserved members name the layer of every node, so the file
// answers the question §1 says a file normally cannot answer about itself.
//
// The discriminator is `__viewer` and nothing else (§4.11.1). Without it the
// file is an ordinary npz and the shape classifier owns it exactly as before -
// the two readings never overlap, so docs/features/adapters/npz-design.md §2.5's human-written form is
// untouched by anything here.
// The NPZ and stream forms carry the same unreleased typed contract. A current
// writer names generation 3 for every result and a current reader accepts
// exactly that generation before reading any node or pixel declaration.
static std::string viewerNpzVersionError(int version) {
    if (vns::acceptsCarrierVersion(version)) return {};
    char b[192];
    snprintf(b, sizeof b, "__viewer %d: this viewer reads exactly carrier version %d "
                          "- reserved member meanings cannot be mixed across generations",
             version, vns::CARRIER_VERSION);
    return b;
}
static std::string readerFileOf(const std::string& spec);   // fwd (§4.12, below)
static std::string readerFuncOf(const std::string& spec);
static std::string readerFor(const std::string& path);      // fwd (session.inc)
// (the defaults live HERE, on the first declaration: sequence.inc's definition
// is below two call sites that rely on them)
static int seqIdOfFirstFramePath(const std::string& path, int preferBatch = 0,
                                 const std::vector<int>* taken = nullptr,
                                 const std::string& member = std::string());  // fwd (sequence.inc)
static std::vector<std::string> findSequenceSiblings(const std::string& path,
                                                     std::string& patternOut);  // fwd
static std::string loadNpz(const std::string& path,
                           const std::string& onlyMember = "",
                           int npyRead = 0 /*NR_NATIVE*/,
                           const std::string& readerSpec = std::string(),
                           const std::string& origin = std::string(),
                           bool reuseExisting = true,
                           OpenPre* pre = nullptr);          // fwd (below)
static std::string loadNpy(const std::string& path, int npyRead = 0 /*NR_NATIVE*/,
                           OpenPre* pre = nullptr);          // fwd (below)
static std::string loadImageFile(const std::string& path,
                                 const std::string& onlyMember = "",
                                 OpenPre* pre = nullptr);    // fwd (below)
static std::unique_ptr<ImageDoc> decodeImageFileFrame(const std::string& path,
                                                      std::string& errOut);  // fwd (below)

struct VnzNode {
    std::string layer;                 // "frame" "stack" "series" "batch" "analysisset"
    int parent = -1;
    std::string name, note, cfa, layout;
    std::string role;                  // set child: the role it plays (ras §4)
    std::string refsJson;              // set node: the __refs_<i> JSON, verbatim
    bool hasPixels = false;
    size_t pixelEntry = 0;
    std::vector<double> condVals, tsVals, range;
    std::vector<int64_t> rangeShape;
    std::string condName, condUnit, tsName, tsUnit;
    bool hasCond = false, hasTs = false;
    // A STACK's covariates (#314, input-adapters.md §4.5): quantities
    // OBSERVED per frame while the setting stayed the same (temperature,
    // illuminance drift) - never a setting that changed, which is a series.
    // __covariates_values_<i> is (F,) for one or (F, K) for K, with
    // __covariates_name_<i> / _unit_<i> a 0-D string for one and a K-long
    // string array for K. Kept AS DECLARED (covVals in storage order,
    // covFortran says which); vnzCovariates turns them into one per column,
    // or says why it cannot. Each one becomes a named x axis of the stack and
    // nothing else: no statistic and no stack identity reads them.
    std::vector<double> covVals;
    std::vector<int64_t> covShape;
    bool covFortran = false, hasCov = false;
    std::vector<std::string> covNames, covUnits;
    // filled while building
    int seqId = 0, seriesId = 0, docFirst = -1, docCount = 0, memberSeen = 0;
};

// Turn a typed node into the decoder reading that implements its declared
// axes.  This is not the loose-.npy heuristic: an empty layout still means
// Frame/HWC or Stack/FHWC because the layer is already known.  Validation is
// shared with viewer-serve through vstream.h.
static bool vnzPixelRead(const VnzNode& v, const std::vector<int64_t>& shape,
                         int& read, std::string& err) {
    vns::TreeNode t;
    t.layer = v.layer;
    t.parent = v.parent;
    t.layout = v.layout;
    vns::PixelAxes a;
    err = vns::pixelAxes(t, shape, a);
    if (!err.empty()) return false;
    if (v.layout == "CHW") read = NR_CHW;
    else if (v.layout == "FCHW") read = NR_FCHW;
    else if (v.layer == "stack") read = NR_STACK;
    else if (shape.size() == 3) read = NR_HWC;
    else read = NR_NATIVE;                 // Frame (H,W)
    return true;
}

// Only a loose .npy can be opened again under another axis declaration.  A
// Viewer-NPZ / Reader document may retain the child array's npyShape so the
// Inspector can truthfully say how it was read, but its path names the
// container/origin rather than that child.  Re-running the loose-npy door
// would therefore lose member/key identity (or create an unrelated document).
// Keep the factual "read as" line and suppress only the re-read affordance.
static bool npyReReadAvailable(const FrameSource& s) {
    if (s.npyShape.empty()) return false;
    if (!s.remoteKey.empty()) return false;
    return !s.viewerMaterialized;
}

// How one RESERVED member's bytes are got. Two carriers since issue #217: the
// zip in this process, and the MSG_NPZ_SCAN reply in which a peer sent every
// reserved member verbatim (they are words, numbers and short vectors - the
// declaration, never the pixels). The reader of the declaration is ONE, so a
// container opened over a link and the same file opened off this disk cannot
// build two different trees (docs/features/remote/remote-reader-design.md §10.2).
using VnzMemberFetch = std::function<bool(const std::string& name,
                                          std::vector<uint8_t>& out, std::string& err)>;

// One reserved member, by name. Everything the container says about itself is
// small (a word, a number, a vector) except the pixels, which are handed to the
// same decoder a plain member uses rather than being re-implemented here.
static bool vnzRead(const VnzMemberFetch& mem,
                    const std::map<std::string, size_t>& byName, const std::string& name,
                    std::vector<uint8_t>& buf, NpyHead& H, std::string& err) {
    auto it = byName.find(name);
    if (it == byName.end()) { err = "missing member " + name; return false; }
    if (!mem(name, buf, err)) return false;
    if (!npyPeekHeader(buf, H, err)) { err = name + ": " + err; return false; }
    return true;
}

static std::string vnzStr(const VnzMemberFetch& mem,
                          const std::map<std::string, size_t>& byName, const std::string& name,
                          bool full = false) {
    std::vector<uint8_t> buf; NpyHead H; std::string e;
    if (!vnzRead(mem, byName, name, buf, H, e)) return {};
    return npzTextValue(buf, H, full ? 0 : 120);
}

static bool vnzNum(const VnzMemberFetch& mem,
                   const std::map<std::string, size_t>& byName, const std::string& name,
                   double& out, std::string& err) {
    std::vector<uint8_t> buf; NpyHead H;
    if (!vnzRead(mem, byName, name, buf, H, err)) return false;
    if (H.esize == 0) { err = name + " is not a number"; return false; }
    out = npyElem(buf, H, 0);
    return true;
}

static bool vnzVec(const VnzMemberFetch& mem,
                   const std::map<std::string, size_t>& byName, const std::string& name,
                   std::vector<double>& out, std::vector<int64_t>& shape, std::string& err,
                   bool* fortran = nullptr) {
    std::vector<uint8_t> buf; NpyHead H;
    if (!vnzRead(mem, byName, name, buf, H, err)) return false;
    if (H.esize == 0) { err = name + " is not numeric"; return false; }
    size_t n = 1;
    for (int64_t d : H.shape) {
        if (d < 0 || (d && n > (size_t)-1 / (size_t)d)) { err = name + " has an impossible shape"; return false; }
        n *= (size_t)d;
    }
    if (H.dataOff + n * (size_t)H.esize > buf.size()) { err = name + " is truncated"; return false; }
    out.clear();
    out.reserve(n);
    // Values at FULL precision: conditions and timestamps are DATA and are
    // plotted and exported, so they never pass through float on the way in.
    for (size_t i = 0; i < n; i++) out.push_back(npyElem(buf, H, i));
    shape = H.shape;
    if (fortran) *fortran = H.fortran;
    return true;
}

// A string member as a LIST: a 0-D string is one element, a 1-D string array
// is its elements in order (#314: one name per covariate column). false = no
// such member, or not a string of rank 0 / 1.
static bool vnzStrs(const VnzMemberFetch& mem,
                    const std::map<std::string, size_t>& byName, const std::string& name,
                    std::vector<std::string>& out) {
    out.clear();
    std::vector<uint8_t> buf; NpyHead H; std::string e;
    if (!byName.count(name) || !vnzRead(mem, byName, name, buf, H, e)) return false;
    if (H.code.empty() || (H.code[0] != 'U' && H.code[0] != 'S') || H.shape.size() > 1)
        return false;
    size_t item = 0;
    for (size_t i = 1; i < H.code.size(); i++)
        if (H.code[i] >= '0' && H.code[i] <= '9') item = item * 10 + (size_t)(H.code[i] - '0');
    if (H.code[0] == 'U') item *= 4;
    const size_t n = H.shape.empty() ? 1 : (size_t)std::max<int64_t>(H.shape[0], 0);
    for (size_t k = 0; k < n; k++) {
        if (k && !item) break;
        NpyHead Hk = H;
        Hk.dataOff = H.dataOff + k * item;
        if (Hk.dataOff > buf.size()) break;
        out.push_back(npzTextValue(buf, Hk));
    }
    return true;
}

// One named column per declared covariate, each `frames` long - or the
// sentence saying why these covariates cannot be applied (the caller notes it
// on the frames and applies none of them).
struct VnzCovariate { std::string name, unit; std::vector<double> vals; };
static std::string vnzCovariates(const VnzNode& v, int i, int64_t frames,
                                 std::vector<VnzCovariate>& out) {
    out.clear();
    const int64_t K = v.covShape.size() == 2 ? v.covShape[1] : 1;
    const int64_t R = v.covShape.size() == 2 && v.covShape[0] >= 0 ? v.covShape[0]
                    : K > 0 ? (int64_t)v.covVals.size() / K : 0;
    char b[256];
    if (K < 1 || R * K != (int64_t)v.covVals.size()) {
        snprintf(b, sizeof b, "__covariates_values_%d: %lld value(s) do not fill its "
                              "declared shape", i, (long long)v.covVals.size());
        return b;
    }
    if (R != frames) {
        snprintf(b, sizeof b, "__covariates_values_%d has %lld row(s) but the stack has "
                              "%lld frame(s) - one row per frame, and a partial mapping "
                              "would lie about the rest", i, (long long)R, (long long)frames);
        return b;
    }
    auto count = [&](const std::vector<std::string>& l, const char* key) -> std::string {
        if ((int64_t)l.size() == K) return std::string();
        char c[192];
        snprintf(c, sizeof c, "__covariates_%s_%d names %d covariate(s) for %lld value "
                              "column(s)", key, i, (int)l.size(), (long long)K);
        return c;
    };
    std::string e = count(v.covNames, "name");
    if (e.empty() && !v.covUnits.empty()) e = count(v.covUnits, "unit");
    if (!e.empty()) return e;
    for (int64_t k = 0; k < K; k++) {
        VnzCovariate c;
        c.name = v.covNames[(size_t)k];
        c.unit = v.covUnits.empty() ? std::string() : v.covUnits[(size_t)k];
        c.vals.reserve((size_t)R);
        for (int64_t r = 0; r < R; r++)
            c.vals.push_back(v.covVals[(size_t)(v.covFortran ? k * R + r : r * K + k)]);
        out.push_back(std::move(c));
    }
    return std::string();
}

static int vnzCfaPattern(const std::string& cfa, int& kind) {
    std::string p = cfa;
    kind = 1;
    if (p.compare(0, 5, "quad:") == 0) { kind = 2; p = p.substr(5); }
    for (int i = 0; i < 4; i++) if (p == CFA_PATTERNS[i]) return i;
    kind = 0;
    return -1;
}

// ---- the set members (docs/features/adapters/reader-analysisset.md §4) ------------------------
// __role_<i> is a role name: identifier-shaped, the same charset that lets a
// session line be split on whitespace (ras §1.2).
static bool vnzRoleName(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_'))
            return false;
    return true;
}

// One JSON string out of __refs_<i>, unescaped for real: json.dumps escapes
// quotes, backslashes (every Windows path has them) and, under ensure_ascii,
// anything non-ASCII as \uXXXX with surrogate pairs - and a ref's PATH must
// come out byte-exact, not display-approximate, because it is resolved against
// the filesystem. This is why npzTextValue (display, capped, escapes left
// alone) cannot serve here.
static bool vnzJsonString(const std::string& s, size_t& p, std::string& out,
                          std::string& err) {
    auto utf8 = [&](uint32_t c) {
        if (c < 0x80) out += (char)c;
        else if (c < 0x800) { out += (char)(0xc0 | (c >> 6));
                              out += (char)(0x80 | (c & 0x3f)); }
        else if (c < 0x10000) { out += (char)(0xe0 | (c >> 12));
                                out += (char)(0x80 | ((c >> 6) & 0x3f));
                                out += (char)(0x80 | (c & 0x3f)); }
        else { out += (char)(0xf0 | (c >> 18));
               out += (char)(0x80 | ((c >> 12) & 0x3f));
               out += (char)(0x80 | ((c >> 6) & 0x3f));
               out += (char)(0x80 | (c & 0x3f)); }
    };
    auto hex4 = [&](uint32_t& v) -> bool {
        if (p + 4 > s.size()) return false;
        v = 0;
        for (int k = 0; k < 4; k++) {
            char h = s[p++];
            v <<= 4;
            if (h >= '0' && h <= '9') v |= (uint32_t)(h - '0');
            else if (h >= 'a' && h <= 'f') v |= (uint32_t)(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') v |= (uint32_t)(h - 'A' + 10);
            else return false;
        }
        return true;
    };
    if (p >= s.size() || s[p] != '"') { err = "expected a string"; return false; }
    p++;
    out.clear();
    while (p < s.size() && s[p] != '"') {
        char c = s[p];
        if (c != '\\') { out += c; p++; continue; }
        if (++p >= s.size()) { err = "truncated escape"; return false; }
        char e = s[p++];
        switch (e) {
        case '"':  out += '"';  break;
        case '\\': out += '\\'; break;
        case '/':  out += '/';  break;
        case 'b':  out += '\b'; break;
        case 'f':  out += '\f'; break;
        case 'n':  out += '\n'; break;
        case 'r':  out += '\r'; break;
        case 't':  out += '\t'; break;
        case 'u': {
            uint32_t v = 0;
            if (!hex4(v)) { err = "bad \\u escape"; return false; }
            if (v >= 0xD800 && v < 0xDC00 && p + 6 <= s.size() &&
                s[p] == '\\' && s[p + 1] == 'u') {
                p += 2;
                uint32_t lo = 0;
                if (!hex4(lo)) { err = "bad \\u escape"; return false; }
                v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00);
            }
            utf8(v);
            break;
        }
        default: err = "unknown escape"; return false;
        }
    }
    if (p >= s.size()) { err = "unterminated string"; return false; }
    p++;
    return true;
}

// __refs_<i>: {"dark": {"path": "...", "member": ""}, "bias": {"node": 3}} -
// KEY ORDER KEPT, because declaration order is display order (ras §4). A
// {"node": k} entry binds a node this same container carries: how one instance
// placed in two roles (or in the batch members AND a role) travels once.
// Unknown keys inside a ref are skipped, the additive-member rule.
struct VnzRef { std::string role, path, member; int node = -1; };
static bool vnzParseRefs(const std::string& js, std::vector<VnzRef>& out,
                         std::string& err) {
    size_t p = 0;
    auto ws = [&]() {
        while (p < js.size() && (js[p] == ' ' || js[p] == '\t' ||
                                 js[p] == '\n' || js[p] == '\r'))
            p++;
    };
    ws();
    if (p >= js.size() || js[p] != '{') { err = "refs is not a JSON object"; return false; }
    p++; ws();
    if (p < js.size() && js[p] == '}') return true;
    while (true) {
        VnzRef R;
        if (!vnzJsonString(js, p, R.role, err)) return false;
        ws();
        if (p >= js.size() || js[p] != ':') { err = "expected ':'"; return false; }
        p++; ws();
        if (p >= js.size() || js[p] != '{') { err = "a ref is an object"; return false; }
        p++; ws();
        bool sawPath = false, sawNode = false;
        if (p < js.size() && js[p] == '}') {
            p++;
        } else while (true) {
            std::string k;
            if (!vnzJsonString(js, p, k, err)) return false;
            ws();
            if (p >= js.size() || js[p] != ':') { err = "expected ':'"; return false; }
            p++; ws();
            if (p < js.size() && js[p] == '"') {
                std::string v;
                if (!vnzJsonString(js, p, v, err)) return false;
                if (k == "path") { R.path = v; sawPath = true; }
                else if (k == "member") R.member = v;
            } else {
                size_t q = p;
                while (q < js.size() && (js[q] == '-' || js[q] == '+' || js[q] == '.' ||
                                         (js[q] >= '0' && js[q] <= '9') ||
                                         (js[q] >= 'a' && js[q] <= 'z')))
                    q++;
                if (q == p) { err = "expected a value"; return false; }
                if (k == "node") { R.node = atoi(js.substr(p, q - p).c_str()); sawNode = true; }
                p = q;
            }
            ws();
            if (p < js.size() && js[p] == ',') { p++; ws(); continue; }
            if (p < js.size() && js[p] == '}') { p++; break; }
            err = "expected ',' or '}'";
            return false;
        }
        if (!sawPath && !sawNode) {
            err = "ref \"" + R.role + "\" names neither a path nor a node";
            return false;
        }
        out.push_back(std::move(R));
        ws();
        if (p < js.size() && js[p] == ',') { p++; ws(); continue; }
        if (p < js.size() && js[p] == '}') return true;
        err = "expected ',' or '}'";
        return false;
    }
}

// What a set-bearing container must hold, shared by BOTH carriers (npz and
// stream - the reader route arrives down the pipe, so a check living only on
// the npz side would not guard the door most sets come through). A malformed
// set is refused whole, by the member at fault, BEFORE anything lands: a
// half-built set would be a binding record nobody declared.
// The STRUCTURE a node tree must have before anything indexes into it: every
// node names a layer this build knows, node 0 is the root, and every other node
// names a parent that came BEFORE it (depth first). Nothing below may be
// skipped, because everything after this walks the tree by index.
//
// ONE function, called by BOTH carriers. The npz gate has always checked this
// inline; the stream gate did not - it took `parent` from atoi() and passed it
// straight on, so `parent 1 999999` in a .vstream reached vnzCheckSets, which
// guards only `>= 0`, and indexed out of bounds. A .vstream is a CACHE that
// outlives the process: truncation and corruption are things it will meet, not
// things it might. Two carriers of one format that check different amounts is
// the defect #71 named ("a second copy is a copy that drifts") wearing a
// validator's clothes.
// The sentences moved to core/vstream.h when the PEER gained a reason to say
// them (issue #180): a reader now runs on the far end and what it wrote is
// checked there, before a key for it is ever handed back. This projection is
// what keeps that one implementation - a tree is a layer and a parent, and
// everything else a VnzNode carries is about what the node HOLDS.
static std::vector<vns::TreeNode> vnzTreeProjection(const std::vector<VnzNode>& nodes) {
    std::vector<vns::TreeNode> t(nodes.size());
    for (size_t i = 0; i < nodes.size(); i++) {
        t[i].layer = nodes[i].layer;
        t[i].parent = nodes[i].parent;
        t[i].layout = nodes[i].layout;
    }
    return t;
}

static std::string vnzCheckTree(const std::vector<VnzNode>& nodes, int n) {
    return vns::checkTree(vnzTreeProjection(nodes), n);
}

static std::string vnzCheckSets(const std::vector<VnzNode>& nodes, int n) {
    for (int i = 0; i < n; i++) {
        const VnzNode& v = nodes[(size_t)i];
        const std::string si = std::to_string(i);
        if (v.layer == "analysisset") {
            if (v.parent >= (int)nodes.size())
                return "node " + si + "'s parent is " + std::to_string(v.parent) +
                       ": there are only " + std::to_string(nodes.size()) + " nodes";
            if (v.parent >= 0 && nodes[(size_t)v.parent].layer != "batch")
                return "node " + si + " is an analysisset inside a " +
                       nodes[(size_t)v.parent].layer + ": a set is a node of a "
                       "batch, or the whole return value (docs/features/adapters/reader-analysisset.md §1.4)";
            if (v.hasPixels)
                return "__pixels_" + si + " on an analysisset: a set has no "
                       "pixels - it binds members, it does not contain them";
        }
        const bool underSet = v.parent >= 0 &&
                              nodes[(size_t)v.parent].layer == "analysisset";
        if (underSet && v.layer != "frame" && v.layer != "stack" && v.layer != "series")
            return "node " + si + " is a " + v.layer + " inside an analysisset: "
                   "a role holds a frame, a stack or a series (a set does not nest)";
        if (underSet && v.role.empty())
            return "node " + si + " is a child of an analysisset but plays no "
                   "__role_" + si + ": a set's children are its inline role members";
        if (!v.role.empty() && !underSet)
            return "__role_" + si + ": only a child of an analysisset plays a role";
        if (!v.role.empty() && !vnzRoleName(v.role))
            return "__role_" + si + " is \"" + v.role + "\": a role name is "
                   "[A-Za-z0-9_]+ (docs/features/adapters/reader-analysisset.md §1.2)";
        if (!v.refsJson.empty() && v.layer != "analysisset")
            return "__refs_" + si + " on a " + v.layer + ": refs belong to the set node";
    }
    return {};
}

// Build the layers a container declares. Refusals name the member at fault:
// stage 6's rule is that a malformed container says WHAT is wrong, and "this
// npz is invalid" would send the reader back to a hex editor.
// `origin` is the file the USER opened, which is not always the file these bytes
// came out of: when a reader produced this container, the bytes live in the
// cache under a hash. Everything the user sees or that identifies these pixels
// later - the batch name, the frame labels, FrameSource::path, the key the
// reader memory and Watch are looked up under - names `origin`. Getting this
// wrong labelled every frame with a hash and left the Inspector's own reader row
// unable to find the reader that had just run.
// How the build phase gets one node's pixels. The tree, the names, the axes and
// the layer rules are the same whether the container arrived as an npz or down a
// pipe; only the fetch differs, and it differs in exactly one line. Passing it in
// is what keeps there from being two copies of the layer rules to drift apart.
using VnzFetch = std::function<bool(int i, const VnzNode& v,
                                    std::vector<uint8_t>& out, std::string& err)>;
// Header-only shape facts for every pixel member. The local carrier gets these
// from nz::readFacts' bounded prefix inflate; the remote carrier gets the same
// Fact bytes from SCAN. Keeping it separate from VnzFetch lets every node be
// validated before the first potentially large pixel member is materialised.
using VnzHeadFetch = std::function<bool(int i, const VnzNode& v,
                                        std::vector<int64_t>& shape, std::string& err)>;
using VnzPreflight = std::function<std::string(const std::vector<VnzNode>& nodes, int n)>;
// ---- a container's pixels, already read and decoded (issue #232 stage 2) -----
// One entry per NODE of the tree: what its .npy header said, which §3.3 reading
// that resolved to, and its frames as documents. Handed to vnzBuild in place of
// the VnzFetch, so the landing walks the tree doing nothing but landing.
//
// It exists for the reader's cache file. `readerFinish` used to call
// loadViewerStream on the UI THREAD after the child exited - 452 ms measured on
// a 480 MB stream, 746 ms on 768 MB, and 592 ms even when the reader was not
// re-run at all because the cache was warm. That was every millisecond stage 1
// left behind (PR #234).
struct VnzPreNode {
    bool has = false;                // this node was reached by the pre-decode
    std::vector<int64_t> shape;      // the .npy header's shape, peeked
    int read = 0;                    // NR_* - what vnzPixelRead resolved
    OpenDecoded dec;                 // ...and its frames, decoded and measured
    std::string err;                 // or why not, in vnzBuild's own words
};
struct VnzPre { std::vector<VnzPreNode> pix; };   // indexed by node index
static std::string vnzBuild(std::vector<VnzNode>& nodes, int n, const std::string& origin,
                            const std::string& readerSpec, const VnzFetch& fetch,
                            const std::vector<std::pair<std::string, std::string>>& metaIn,
                            const FrameSource& originStat, bool peerPixels = false,
                            VnzPre* pre = nullptr);
// What one node's documents are called. Defined beside vnzBuild, declared here
// because the pre-decode above it has to produce the very same name.
static std::string vnzNodeLabel(const std::vector<VnzNode>& nodes, int i,
                               const std::string& origin);

// ---- the framed stream ------------------------------------------------------
// What the harness writes with --stream: a line-based header, then the pixel
// blobs raw and in the order their `pixels` lines named them. An npz cannot be
// streamed - its directory is at the END, so reading one means holding all of
// it, which is the buffer this exists to remove.
//
// Header rules are the session file's: one key per line, the value is the rest
// of the line, and a key this build does not know is skipped rather than
// refused, so an older viewer still reads what it does understand.
// The local document parser shares vstream.h's exact-generation parser with
// the peer scanner; protocol capability is checked later, at the wire boundary.
// A .npy header for a blob the stream described, written into space reserved at
// the front of the SAME buffer the bytes are read into. That is what lets the
// existing decoder be used unchanged and without a second copy of the pixels:
// the read lands directly where the decoder will look for it.
static size_t writeNpyHeaderFor(std::vector<uint8_t>& buf, const std::string& dtype,
                                const std::vector<int64_t>& shape) {
    std::string d = "{'descr': '<" + dtype + "', 'fortran_order': False, 'shape': (";
    for (size_t i = 0; i < shape.size(); i++) {
        d += std::to_string(shape[i]);
        if (i + 1 < shape.size() || shape.size() == 1) d += ",";
        if (i + 1 < shape.size()) d += " ";
    }
    d += "), }";
    size_t pre = 10;                       // magic(6) + version(2) + len(2)
    while ((pre + d.size() + 1) % 64) d += ' ';
    d += '\n';
    buf.resize(pre + d.size());
    const char magic[] = "\x93NUMPY";
    memcpy(buf.data(), magic, 6);
    buf[6] = 1; buf[7] = 0;
    uint16_t hlen = (uint16_t)d.size();
    buf[8] = (uint8_t)(hlen & 0xff);
    buf[9] = (uint8_t)(hlen >> 8);
    memcpy(buf.data() + pre, d.data(), d.size());
    return buf.size();
}

struct VnzBlob { int node = 0; std::string dtype; std::vector<int64_t> shape; uint64_t nbytes = 0; };

// The inverse of run_adapter.py's _esc(): free text came down ONE line, and the
// two line terminators - and the backslash that introduces them - were escaped
// so that it could.
//
// The header borrows the session format's rules and one of them is "the value is
// the REST OF THE LINE". That rule and a value containing a newline cannot both
// hold: the second half landed on a line of its own, where the reader met a key
// it did not know and SKIPPED it, so the note came back truncated with nothing
// said - and a note beginning with "layer" or "pixels" moved the frame itself.
// The npz carrier has no such trouble (strings ride as npy members), so this was
// one format whose two carriers disagreed about what a note IS.
//
// A backslash before ANYTHING ELSE is left alone rather than eaten. That is what
// makes this safe on the .vstream caches already on disk: a note written before
// the escape existed is still read as itself.
static std::string vnsUnescape(const std::string& s) {
    if (s.find('\\') == std::string::npos) return s;
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '\\' || i + 1 >= s.size()) { o += s[i]; continue; }
        const char c = s[i + 1];
        if      (c == 'n')  { o += '\n'; i++; }
        else if (c == 'r')  { o += '\r'; i++; }
        else if (c == '\\') { o += '\\'; i++; }
        else o += s[i];                 // not an escape this format defines
    }
    return o;
}

// The header of a framed stream, whatever is carrying it. TWO carriers now:
// the cache file this process wrote (loadViewerStream, below) and the header
// text a PEER returned verbatim when it ran the reader on its own machine
// (issue #180 - the bytes stay there, the header travels). One parser, because
// the fields it reads are what a DOCUMENT is made of - the layer, the axes, the
// unit, the note, the cfa, the range - and a reader that produced one document
// must not produce two different ones depending on which end ran it.
static std::string vnsParseHeader(std::istream& f, int& ver, std::vector<VnzNode>& nodes,
                                  int& n, std::vector<VnzBlob>& blobs,
                                  std::vector<std::pair<std::string, std::string>>& meta) {
    std::string line;
    ver = 0;
    n = -1;
    nodes.clear();
    blobs.clear();
    meta.clear();
    if (!std::getline(f, line)) return "the reader produced nothing";
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const std::string versionErr = vns::parseVersionLine(line, ver);
    if (!versionErr.empty()) return versionErr;
    auto need = [&](int i) -> VnzNode* {
        if (i < 0 || i >= n) return nullptr;
        return &nodes[(size_t)i];
    };
    bool sawEnd = false;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "end") { sawEnd = true; break; }
        size_t sp = line.find(' ');
        std::string key = sp == std::string::npos ? line : line.substr(0, sp);
        std::string rest = sp == std::string::npos ? std::string() : line.substr(sp + 1);
        if (key == "n") {
            n = atoi(rest.c_str());
            if (n <= 0 || n > 100000) return "n is " + rest + ": not a node count";
            nodes.assign((size_t)n, VnzNode{});
            continue;
        }
        if (n < 0) return "the stream declares its nodes before it describes them (n is missing)";
        size_t sp2 = rest.find(' ');
        int idx = atoi(rest.c_str());
        std::string val = sp2 == std::string::npos ? std::string() : rest.substr(sp2 + 1);
        VnzNode* v = need(idx);
        if (!v) continue;                       // a node this build does not have
        auto nums = [&](const std::string& s, std::vector<double>& out) {
            std::istringstream is(s);
            size_t cnt = 0;
            is >> cnt;
            out.clear();
            double d;
            while (out.size() < cnt && is >> d) out.push_back(d);
        };
        if      (key == "layer")  v->layer = val;
        else if (key == "parent") v->parent = atoi(val.c_str());
        else if (key == "role")   v->role = vnsUnescape(val);   // set child (ras §4)
        else if (key == "refs")   v->refsJson = val;    // set node, one JSON line
                                                        // (json.dumps emits no newline)
        // FREE TEXT: unescaped, because it came down escaped. A note holding a
        // newline used to put its second half on a line of its own, where the
        // reader met an unknown key and SKIPPED it - the note came back
        // truncated with nothing said, and a note beginning with "layer" moved
        // the frame itself (#44 F1).
        else if (key == "name")   v->name = vnsUnescape(val);
        else if (key == "note")   v->note = vnsUnescape(val);
        else if (key == "cfa")    v->cfa = vnsUnescape(val);
        else if (key == "layout") v->layout = vnsUnescape(val);
        else if (key == "range")  nums(val, v->range);
        else if (key == "timestamps") { nums(val, v->tsVals);   v->hasTs = true; }
        else if (key == "conditions") { nums(val, v->condVals); v->hasCond = true; }
        else if (key == "timestamps_name") v->tsName = vnsUnescape(val);
        else if (key == "timestamps_unit") v->tsUnit = vnsUnescape(val);
        else if (key == "conditions_name") v->condName = vnsUnescape(val);
        else if (key == "conditions_unit") v->condUnit = vnsUnescape(val);
        // covariates (#314): the .npz's (F, K) in this header's words - the
        // values line row-major F*K numbers, K on its own line, and a name /
        // unit line per column, by column index
        else if (key == "covariates") { nums(val, v->covVals); v->hasCov = true; }
        else if (key == "covariates_cols") v->covShape = { -1, std::max(1, atoi(val.c_str())) };
        else if (key == "covariates_name_at" || key == "covariates_unit_at") {
            size_t s3 = val.find(' ');
            int k = atoi(val.c_str());
            if (k >= 0 && k < 4096) {
                std::vector<std::string>& l = key == "covariates_name_at" ? v->covNames
                                                                          : v->covUnits;
                if ((int)l.size() <= k) l.resize((size_t)k + 1);
                l[(size_t)k] = s3 == std::string::npos ? std::string()
                                                       : vnsUnescape(val.substr(s3 + 1));
            }
        }
        else if (key == "meta") {
            size_t s3 = val.find(' ');
            if (s3 != std::string::npos)
                meta.emplace_back(val.substr(0, s3), val.substr(s3 + 1));
        }
        else if (key == "pixels") {
            VnzBlob b;
            b.node = idx;
            std::istringstream is(val);
            int ndim = 0;
            is >> b.dtype >> ndim;
            for (int k = 0; k < ndim; k++) { int64_t d = 0; is >> d; b.shape.push_back(d); }
            is >> b.nbytes;
            v->hasPixels = true;
            v->pixelEntry = blobs.size();
            blobs.push_back(b);
        }
        // any other key: skipped on purpose, see the header comment
    }
    if (!sawEnd) return "the stream stopped before its header ended - the reader was cut short";
    if (n < 0) return "the stream never said how many nodes it has";
    {   // the TREE first: vnzCheckSets indexes nodes[parent], so the parent has
        // to be in range before it is used as one. The npz gate does this
        // inside its read loop; this carrier had no equivalent (F2).
        std::string terr = vnzCheckTree(nodes, n);
        if (!terr.empty()) return terr;
    }
    // Pixel ownership and axes are parts of the typed node boundary. Validate
    // the whole declaration before vnzBuild creates the first document. The
    // peer scanner runs these same vns gates; in particular, duplicate blobs
    // cannot mean "last" here and "first" there.
    std::vector<vns::TreeNode> typedNodes = vnzTreeProjection(nodes);
    std::vector<int> pixelCounts((size_t)n, 0);
    for (const VnzBlob& b : blobs) {
        if (b.node < 0 || b.node >= n) return "a pixels blob names a node outside this tree";
        pixelCounts[(size_t)b.node]++;
    }
    const std::string countErr = vns::checkPixelCounts(typedNodes, n, pixelCounts);
    if (!countErr.empty()) return countErr;
    for (const VnzBlob& b : blobs) {
        vns::PixelAxes a;
        const std::string aerr = vns::pixelAxes(typedNodes[(size_t)b.node], b.shape, a);
        if (!aerr.empty()) return "node " + std::to_string(b.node) + ": " + aerr;
    }
    {   // the set structure, shared with the npz carrier (ras §4). This is the
        // door most sets arrive through - a reader's result comes down the pipe.
        std::string serr = vnzCheckSets(nodes, n);
        if (!serr.empty()) return serr;
    }
    return {};
}

// What a .vstream holds, READ AND DECODED, with nothing landed (issue #232
// stage 2). The thing a reader job hands to the UI thread.
struct VstreamPre {
    int ver = 0, n = -1;
    std::vector<VnzNode> nodes;
    std::vector<std::pair<std::string, std::string>> meta;
    VnzPre pre;
};

// The half of loadViewerStream that touches no app state: the header, then every
// blob read and turned into documents. Safe on any thread, and that is where it
// runs - inside the ReaderJob's own thread, after the child has exited and
// BEFORE done=true, so the window keeps answering through the part of a reader
// open that stage 1 could not move (PR #234's measured residual: 452 ms at
// 480 MB, 746 ms at 768 MB, and 592 ms on a cache hit, where no child runs at
// all and this is the ENTIRE cost).
//
// `cancel` is looked at between NODES and inside npyDecodeFrames between frames.
// A stopped decode returns an error and the job lands nothing.
static std::string vstreamDecode(const std::string& path, const std::string& origin,
                                 VstreamPre& P, const std::atomic<bool>* cancel = nullptr) {
    std::ifstream f(pathFromUtf8(path), std::ios::binary);
    if (!f) return "cannot open what the reader wrote: " + path;
    std::vector<VnzBlob> blobs;
    std::string herr = vnsParseHeader(f, P.ver, P.nodes, P.n, blobs, P.meta);
    if (!herr.empty()) return herr;
    if (P.n < 0) return "the stream declared no nodes";
    P.pre.pix.resize((size_t)P.n);        // resize, not assign: a VnzPreNode holds
                                          // unique_ptrs and cannot be copied
    // The blobs follow, in order, and the order is the order vnzBuild walks the
    // nodes in - which is why this loop skips exactly the layers that loop
    // skips. Only one blob is in memory at a time here as well: `member` is
    // freed at the end of each turn and what is kept is the decoded documents,
    // which are what the landing needs and what the open would have ended up
    // holding anyway.
    size_t next = 0;
    for (int i = 0; i < P.n; i++) {
        VnzNode& v = P.nodes[(size_t)i];
        if (v.layer == "batch" || v.layer == "series" || v.layer == "analysisset") continue;
        if (cancel && cancel->load()) return "stopped";
        VnzPreNode& pn = P.pre.pix[(size_t)i];
        pn.has = true;
        if (v.pixelEntry != next || v.pixelEntry >= blobs.size()) {
            pn.err = "the stream's blobs are out of order";
            break;
        }
        const VnzBlob& b = blobs[v.pixelEntry];
        std::vector<uint8_t> member;
        size_t prefix = writeNpyHeaderFor(member, b.dtype, b.shape);
        member.resize(prefix + (size_t)b.nbytes);
        f.read((char*)member.data() + prefix, (std::streamsize)b.nbytes);
        if ((uint64_t)f.gcount() != b.nbytes) {
            pn.err = "the stream ended " +
                     std::to_string(b.nbytes - (uint64_t)f.gcount()) +
                     " byte(s) short of what it declared";
            break;
        }
        next++;
        NpyHead typedHead;
        std::string e;
        if (!npyPeekHeader(member, typedHead, e)) { pn.err = e; break; }
        pn.shape = typedHead.shape;
        if (!vnzPixelRead(v, typedHead.shape, pn.read, e)) { pn.err = e; break; }
        std::string derr = npyDecodeFrames(member, origin, vnzNodeLabel(P.nodes, i, origin),
                                           pn.read, pn.dec, cancel);
        if (!derr.empty()) {
            if (derr == "stopped") return derr;   // the user's Stop, not the file's fault
            pn.err = derr;
            break;
        }
    }
    return {};
}

// ...and the landing. `pre` is a vstreamDecode another thread already did; null
// means do it here, which is the synchronous door (the selftests, and anything
// that is not a ReaderJob).
static std::string loadViewerStream(const std::string& path, const std::string& readerSpec,
                                    const std::string& origin,
                                    const FrameSource& originStat,
                                    VstreamPre* pre = nullptr) {
    VstreamPre own;
    if (!pre) {
        std::string derr = vstreamDecode(path, origin, own);
        if (!derr.empty()) return derr;
        pre = &own;
    }
    return vnzBuild(pre->nodes, pre->n, origin, readerSpec, VnzFetch{}, pre->meta,
                    originStat, false, &pre->pre);
}

// A viewer container, whatever is carrying it (docs/features/adapters/input-adapters.md §4.11).
//
// `byName` says which reserved members EXIST and, for `__pixels_<i>`, gives the
// carrier its own address for them; `mem` hands over the bytes of one; `pixels`
// hands over one node's array as a .npy buffer. Everything else - the layer
// vocabulary, the parent rules, the series/condition arithmetic, the set check,
// every refusal sentence - is below, once, for both carriers. Issue #217 split
// it this way rather than writing a remote container reader: two readers of one
// declaration is two trees for one file (#71).
// `nodesOut` / `nOut`, when given, hand the built tree back to the caller -
// which the REMOTE carrier needs and the local one does not: vnzBuild records
// docFirst / docCount per node, and that is how the full-resolution swap finds
// which documents belong to which node (open_dispatch.inc remoteTreeRefine).
// `peerPixels` says the same thing one level down: these pixels arrived
// decimated over a link, so they are not the file's bytes and must not enter
// the source registry under the file's identity tuple.
static std::string loadViewerNpz(const VnzMemberFetch& mem,
                                 const std::map<std::string, size_t>& byName, int version,
                                 const std::string& readerSpec, const std::string& origin,
                                 const FrameSource& originStat, const VnzFetch& pixels,
                                 const VnzHeadFetch& heads,
                                 std::vector<VnzNode>* nodesOut = nullptr,
                                 int* nOut = nullptr,
                                 const VnzPreflight& preflight = VnzPreflight{}) {
    const std::string versionErr = viewerNpzVersionError(version);
    if (!versionErr.empty()) return versionErr;
    std::string err;
    double nd = 0;
    if (!vnzNum(mem, byName, "__n", nd, err))
        return "not a usable container: " + err + " (a container declares __n, the node count)";
    int n = (int)nd;
    if (n <= 0 || n > 100000) return "__n is " + std::to_string(n) + ": not a node count";

    std::vector<VnzNode> ownNodes;
    std::vector<VnzNode>& nodes = nodesOut ? *nodesOut : ownNodes;
    nodes.assign((size_t)n, VnzNode{});
    if (nOut) *nOut = n;
    for (int i = 0; i < n; i++) {
        VnzNode& nd2 = nodes[(size_t)i];
        std::string si = std::to_string(i);
        if (byName.find("__layer_" + si) == byName.end())
            return "__layer_" + si + " is missing: every node declares its layer "
                   "(frame / stack / series / batch / analysisset)";
        nd2.layer = vnzStr(mem, byName, "__layer_" + si);
        if (nd2.layer != "frame" && nd2.layer != "stack" && nd2.layer != "series" &&
            nd2.layer != "batch" && nd2.layer != "analysisset")
            return "__layer_" + si + " is \"" + nd2.layer + "\": not a layer "
                   "(frame / stack / series / batch / analysisset)";
        double pv = -1;
        if (byName.count("__parent_" + si)) {
            if (!vnzNum(mem, byName, "__parent_" + si, pv, err)) return err;
        } else if (i != 0) {
            return "__parent_" + si + " is missing: a node that is not the root names its parent";
        }
        nd2.parent = (int)pv;
        if (i == 0 && nd2.parent != -1)
            return "__parent_0 is " + std::to_string(nd2.parent) + ": node 0 is the root (-1)";
        if (i != 0 && (nd2.parent < 0 || nd2.parent >= i))
            return "__parent_" + si + " is " + std::to_string(nd2.parent) +
                   ": a parent must be an earlier node (depth first, root 0)";
        nd2.name = vnzStr(mem, byName, "__name_" + si);
        nd2.note = vnzStr(mem, byName, "__note_" + si);
        nd2.cfa  = vnzStr(mem, byName, "__cfa_" + si);
        nd2.layout = vnzStr(mem, byName, "__layout_" + si);
        // the set members (ras §4). refs come back WHOLE (full=true): the JSON
        // is machine-read and a display cap would truncate a path mid-escape.
        if (byName.count("__role_" + si))
            nd2.role = vnzStr(mem, byName, "__role_" + si);
        if (byName.count("__refs_" + si))
            nd2.refsJson = vnzStr(mem, byName, "__refs_" + si, true);
        auto px = byName.find("__pixels_" + si);
        if (px != byName.end()) { nd2.hasPixels = true; nd2.pixelEntry = px->second; }
        if ((nd2.layer == "frame" || nd2.layer == "stack") && !nd2.hasPixels)
            return "__pixels_" + si + " is missing: a " + nd2.layer + " is pixels";
        if (byName.count("__range_" + si) &&
            !vnzVec(mem, byName, "__range_" + si, nd2.range, nd2.rangeShape, err))
            return err;
        for (int f = 0; f < 2; f++) {
            const char* field = f == 0 ? "timestamps" : "conditions";
            std::string base = std::string("__") + field + "_values_" + si;
            if (!byName.count(base)) continue;
            std::vector<double> vals; std::vector<int64_t> shp;
            if (!vnzVec(mem, byName, base, vals, shp, err)) return err;
            if (shp.size() != 1)
                return base + " is not a 1-D vector: one value per " +
                       (f == 0 ? "frame" : "stack");
            std::string nm = vnzStr(mem, byName, std::string("__") + field + "_name_" + si);
            std::string un = vnzStr(mem, byName, std::string("__") + field + "_unit_" + si);
            if (f == 0) { nd2.tsVals = std::move(vals); nd2.tsName = nm; nd2.tsUnit = un; nd2.hasTs = true; }
            else        { nd2.condVals = std::move(vals); nd2.condName = nm; nd2.condUnit = un; nd2.hasCond = true; }
        }
        // covariates (#314): (F,) or (F, K), names / units 0-D or (K,)
        if (byName.count("__covariates_values_" + si)) {
            const std::string base = "__covariates_values_" + si;
            if (!vnzVec(mem, byName, base, nd2.covVals, nd2.covShape, err, &nd2.covFortran))
                return err;
            if (nd2.covShape.size() != 1 && nd2.covShape.size() != 2)
                return base + " is not (F,) or (F, K): one row per frame, one column per "
                              "covariate";
            vnzStrs(mem, byName, "__covariates_name_" + si, nd2.covNames);
            vnzStrs(mem, byName, "__covariates_unit_" + si, nd2.covUnits);
            nd2.hasCov = true;
        }
    }
    // Structure, before anything is opened: a tree that cannot hold is refused
    // whole rather than half-built into the session.
    std::vector<int> kids((size_t)n, 0);
    for (int i = 1; i < n; i++) {
        const VnzNode& c = nodes[(size_t)i];
        const VnzNode& p = nodes[(size_t)c.parent];
        kids[(size_t)c.parent]++;
        if (p.layer == "frame" || p.layer == "stack")
            return "__parent_" + std::to_string(i) + " is a " + p.layer +
                   ": only a series, a batch or an analysisset holds other layers";
        if (p.layer == "series" && c.layer != "stack" && c.layer != "frame")
            return "node " + std::to_string(i) + " is a " + c.layer +
                   " inside a series: a series holds stacks or frames (§4.4)";
        if (c.layer == "batch")
            return "__layer_" + std::to_string(i) + " is a batch: a batch does not nest";
    }
    for (int i = 0; i < n; i++) {
        const VnzNode& v = nodes[(size_t)i];
        if (v.layer == "series") {
            if (!kids[(size_t)i])
                return "node " + std::to_string(i) + " is a series with no members";
            if (v.hasCond && (int)v.condVals.size() != kids[(size_t)i]) {
                char b[192];
                snprintf(b, sizeof b, "__conditions_values_%d has %d value(s) but the series "
                                      "holds %d member(s) - one condition per member, and a "
                                      "partial mapping would lie about the rest",
                         i, (int)v.condVals.size(), kids[(size_t)i]);
                return b;
            }
        }
    }

    // the set structure, shared with the stream carrier (ras §4) - refused
    // whole before anything lands, by the member at fault
    {
        std::string serr = vnzCheckSets(nodes, n);
        if (!serr.empty()) return serr;
    }
    // The complete typed pixel boundary is checked before vnzBuild creates a
    // batch, sequence or document. This is intentionally carrier-independent:
    // a local .npz, its remote SCAN facts and a reader stream cannot disagree
    // about Series having no tensor, CHW/FCHW ownership, or C=1..4. In
    // particular, a malformed later node cannot leave earlier documents behind.
    for (int i = 0; i < n; i++) {
        const VnzNode& v = nodes[(size_t)i];
        if (!v.hasPixels) continue;
        std::vector<int64_t> shape;
        std::string herr;
        if (!heads(i, v, shape, herr))
            return "__pixels_" + std::to_string(i) + ": " + herr;
        int ignoredRead = NR_NATIVE;
        if (!vnzPixelRead(v, shape, ignoredRead, herr))
            return "__pixels_" + std::to_string(i) + ": " + herr;
    }
    // Transport-specific gates that depend only on the declaration run here,
    // after it is valid but before vnzBuild creates a batch or a document.
    if (preflight) {
        const std::string perr = preflight(nodes, n);
        if (!perr.empty()) return perr;
    }

    // __meta_* is a reserved member like any other, so it comes through the
    // same carrier rather than out of a zip this function can no longer see.
    std::vector<std::pair<std::string, std::string>> meta;
    for (const auto& kv : byName) {
        if (kv.first.compare(0, 7, "__meta_") != 0) continue;
        std::vector<uint8_t> b; NpyHead H; std::string e;
        if (!vnzRead(mem, byName, kv.first, b, H, e)) continue;
        meta.emplace_back(kv.first.substr(7), npzTextValue(b, H));
    }
    return vnzBuild(nodes, n, origin, readerSpec, pixels, meta, originStat,
                    nodesOut != nullptr);
}

// ---- Ref resolution (docs/features/adapters/reader-analysisset.md §2.2) ------------------------
// The order is the source registry's, not a new invention: identity tuple
// match -> share the open copy (no decode, no copy - "読み直さない" is this one
// step); path match with a moved tuple -> bind the OPEN copy and SAY the disk
// changed (the newer bytes are reload's job, not a binding's); not open ->
// open natively into the CALLING batch, so "opened for this set" stays on the
// books. Anything else leaves the role unbound with its one-line reason
// (§3.1: a Ref speaks about the world, and a world without that dark is not a
// reason to throw the declaration away).

static std::string aSetFirstLine(const std::string& s) {
    size_t nl = s.find('\n');
    return nl == std::string::npos ? s : s.substr(0, nl);
}

// True while loadSession is replaying its image lines. A Ref resolved in that
// window must NOT open anything: the file it would open is one the session's
// own lines are still about to load, and the twin membership would then be
// SAVED, so every save/load cycle grew another copy. Deferred refs resolve at
// the drain gate instead, where the session's docs all exist and the path-hit
// branch binds them (§2.2 order, merely asked later).
static bool g_sessionRestoring = false;

// A file (or one npz member) opened natively for a binding. No picker and no
// dialog can come out of a binding: an npz holding several images is a
// question, and a binding never answers questions by guessing (§2.1) - it
// says which members there are and asks to be told.
static std::string aSetOpenRefFile(const std::string& path, const std::string& member) {
    std::string low = path;
    std::transform(low.begin(), low.end(), low.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    const bool isNpz = low.size() > 4 && low.compare(low.size() - 4, 4, ".npz") == 0;
    if (isNpz) {
        if (!member.empty()) return loadNpz(path, member, 0, std::string(), std::string());
        std::vector<uint8_t> zip;
        if (!readFileBytes(path, zip)) return "cannot read " + baseName(path);
        std::vector<NpzEntry> entries;
        std::string err;
        if (!npzList(zip, entries, err)) return baseName(path) + ": " + err;
        if (nz::hasContainerMark(entries))
            return baseName(path) + " is a viewer container (a whole tree) - a "
                   "role binds one member; open the file itself and bind what it makes";
        std::vector<NpzMember> mem = npzScan(zip, entries);
        std::string one;
        int images = 0;
        for (const auto& m : mem)
            if (m.role == NpzMember::RImage) { images++; one = m.name; }
        if (images == 0) return "no image-shaped arrays in " + baseName(path);
        if (images > 1)
            return baseName(path) + " holds " + std::to_string(images) +
                   " image members - name one with member=";
        return loadNpz(path, one, 0, std::string(), std::string());
    }
    if (imagefile::forPath(path)) return loadImageFile(path);
    if (low.size() > 4 && low.compare(low.size() - 4, 4, ".npy") == 0)
        return loadNpy(path, 0);
    // Not native. §2.1 says pull the path->reader memory here; running Python
    // from inside a binding is NOT wired in this build (a nested reader run
    // would land its docs in its own batch, against §2.2's "the born stack
    // enters the calling batch") - deferred out loud, never half-done.
    if (!readerFor(path).empty())
        return baseName(path) + " is not readable natively; a reader is "
               "remembered for it, but this build does not run readers from a "
               "binding - open the file once, then bind again";
    return baseName(path) + " is not readable natively - " +
           std::string(NPY_NATIVE_FORMS);
}

// A stack role by its FIRST FRAME's path (§5.1, the series-member key). An
// open stack with that head is bound (with the changed-on-disk declaration
// when the tuple moved); an unopened one is opened - the head now, the
// siblings through the queued rescan, and the bind lands at the drain gate.
// Partial binding is normal (§3.2): the bind points at the stack, not at a
// frame count.
static void aSetBindStackByHead(App::ASetRole& r, const std::string& headPath,
                                int setId, int roleIdx, int batchId) {
    int sid = seqIdOfFirstFramePath(headPath, batchId, nullptr);
    if (sid) {
        FrameSource now;
        now.path = headPath;
        statSourceFile(now);
        for (const auto& d : app.images)
            if (d->seqId == sid && d->src->path == headPath) {
                if (now.mtime != 0 && (d->src->mtime != now.mtime ||
                                       d->src->fsize != now.fsize))
                    r.note = "bound to the open copy - the file on disk has "
                             "changed since it was opened";
                break;
            }
        r.seqId = sid;
        return;
    }
    std::error_code ec;
    if (!std::filesystem::exists(pathFromUtf8(headPath), ec)) {
        r.reason = headPath + " not found";
        return;
    }
    const int prevBatch = app.loadBatchId;
    app.loadBatchId = batchId;
    const bool quietWas = g_quietLoad;
    g_quietLoad = true;                     // a binding never steals the selection
    size_t before = app.images.size();
    std::string err = imagefile::forPath(headPath) ? loadImageFile(headPath)
                                                   : loadNpy(headPath, 0);
    g_quietLoad = quietWas;
    app.loadBatchId = prevBatch;
    if (!err.empty()) { r.reason = aSetFirstLine(err); return; }
    if (app.images.size() == before) { r.reason = "nothing opened from " + headPath; return; }
    ImageDoc* head = app.images[before].get();
    if (head->seqId != 0) { r.seqId = head->seqId; return; }   // in-file frame axis
    std::string pat;
    std::vector<std::string> sibs = findSequenceSiblings(headPath, pat);
    if (sibs.size() >= 2) {
        app.seqRestore.push_back({ head->uid, std::move(sibs), pat, {}, {} });
        App::ASetBind b;
        b.setId = setId;
        b.roleIdx = roleIdx;
        b.batchId = batchId;
        b.kind = 0;
        b.headPath = headPath;
        b.what = headPath;
        app.aSetBindPending.push_back(std::move(b));
        r.reason = "opening " + baseName(headPath) + " and its siblings ...";
        return;
    }
    r.frameUid = head->uid;                 // one file, one frame: that IS the member
}

// One Ref, resolved. `origin` anchors a RELATIVE path: the §1.1 example writes
// Ref("darks/dark_50ms/") from a reader handed an absolute file, and the only
// place such a path can mean anything is beside that file.
static void resolveSetRef(App::ASetRole& r, int setId, int roleIdx, int batchId,
                          const std::string& origin) {
    if (g_sessionRestoring) {   // see the flag: resolve at the gate, not mid-replay
        App::ASetBind b;
        b.setId = setId;
        b.roleIdx = roleIdx;
        b.batchId = batchId;
        b.kind = 1;
        b.refPath = r.refPath;
        b.refMember = r.refMember;
        b.origin = origin;
        b.what = r.refPath;
        app.aSetBindPending.push_back(std::move(b));
        r.reason = "resolving " + r.refPath + " ...";
        return;
    }
    std::string path = r.refPath;
    {
        std::filesystem::path p = pathFromUtf8(path);
        if (p.is_relative() && !origin.empty()) {
            std::error_code oec;
            std::filesystem::path o = pathFromUtf8(origin);
            std::filesystem::path base =
                std::filesystem::is_directory(o, oec) ? o : o.parent_path();
            if (!base.empty()) path = (base / p).u8string();
        }
    }
    std::error_code ec;
    // ---- a folder: the ONE numbered group inside it = one stack (§2.1).
    // No sibling scan from a file, no guessing across groups: two or more
    // groups are refused BY NAME and the Ref is re-said, not reinterpreted.
    if (std::filesystem::is_directory(pathFromUtf8(path), ec)) {
        std::vector<std::string> files;
        for (const auto& e : std::filesystem::directory_iterator(pathFromUtf8(path), ec)) {
            std::error_code ec2;
            if (e.is_regular_file(ec2)) files.push_back(e.path().u8string());
        }
        std::sort(files.begin(), files.end());
        std::vector<std::pair<std::string, std::vector<std::string>>> groups;
        std::vector<std::string> claimed;
        for (const auto& f : files) {
            if (std::find(claimed.begin(), claimed.end(), f) != claimed.end()) continue;
            std::string pat;
            std::vector<std::string> sibs = findSequenceSiblings(f, pat);
            if (sibs.size() < 2) continue;
            for (const auto& s : sibs) claimed.push_back(s);
            groups.push_back({ pat, std::move(sibs) });
        }
        if (groups.empty()) {
            r.reason = "no numbered file group in " + r.refPath +
                       " (a folder Ref means one group = one stack)";
            return;
        }
        if (groups.size() > 1) {
            std::string names;
            for (const auto& g : groups)
                names += (names.empty() ? "" : ", ") + g.first;
            r.reason = r.refPath + " holds " + std::to_string(groups.size()) +
                       " numbered groups (" + names + ") - a folder Ref means "
                       "exactly one; say which";
            return;
        }
        aSetBindStackByHead(r, groups[0].second.front(), setId, roleIdx, batchId);
        return;
    }
    // ---- a file. The open copies first (§2.2 order): a file deleted from
    // disk but still open is a path hit with a moved tuple, not a "not found".
    FrameSource now;
    now.path = path;
    statSourceFile(now);
    const std::string key = srcKeyPath(path);
    ImageDoc* hitTuple = nullptr;
    ImageDoc* hitPath = nullptr;
    std::vector<std::string> membersOpen;   // distinct npz members of this path
    for (const auto& d : app.images) {
        if (d->preview || d->src->path.empty()) continue;
        if (srcKeyPath(d->src->path) != key) continue;
        if (!r.refMember.empty() && d->src->member != r.refMember) continue;
        if (r.refMember.empty() && !d->src->member.empty() &&
            std::find(membersOpen.begin(), membersOpen.end(), d->src->member) ==
                membersOpen.end())
            membersOpen.push_back(d->src->member);
        const bool tuple = now.mtime != 0 && d->src->mtime == now.mtime &&
                           d->src->fsize == now.fsize;
        if (tuple && !hitTuple) hitTuple = d.get();
        if (!hitPath) hitPath = d.get();
    }
    if (r.refMember.empty() && membersOpen.size() > 1) {
        std::string list;
        for (const auto& m : membersOpen) list += (list.empty() ? "" : ", ") + m;
        r.reason = std::to_string(membersOpen.size()) + " members of " +
                   baseName(path) + " are open (" + list + ") - say which with member=";
        return;
    }
    auto bindDoc = [&](ImageDoc* d) {
        if (d->seqId != 0) r.seqId = d->seqId;
        else r.frameUid = d->uid;
    };
    if (hitTuple) { bindDoc(hitTuple); return; }        // share: nothing decoded
    if (hitPath) {                                      // §2.2 case 2: declare it
        bindDoc(hitPath);
        r.note = "bound to the open copy - the file on disk has changed since "
                 "it was opened";
        return;
    }
    if (!std::filesystem::exists(pathFromUtf8(path), ec)) {
        r.reason = r.refPath + " not found";
        return;
    }
    // §2.2 case 3: open it, into the calling batch - the books say "opened
    // for this set" because the batch does.
    const int prevBatch = app.loadBatchId;
    app.loadBatchId = batchId;
    const bool quietWas = g_quietLoad;
    g_quietLoad = true;
    size_t before = app.images.size();
    std::string err = aSetOpenRefFile(path, r.refMember);
    g_quietLoad = quietWas;
    app.loadBatchId = prevBatch;
    if (!err.empty()) { r.reason = aSetFirstLine(err); return; }
    if (app.images.size() == before) { r.reason = "nothing opened from " + r.refPath; return; }
    bindDoc(app.images[before].get());
}

// ---- the sets themselves (ras §1.4 landing + §4 order) -----------------------
// Runs AFTER every node landed, inside the call's batch. Inline children bind
// by what they became (stack / frame / series); refs resolve in §2.2 order;
// the set's name is numbered within the batch when a default-name twin
// collides (§1.4 - explicit collisions already failed the call in the
// harness, so what reaches here is legitimately numberable).
static std::string vnzBuildSets(std::vector<VnzNode>& nodes, int n, int batchId,
                                const std::string& origin, const std::string& readerSpec,
                                int& setsBuilt) {
    auto bindBuilt = [&](const VnzNode& c, App::ASetRole& r) {
        if (c.layer == "series" && c.seriesId != 0) { r.seriesId = c.seriesId; return; }
        if (c.seqId != 0) { r.seqId = c.seqId; return; }
        if (c.docFirst >= 0 && c.docCount >= 1) {
            r.frameUid = app.images[(size_t)c.docFirst]->uid;
            return;
        }
        r.reason = "the member did not open";
    };
    for (int i = 0; i < n; i++) {
        VnzNode& v = nodes[(size_t)i];
        if (v.layer != "analysisset") continue;
        App::ASet S;
        S.id = app.nextASetId++;
        S.batchId = batchId;
        S.note = v.note;
        S.readerSpec = readerSpec;
        S.origin = readerSpec.empty() ? std::string() : origin;
        auto bail = [&](const std::string& why) {  // no half-built set survives
            for (auto p = app.aSetBindPending.begin(); p != app.aSetBindPending.end();)
                p = p->setId == S.id ? app.aSetBindPending.erase(p) : std::next(p);
            return why;
        };
        // inline role members, in node order (each carrier keeps its order, §4)
        for (int k = 0; k < n; k++) {
            if (nodes[(size_t)k].parent != i) continue;
            App::ASetRole r;
            r.role = nodes[(size_t)k].role;
            bindBuilt(nodes[(size_t)k], r);
            S.roles.push_back(std::move(r));
        }
        // ...then the refs, in JSON key order
        std::vector<VnzRef> refs;
        std::string perr;
        if (!v.refsJson.empty() && !vnzParseRefs(v.refsJson, refs, perr))
            return bail("__refs_" + std::to_string(i) + ": " + perr);
        for (const auto& R : refs) {
            if (!vnzRoleName(R.role))
                return bail("__refs_" + std::to_string(i) + ": role name \"" +
                            R.role + "\" is not [A-Za-z0-9_]+");
            App::ASetRole r;
            r.role = R.role;
            if (R.node >= 0) {
                if (R.node >= n)
                    return bail("__refs_" + std::to_string(i) + ": node " +
                                std::to_string(R.node) + " does not exist");
                bindBuilt(nodes[(size_t)R.node], r);
            } else {
                r.refPath = R.path;
                r.refMember = R.member;
                resolveSetRef(r, S.id, (int)S.roles.size(), batchId, origin);
            }
            S.roles.push_back(std::move(r));
        }
        // one role name, once: the dict side cannot even write a duplicate, so
        // one here is a malformed container and the whole call refuses
        for (size_t a = 0; a < S.roles.size(); a++)
            for (size_t b = a + 1; b < S.roles.size(); b++)
                if (S.roles[a].role == S.roles[b].role)
                    return bail("node " + std::to_string(i) + ": role \"" +
                                S.roles[a].role + "\" appears twice in one set");
        std::string base = v.name;
        if (base.empty()) {                 // schema-derived default (§1.1)
            base = "{";
            for (size_t a = 0; a < S.roles.size(); a++)
                base += (a ? ", " : "") + S.roles[a].role;
            base += "}";
        }
        S.name = aSetUniqueName(batchId, base);   // §1.4: default twins numbered
        app.analysisSets.push_back(std::move(S));
        setsBuilt++;
        app.imagesRev++;
    }
    return {};
}

// ---- build ---------------------------------------------------------------
// What ONE node's documents are called. Pulled out of vnzBuild because the
// pre-decode (vstreamDecode) has to produce the SAME name - the name is what
// decodeNpyBuffer stamps on the document, so a worker that spelled it
// differently would rename every frame of a reader's output. One spelling, two
// callers (§71).
//
// The fallback counts POSITION AMONG SIBLINGS, from zero - so the first stack of
// a series is ":0" and lines up with stacks[0] in the Python that produced it.
// It used to be the container's flat node index, which counts the batch and the
// series nodes too: the first stack of a plain sweep came out ":2" and matched
// nothing the author could point at.
static std::string vnzNodeLabel(const std::vector<VnzNode>& nodes, int i,
                                const std::string& origin) {
    const VnzNode& v = nodes[(size_t)i];
    if (!v.name.empty()) return v.name;
    int ord = 0;
    for (int k = 0; k < i; k++)
        if (nodes[(size_t)k].parent == v.parent &&
            nodes[(size_t)k].layer != "batch" && nodes[(size_t)k].layer != "series" &&
            nodes[(size_t)k].layer != "analysisset")
            ord++;
    return baseName(origin) + ":" + std::to_string(ord);
}

// Shared by both carriers (see VnzFetch). Everything here reads `nodes`; the one
// thing that knew where the bytes live is now the callback.
//
// `pre`, when given, is that callback's work already done on another thread
// (VnzPre): no fetch is called, nothing is inflated or decoded here, and this
// walk does only what needs the UI thread.
static std::string vnzBuild(std::vector<VnzNode>& nodes, int n, const std::string& origin,
                            const std::string& readerSpec, const VnzFetch& fetch,
                            const std::vector<std::pair<std::string, std::string>>& metaIn,
                            const FrameSource& originStat, bool peerPixels, VnzPre* pre) {
    int prevBatch = app.loadBatchId;
    std::string batchName = nodes[0].layer == "batch" && !nodes[0].name.empty()
                                ? nodes[0].name : baseName(origin);
    app.loadBatchId = newBatch(uniqueBatchName(batchName));
    int batchId = app.loadBatchId;
    const uint64_t materializedRunId = app.nextMaterializedRunId++;
    int frames = 0, stacks = 0, seriesN = 0;
    std::string firstErr;

    for (int i = 0; i < n; i++) {
        VnzNode& v = nodes[(size_t)i];
        if (v.layer == "batch") continue;
        if (v.layer == "analysisset") continue;   // built below, once members landed
        if (v.layer == "series") {
            v.seriesId = newSeries(batchId, v.name);
            seriesN++;
            for (auto& s : app.series)
                if (s.id == v.seriesId) {
                    // §4.5: the condition belongs to the SERIES. Putting it on the
                    // stacks is exactly what lets sigma_t be computed across a
                    // sweep, which is the failure the layer split exists to stop.
                    s.paramName = v.condName;
                    // An empty unit is a REAL state here, not a missing one:
                    // Series::unit is documented empty-means-unset and the panel
                    // lets the user type it in. §4.3.2 - the values stay either way.
                    snprintf(s.unit, sizeof s.unit, "%s", v.condUnit.c_str());
                    // ...and the copy can stop INSIDE a character: this field
                    // is 16 bytes and the value comes out of a file. The round
                    // that fixed the other two copies of this left this one
                    // (review round 8 P3); a unit this program truncated is a
                    // '?' on a row that §8c blames on the name on disk.
                    utf8CutToBoundary(s.unit);
                }
            continue;
        }
        // frame / stack: the pixels go through the SAME decoder a plain member
        // uses, so a container and a loose .npy of the same array cannot drift.
        std::vector<uint8_t> member;
        std::string mErr;
        int typedRead = NR_NATIVE;
        OpenDecoded* nodeDec = nullptr;
        if (pre) {
            // Already read, peeked, resolved and decoded - on a job thread, in
            // this same order, by vstreamDecode. Its refusals wear the same
            // sentence because they ARE the same sentences: the strings come
            // from npyPeekHeader / vnzPixelRead / npyDecodeFrames either way.
            VnzPreNode* pn = (size_t)i < pre->pix.size() ? &pre->pix[(size_t)i] : nullptr;
            if (!pn || !pn->has) {
                firstErr = "__pixels_" + std::to_string(i) +
                           ": the stream declared no pixels for this node";
                break;
            }
            if (!pn->err.empty()) {
                firstErr = "__pixels_" + std::to_string(i) + ": " + pn->err;
                break;
            }
            typedRead = pn->read;
            nodeDec = &pn->dec;
        } else {
            if (!fetch(i, v, member, mErr)) {
                firstErr = "__pixels_" + std::to_string(i) + ": " + mErr;
                break;
            }
            NpyHead typedHead;
            if (!npyPeekHeader(member, typedHead, mErr)) {
                firstErr = "__pixels_" + std::to_string(i) + ": " + mErr;
                break;
            }
            if (!vnzPixelRead(v, typedHead.shape, typedRead, mErr)) {
                firstErr = "__pixels_" + std::to_string(i) + ": " + mErr;
                break;
            }
        }
        size_t before = app.images.size();
        std::string label = vnzNodeLabel(nodes, i, origin);
        std::string lErr = loadNpyBuffer(member, origin, label, typedRead,
                                         v.layer == "stack", nodeDec);
        if (!lErr.empty()) {
            firstErr = "__pixels_" + std::to_string(i) + ": " + lErr;
            break;
        }
        v.docFirst = (int)before;
        v.docCount = (int)(app.images.size() - before);
        if (v.docCount <= 0) { firstErr = "__pixels_" + std::to_string(i) + ": nothing decoded"; break; }
        v.seqId = app.images[before]->seqId;
        frames += v.docCount;
        if (v.layer == "stack") stacks++;

        int cfaKind = 0;
        int cfaPat = v.cfa.empty() ? -1 : vnzCfaPattern(v.cfa, cfaKind);
        for (int k = 0; k < v.docCount; k++) {
            ImageDoc* d = app.images[(size_t)v.docFirst + (size_t)k].get();
            d->src->member = "__pixels_" + std::to_string(i);
            // This fact comes from the successfully validated `__viewer`
            // declaration that selected vnzBuild, never from the reserved-
            // looking member name.  Ordinary NPZ is allowed to contain an
            // array literally named "__pixels_0" (§4.11.1).
            d->src->viewerMaterialized = true;
            d->src->materializedIssuer = readerSpec.empty()
                ? remote::KeyedRef::FromNpz : remote::KeyedRef::FromReader;
            d->materializedRunId = materializedRunId;
            // the CALLER's stat, taken before the origin's bytes were read
            // (identity before bytes, §6.2): a stat taken here, after the
            // multi-second container decode, could bind NEW disk state to OLD
            // pixels and the Watch baseline would never notice the change
            d->src->mtime = originStat.mtime;
            d->src->fsize = originStat.fsize;
            if (!v.note.empty())
                d->note = d->note.empty() ? v.note : d->note + ", " + v.note;
            if (cfaPat >= 0) { d->cfa = cfaKind; d->cfaPattern = cfaPat; d->texDirty = true; }
            else if (!v.cfa.empty())
                d->note += (d->note.empty() ? "" : ", ") + std::string("cfa \"") + v.cfa +
                           "\" is not a known pattern";
            // §6.2: a CONTAINER's member has a tuple, exactly as an .npz
            // member does - the file on disk is these bytes, and the member
            // name plus the frame index say which of them. So a second open of
            // one .vnz shares its pixels instead of decoding the tree twice.
            // (Identity is complete only here: loadNpyBuffer knew neither the
            // member name nor the container's stat. addImage already measured
            // the source while it was private, so nothing enters the registry
            // showing the default 0/1 range.)
            //
            // A READER'S output does not, and the reason is the tuple rather
            // than the mechanism. It names the file (path + member + frame +
            // mtime + fsize) and has no field for WHICH READER was run, so two
            // readers over one instrument .dat would key the same tuple and the
            // second would silently adopt the first's pixels - §3.3's "two
            // readings of one file are two sets of pixels", one layer up. The
            // npy door keeps its two readings apart because npyRead IS in the
            // key; until a reader's spec is too, its output stays out. Being
            // out costs a re-decode on the second open; being in would cost the
            // wrong numbers, silently.
            //
            // ...and NEITHER does a container whose pixels came over a LINK
            // (issue #217). The reason is the tuple again and it is the same
            // one: what arrived is a DECIMATED view chosen for this screen, and
            // the tuple has no field for the step - so a second open at another
            // zoom would adopt the first one's coarser samples and show them as
            // the file's. The full-resolution swap replaces these pixels in
            // place (remoteTreeRefine -> requestFullRemote), which is a
            // mutation a registered source must never take.
            if (readerSpec.empty() && !peerPixels) shareOrRegisterSource(*d);
        }
        // range: (2,) for the whole node, (F,2) one per frame (§4.3.3)
        if (v.rangeShape.size() == 1 && v.range.size() == 2) {
            for (int k = 0; k < v.docCount; k++) {
                app.images[(size_t)v.docFirst + (size_t)k]->black = (float)v.range[0];
                app.images[(size_t)v.docFirst + (size_t)k]->white = (float)v.range[1];
                app.images[(size_t)v.docFirst + (size_t)k]->texDirty = true;
            }
        } else if (v.rangeShape.size() == 2 && v.rangeShape[1] == 2 &&
                   (int)v.rangeShape[0] == v.docCount) {
            for (int k = 0; k < v.docCount; k++) {
                ImageDoc* d = app.images[(size_t)v.docFirst + (size_t)k].get();
                d->black = (float)v.range[(size_t)k * 2];
                d->white = (float)v.range[(size_t)k * 2 + 1];
                d->texDirty = true;
            }
            // The same warning montage's per-frame range carries: two frames that
            // look alike may have been stretched differently. Measurements are
            // untouched; only the display is.
            for (int k = 0; k < v.docCount; k++) {
                ImageDoc* d = app.images[(size_t)v.docFirst + (size_t)k].get();
                d->note += (d->note.empty() ? "" : ", ") + std::string("display range varies per frame");
            }
        } else if (!v.range.empty()) {
            for (int k = 0; k < v.docCount; k++)
                app.images[(size_t)v.docFirst + (size_t)k]->note +=
                    (app.images[(size_t)v.docFirst + (size_t)k]->note.empty() ? "" : ", ") +
                    std::string("__range_") + std::to_string(i) + " does not fit this layer - not applied";
        }
        // timestamps: the stack's own frame axis, landing in the very field the
        // paste path and the .npz picker write, so the panels need no new case.
        if (v.hasTs && v.seqId) {
            App::SeqInfo* si = seqInfo(v.seqId);
            if (si) {
                if ((int)v.tsVals.size() != v.docCount) {
                    for (int k = 0; k < v.docCount; k++)
                        app.images[(size_t)v.docFirst + (size_t)k]->note +=
                            ", timestamps do not cover every frame - not applied";
                } else {
                    // Set directly rather than through applyFrameAxisVals: that
                    // one requires a unit, and §4.3.2 is explicit that a missing
                    // unit must not cost the user the numbers. Unit empty = not
                    // applied as a label; the values are here and the x-axis
                    // popup is already seeded from them, so typing the unit
                    // finishes the job instead of retyping the measurements.
                    si->putAxis({ v.tsName.empty() ? "time" : v.tsName, v.tsUnit, v.tsVals });
                }
            }
        }
        // covariates (#314, §4.5): further named axes of the stack, after its
        // timestamps - quantities observed per frame, never a changed setting
        // (that is a series, and a series' conditions never land here: V25b).
        // A shape that does not fit, or names / units that do not match the
        // columns, is said on the frames and none of it applied; a column
        // without a name is not an axis. A name the stack already has (the
        // timestamps' "time", say) is said and the covariate not applied - two
        // axes cannot answer to one name.
        if (v.hasCov) {
            auto say = [&](const std::string& s) {
                for (int k = 0; k < v.docCount; k++)
                    app.images[(size_t)v.docFirst + (size_t)k]->note += ", " + s;
            };
            App::SeqInfo* si = v.layer == "stack" && v.seqId ? seqInfo(v.seqId) : nullptr;
            std::vector<VnzCovariate> cov;
            const std::string cerr = !si ? std::string("covariates belong to a stack - not applied")
                                         : vnzCovariates(v, i, v.docCount, cov);
            if (!cerr.empty()) say(cerr + (si ? " - not applied" : ""));
            for (const VnzCovariate& c : cov) {
                if (App::SeqInfo::trimName(c.name).empty()) {
                    say("a covariate has no name - not applied");
                    continue;
                }
                if (si->axis(c.name)) {
                    say("covariate \"" + c.name + "\" has the name of an axis this stack "
                        "already has - not applied");
                    continue;
                }
                si->putAxis({ c.name, c.unit, c.vals });
            }
        }
        // join the parent series, in declaration order
        if (v.parent >= 0 && nodes[(size_t)v.parent].layer == "series") {
            VnzNode& par = nodes[(size_t)v.parent];
            int slot = par.memberSeen++;
            for (auto& s : app.series)
                if (s.id == par.seriesId) {
                    App::Series::Member m;
                    if (v.layer == "stack") {
                        if (!v.seqId) {
                            firstErr = "node " + std::to_string(i) +
                                       " is a stack but did not build a stack identity";
                            break;
                        }
                        m.seqId = v.seqId;
                    } else {
                        if (v.seqId || v.docCount != 1 || v.docFirst < 0) {
                            firstErr = "node " + std::to_string(i) +
                                       " is a frame but did not build one standalone frame";
                            break;
                        }
                        m.frameUid = app.images[(size_t)v.docFirst]->uid;
                    }
                    // No unit does NOT mean no value (§4.3.2): Member::value is
                    // NaN when unset, and these are set.
                    if (par.hasCond && slot < (int)par.condVals.size())
                        m.value = par.condVals[(size_t)slot];
                    s.members.push_back(m);
                }
            if (!firstErr.empty()) break;
        }
    }
    // The sets, while the call's batch is still the load target: a Ref that
    // opens something must land it HERE (§2.2 case 3 - "opened for this set"
    // stays on the books), so this runs before loadBatchId is handed back.
    int setsBuilt = 0;
    if (firstErr.empty()) {
        std::string serr = vnzBuildSets(nodes, n, batchId, origin, readerSpec, setsBuilt);
        if (!serr.empty()) firstErr = serr;
    }
    app.loadBatchId = prevBatch;

    // metadata: __meta_<k> at the root, __meta_<i>_<k> below it. The viewer
    // CARRIES meta and never rewrites it (§4.3.1), so it lands beside the frame
    // as provenance rather than becoming a panel of its own. Collected by
    // whoever parsed the container, because that is the half that knows how the
    // members are stored.
    std::vector<std::pair<std::string, std::string>> meta = metaIn;
    if (!readerSpec.empty()) meta.emplace_back("reader", readerSpec);
    if (!meta.empty()) {
        bool replaced = false;
        for (auto& e : app.npzMeta)
            if (e.path == origin) { e.items = meta; replaced = true; break; }
        if (!replaced) app.npzMeta.push_back({ origin, meta });
    }

    if (!firstErr.empty()) return firstErr;
    // A set of nothing but Refs carries no pixels of its own and that is a
    // legal return value (§1.1: Ref-only sets are the record shape §1.6 shows)
    if (!frames && !setsBuilt) return "the container declares no pixels";
    app.imagesRev++;
    char setPart[48] = "";
    if (setsBuilt)
        snprintf(setPart, sizeof setPart, ", %d set(s)", setsBuilt);
    char say[368];
    snprintf(say, sizeof say, "%s: %d frame(s), %d stack(s), %d series%s%s",
             baseName(origin).c_str(), frames, stacks, seriesN, setPart,
             readerSpec.empty() ? ""
                 : (" via " + baseName(readerFileOf(readerSpec)) + ":" +
                    readerFuncOf(readerSpec)).c_str());
    fprintf(stderr, "viewer npz: %s\n", say);
    toast(say);
    return {};
}

// An .npz is a CONTAINER, not a picture (docs/features/adapters/npz-design.md §2): the FILE is a
// batch and each member is a stack or a frame. Members are classified by shape
// first, and nothing that is not an image is opened as one - the (N,) exposure
// vector that used to arrive as a one-pixel-tall picture is offered as the
// stack's x axis instead, and scalars / strings stay metadata.
//
// onlyMember != "" restores a single array (sessions record which one): no
// picker and no batch of its own, because the session owns both.
static std::string loadNpz(const std::string& path, const std::string& onlyMember,
                           int npyRead, const std::string& readerSpec,
                           const std::string& origin, bool reuseExisting, OpenPre* pre) {
    // identity BEFORE the bytes: see decodeNpyFrame - the multi-second member
    // decode below is exactly the window an overwrite would exploit. Every
    // member opened from THIS zip binds to this stat (npzOpenMember). Taken by
    // the WORKER when there is one, before ITS read, for the same reason.
    FrameSource zipStat;
    std::vector<uint8_t> ownZip;
    // The decision below - container or members, one member or a picker - is
    // cheap (a zip directory and the members' HEADERS) and it is made again
    // here rather than carried across the seam, because it is the decision that
    // must not be able to differ between the two doors. What the worker carries
    // is only the expensive part: these bytes, and the ONE member it inflated
    // and decoded (openJobWorker asks npzPlanOf, which is the same answer this
    // function reaches below).
    if (pre) { zipStat = pre->stat; }
    else {
        zipStat.path = path;
        statSourceFile(zipStat);
        if (!readFileBytes(path, ownZip)) return "cannot read file";
    }
    const std::vector<uint8_t>& zip = pre ? pre->bytes : ownZip;
    std::vector<NpzEntry> entries;
    std::string err;
    if (!npzList(zip, entries, err)) return err;
    NpzPlan plan;
    npzPlanOf(zip, entries, onlyMember, plan);
    // The decode the worker did, and only if it is for the member this door has
    // just independently decided on. Anything else - a container, a picker, a
    // refusal - lands with nothing pre-decoded, which is what npzPlanOf's empty
    // `member` says and what the worker read it as.
    OpenDecoded* memberPre = (pre && pre->decoded && !plan.member.empty() &&
                              pre->member == plan.member) ? &pre->dec : nullptr;
    // §4.11.1: `__viewer` and nothing else decides which of the two readings
    // this file gets. Checked before the members are classified, because a
    // container's reserved members would otherwise be offered as pictures.
    if (plan.container) {
        const std::vector<nz::Fact> facts = nz::readFacts(zip, entries);
        int vver = 0;
        const std::string markerErr = nz::containerVersion(facts, vver);
        if (!markerErr.empty()) return markerErr;
        // The file the user opened, which is this one unless a cache artifact
        // is standing in for it.
        const std::string& src = origin.empty() ? path : origin;
        if (!onlyMember.empty() && reuseExisting) {
            // A session records one line per doc, but a container is ONE unit and
            // rebuilds every doc at once: the second line onward would duplicate
            // the whole tree. Already-here is the signal, so no state is carried
            // between the calls.
            for (const auto& d : app.images)
                if (d->src->path == src &&
                    d->src->materializedIssuer == remote::KeyedRef::FromNpz &&
                    d->src->member.compare(0, 9, "__pixels_") == 0)
                    return {};
        }
        std::map<std::string, size_t> byName;
        for (size_t i = 0; i < entries.size(); i++) {
            const std::string& nm = entries[i].name;
            if (nm.size() > 4 && nm.compare(nm.size() - 4, 4, ".npy") == 0)
                byName[nm.substr(0, nm.size() - 4)] = i;
        }
        auto mem = [&](const std::string& nm, std::vector<uint8_t>& out,
                       std::string& e) -> bool {
            auto it = byName.find(nm);
            if (it == byName.end()) { e = "missing member " + nm; return false; }
            return npzExtract(zip, entries[it->second], out, e);
        };
        auto pixels = [&](int, const VnzNode& v, std::vector<uint8_t>& out,
                          std::string& e) {
            return npzExtract(zip, entries[v.pixelEntry], out, e);
        };
        auto heads = [&](int, const VnzNode& v, std::vector<int64_t>& shape,
                         std::string& e) -> bool {
            const nz::Fact* fact = nullptr;
            for (const nz::Fact& f : facts)
                if (f.entry == v.pixelEntry) { fact = &f; break; }
            if (!fact) { e = "the pixel member has no header fact"; return false; }
            if (!fact->err.empty()) { e = fact->err; return false; }
            NpyHead H;
            if (!npyPeekHeader(fact->bytes, H, e)) return false;
            shape = H.shape;
            return true;
        };
        return loadViewerNpz(mem, byName, vver, readerSpec, src, zipStat, pixels, heads);
    }
    const std::vector<NpzMember>& mem = plan.mem;
    if (mem.empty()) return "no arrays in npz";
    if (!onlyMember.empty()) {
        for (const auto& m : mem) {
            if (m.name != onlyMember) continue;
            if (m.role != NpzMember::RImage)
                return "member " + onlyMember + " " + m.shapeText + " is not an image (" +
                       m.why + ")";
            npzRememberMeta(path, mem);
            // npyRead rides along: a session restoring a member, and a §3.3
            // re-read of one, both come through here and both must land on the
            // reading the user declared rather than on the native one.
            return npzOpenMember(path, zip, entries[m.entry], m.name, npyRead, zipStat,
                                 memberPre);
        }
        return "no member named " + onlyMember + " in this npz";
    }
    const int images = plan.images, axes = plan.axes;
    // Nothing in here is pixels. Say what IS in here - a dialog whose only live
    // button is Cancel answers a question nobody can act on.
    if (images == 0) {
        std::string what;
        for (const auto& m : mem)
            what += (what.empty() ? "" : ", ") + m.name + " " + m.shapeText + " " + m.dtype;
        npzRememberMeta(path, mem);
        return "no image-shaped arrays in this npz (" + what + ")";
    }
    // ONE image and nothing to decide: open it, no dialog. That is what an .npz
    // holding a single array has always done and it must keep doing it.
    if (images == 1 && axes == 0) {
        npzRememberMeta(path, mem);
        for (const auto& m : mem) {
            if (m.role != NpzMember::RImage) continue;
            // the file is the batch here too, so the two ways in agree
            int prevBatch = app.loadBatchId;
            app.loadBatchId = newBatch(uniqueBatchName(baseName(path)));
            std::string oErr = npzOpenMember(path, zip, entries[m.entry], m.name,
                                             0 /*NR_NATIVE*/, zipStat, memberPre);
            app.loadBatchId = prevBatch;
            if (!oErr.empty()) return baseName(path) + ":" + m.name + ": " + oErr;
            std::string say = npzSummary(path, mem, { m.name }, m.frames > 1 ? 1 : 0,
                                         m.frames > 1 ? m.frames : 0, m.frames > 1 ? 0 : 1,
                                         "");
            fprintf(stderr, "npz: %s\n", say.c_str());
            toast(say);
            return {};
        }
    }
    // More than one picture, or a 1-D key that could be this stack's axis:
    // ask, in the folder picker's words. One dialog at a time - a drop of three
    // .npz files used to leave only the last one's members on screen, with the
    // other two dropped in silence.
    if (app.npzPickOpen) {
        app.npzPickQueue.push_back(path);
        toast(baseName(path) + ": waiting its turn - choose arrays for " +
              baseName(app.npzPickPath) + " first (" +
              std::to_string(app.npzPickQueue.size()) + " file(s) waiting)");
        return {};
    }
    app.npzPick = std::move(mem);
    app.npzPickPath = path;
    app.npzAxisName[0] = '\0';        // the key name is offered when one is
    app.npzAxisUnit[0] = '\0';        // ticked; the unit is NEVER pre-filled
    app.npzPickOpen = true;
    return {};
}

// A .npy FILE. The frame loop lives in loadNpyBuffer, which the .npz members
// have used all along; this reads the bytes and hands them over.
//
// It used to have its own copy of that loop calling decodeNpyFrame per frame -
// and decodeNpyFrame reads the WHOLE FILE every time it is called. A 120-frame
// 1024x1024 u16 stack (252 MB) was therefore read 120 times, 30 GB through the
// page cache to open one file: 12.2 s measured, against 0.35 s reading it once.
// The duplicated loop is also how the two doors drifted apart - 452c62a taught
// the .npz copy to say "n of N" on a partial load and this one kept claiming
// the full count, which docs/terminology.md 実装上の不変条件 forbids.
//
// `pre` is the stat, the bytes and the decode a worker already did (issue #232
// stage 2, openJobWorker). Null is the synchronous door: this function does all
// three itself, which is what every existing caller gets and what a scripted
// run, a session restore and a reload keep doing.
static std::string loadNpy(const std::string& path, int npyRead, OpenPre* pre) {
    // identity BEFORE the bytes (§6.2): an overwrite completing during the
    // read binds the OLD tuple to the OLD pixels - the safe direction. Taken by
    // the WORKER when there is one, and before its read for the same reason.
    FrameSource preStat;
    std::vector<uint8_t> own;
    const std::vector<uint8_t>* buf = &own;
    if (pre) {
        preStat = pre->stat;
        buf = &pre->bytes;
    } else {
        preStat.path = path;
        statSourceFile(preStat);
        if (!readFileBytes(path, own)) return "cannot read file";
    }
    size_t before = app.images.size();
    std::string err = loadNpyBuffer(*buf, path, "", npyRead, false,
                                    pre && pre->decoded ? &pre->dec : nullptr);
    if (!err.empty()) return err;
    // The Watch baseline, stamped from the PRE-read stat. decodeNpyBuffer
    // cannot: for an .npz member the file on disk is the CONTAINER, not the
    // array, so the buffer path deliberately leaves the source alone. Here the
    // file on disk IS the array. Identity is complete only now, so this is
    // also where each frame either joins a resident source or registers its
    // own (§6.2 - addImage inside loadNpyBuffer already ran computeMinMax, so
    // no source enters the registry showing the default 0/1 range).
    for (size_t i = before; i < app.images.size(); i++)
        if (app.images[i]->src) {
            app.images[i]->src->mtime = preStat.mtime;
            app.images[i]->src->fsize = preStat.fsize;
            shareOrRegisterSource(*app.images[i]);
        }
    return {};
}

// One decoded picture, turned into the document the rest of the program knows.
//
// THREE callers, and that is the reason this is a function: the open door
// (loadImageFile), the background sequence loader (decodeImageFileFrame) and
// the reload walk. They must produce the same thing from the same picture -
// the same identity fields above all, because the registry tuple is built out
// of them, and a reload whose fresh decode recorded a different `member` or a
// different `fileFrame` from the open would land in a different slot and hand
// pixels to a tuple that never held them. Three transcriptions of this were
// two too many.
//
// `stat` is the caller's PRE-read stat of the file (identity before bytes,
// §6.2). It is required rather than defaulted: a zero baseline is what keeps a
// source out of the registry (srcShareable), so defaulting it would let a
// caller drop a format back out of the registry by forgetting an argument.
static std::unique_ptr<ImageDoc> imageDocFromPicture(imagefile::Image& img,
                                                     const std::string& path, int page,
                                                     const std::string& label,
                                                     const FrameSource& stat) {
    auto im = std::make_unique<ImageDoc>();
    im->name = img.member.empty() ? label : label + ":" + img.member;
    FrameSource& S = *im->src;
    S.path = path;
    S.fileFrame = page;      // which picture of the FILE: identity (§6.2) and the
                             // provenance a reload replays
    S.member = img.member;   // ...and which NAMED part of it, when it has any
    S.w = img.w; S.h = img.h; S.ch = img.ch;
    S.dtype = img.dtype;
    S.data = std::move(img.data);
    // npyShape stays empty on purpose: these formats declare their own axes, so
    // there is no second reading of them to offer (§3.3's menu is computed from
    // that shape, and an empty one means "no other reading exists"). It also
    // means npyKeyRead folds them all onto NR_NATIVE, so the tuple of a picture
    // is exactly (path, member, picture index, mtime, fsize).
    im->note = img.note;
    // Only what the decoder READ. No format here can be relied on to declare a
    // CFA pattern, so none of them claims one - and --cfa still applies in
    // addImage, because that is the user declaring it rather than us guessing.
    im->cfa = img.cfa;
    im->cfaPattern = img.cfaPattern & 3;
    im->syncMirrors();
    S.mtime = stat.mtime;    // the Watch baseline, and half of the identity
    S.fsize = stat.fsize;    // tuple: the file on disk IS these pixels
    return im;
}

// A PICTURE FILE: PNG, JPEG, TIFF. The decoding is behind core/imagefile.h so
// that the library can be replaced without this file learning its name; what
// comes back is the same Image the .npy door produces, so everything downstream
// is unchanged.
//
// It sits HERE, next to loadNpy, deliberately. The alternative - a second
// "open a picture" path with its own document creation, its own note and its
// own error wording - is how two doors to the same room drift apart, which
// this file has already paid for once (loadNpy and the .npz member loop said
// different things about a partial stack until they were made one function).
//
// ONE FILE IS NOT ALWAYS ONE PICTURE, and it is not always one KIND of "more
// than one" either. imagefile::decode hands back several Images and says which
// of the two this file is, in Image::member:
//
//   * unnamed pictures (a multi-page TIFF) are ORDERED, and an order over
//     pictures of one shape is a frame axis - so they become one stack, built
//     here the same way loadNpyBuffer builds one out of a .npy's frame axis:
//     the seq is registered before the frames are added, every frame carries
//     the head's range so they stay comparable, and each frame records which
//     page of the FILE it came from (§6.2's identity).
//   * NAMED parts (the layers of an .exr) are not ordered and need not share a
//     shape - "diffuse" is 3 channels and "Z" is 1 - so they become one
//     document each, exactly as the members of a multi-member .npz do, carrying
//     the name in FrameSource::member so a session reopens the one it saved.
//
// `onlyMember` is that reopen: it is what a session restore passes, and it is
// the same argument loadNpz takes for the same reason. The file is decoded
// whole and the other parts are dropped - honest about the cost rather than
// teaching the seam a selective decode, and it is no more work than opening
// the file normally was.
// The DECODE half of loadImageFile, and it touches no app state - the twin of
// npyDecodeFrames and there for the same reason (issue #232 stage 2): a large
// .exr or a multi-page TIFF is seconds of decompression, and the UI thread does
// not do it. `onlyMember` is honoured here as well as at the landing, and it
// means what it meant before: imagefile::decode still decodes the file WHOLE
// (the note above says why), and what is skipped is only turning the parts
// nobody asked for into documents - which is exactly what the lazy `build` this
// replaced skipped.
// `wanted` names which PAGES the caller has a use for, npyDecodeFrames' own
// parameter and its own reason (the reload walk): the container still decodes
// whole - the note above says why - but a three-page subset of a 100-page TIFF
// builds three documents and measures three, not a hundred. Null = all of them,
// which is every open. `members` is filled for EVERY page either way: which
// parts the file holds is what a refusal by name has to be true about.
static std::string picDecodeAll(const std::string& path, const std::vector<uint8_t>& buf,
                                const FrameSource& stat, const std::string& onlyMember,
                                OpenDecoded& out, const std::atomic<bool>* cancel = nullptr,
                                const std::vector<int>* wanted = nullptr) {
    std::vector<imagefile::Image> imgs;
    std::string err;
    if (!imagefile::decode(path, buf, imgs, err)) return err;
    const std::string label = baseName(path);
    for (const auto& img : imgs) if (!img.member.empty()) out.named = true;
    out.frames = (int)imgs.size();
    out.fps = imgs.empty() ? 0.0 : imgs[0].fps;
    out.docs.resize(imgs.size());
    out.errs.resize(imgs.size());
    out.members.resize(imgs.size());
    for (size_t i = 0; i < imgs.size(); i++) {
        out.members[i] = imgs[i].member;
        if (out.named && !onlyMember.empty() && imgs[i].member != onlyMember) continue;
        // ...and a page nobody asked for. AFTER the member filter, so the two
        // ways of naming a part of a file (by name, by position) keep answering
        // in that order - a NAMED part is found by its name and its `wanted`
        // index is the page the landing will record for it, which is 0.
        if (wanted && std::find(wanted->begin(), wanted->end(), (int)i) == wanted->end() &&
            !(out.named && !onlyMember.empty()))
            continue;
        if (cancel && cancel->load()) return "stopped";
        // page: 0 for every NAMED part (they are parts of one page, and
        // FrameSource::fileFrame is the registry's frame index), the index
        // otherwise (the pages of a multi-page TIFF are a stack). The landing
        // below reads `named` the same way - this is the one decision about it.
        out.docs[i] = imageDocFromPicture(imgs[i], path, out.named ? 0 : (int)i, label, stat);
        if (out.docs[i]) computeMinMax(*out.docs[i]);   // measured off the UI thread
    }
    return {};
}

static std::string loadImageFile(const std::string& path, const std::string& onlyMember,
                                 OpenPre* pre) {
    // identity BEFORE the bytes (§6.2): see decodeNpyFrame. An overwrite
    // completing during a decode that can take seconds (a large .exr, a
    // multi-page TIFF) binds the OLD tuple to the OLD pixels, which is the safe
    // direction - the next open of the NEW tuple misses the registry and reads
    // the disk. Taken here rather than inside the builder for the same reason
    // npzOpenMember takes the caller's stat: one open is one generation of the
    // file, however many documents come out of it. (Or taken by the WORKER,
    // before ITS read, for that same reason - see OpenPre.)
    FrameSource preStat;
    OpenDecoded own;
    OpenDecoded* dec = nullptr;
    if (pre && pre->decoded) {
        preStat = pre->stat;
        dec = &pre->dec;
    } else {
        std::vector<uint8_t> ownBytes;
        if (pre) preStat = pre->stat;
        else {
            preStat.path = path;
            statSourceFile(preStat);
            if (!readFileBytes(path, ownBytes)) return "cannot read file";
        }
        std::string derr = picDecodeAll(path, pre ? pre->bytes : ownBytes, preStat,
                                        onlyMember, own);
        if (!derr.empty()) return derr;
        dec = &own;
    }
    const std::string label = baseName(path);
    const size_t nPic = dec->docs.size();

    // §6.2, once for however many documents this file produced: each one either
    // joins the source already resident under its tuple or registers its own.
    // AFTER addImage, never before - addImage runs computeMinMax, and no source
    // may become discoverable in the registry while it still shows the default
    // 0/1 range (the seq worker would sync those mirrors). loadNpy says the
    // same thing at the same point, for the same reason.
    const size_t firstDoc = app.images.size();
    auto registerFrom = [&]() {
        for (size_t i = firstDoc; i < app.images.size(); i++)
            shareOrRegisterSource(*app.images[i]);
    };

    // ---- named parts: one document each -------------------------------------
    if (dec->named) {
        std::vector<std::string> opened;
        for (size_t i = 0; i < nPic; i++) {
            if (!onlyMember.empty() && dec->members[i] != onlyMember) continue;
            if (!dec->docs[i]) continue;
            opened.push_back(dec->members[i].empty() ? std::string("(base)") : dec->members[i]);
            addImage(std::move(dec->docs[i]), true);
        }
        if (opened.empty())
            return onlyMember.empty()
                 ? "nothing readable in this file"
                 : "'" + onlyMember + "' is not a part of this file";
        registerFrom();
        // Say what opened, BY NAME - never silent about having produced more
        // than one document from one file. The .npz member path sets this
        // convention and this is the same sentence.
        if (opened.size() > 1) {
            std::string m = label + ": " + std::to_string(opened.size()) + " layers: ";
            for (size_t i = 0; i < opened.size(); i++) m += (i ? ", " : "") + opened[i];
            toast(m);
        }
        return {};
    }

    if (nPic == 0 || !dec->docs[0]) return "nothing readable in this file";
    if (nPic == 1) {
        addImage(std::move(dec->docs[0]), true);
        registerFrom();
        return {};
    }

    App::SeqInfo info;
    info.id = app.nextSeqId++;
    info.name = label + "  (" + std::to_string(nPic) + " frames)";
    info.sourceFps = dec->fps;       // the file's own rate, the playback default (#334)
    app.seqs.push_back(info);
    auto head = std::move(dec->docs[0]);
    head->seqId = info.id;
    head->seqIndex = 0;
    const int firstIdx = (int)app.images.size();
    addImage(std::move(head), true);
    const ImageDoc* ref = app.images[firstIdx].get();
    for (size_t f = 1; f < nPic; f++) {
        auto doc = std::move(dec->docs[f]);
        if (!doc) break;
        doc->seqId = info.id;
        doc->seqIndex = (int)f;
        doc->black = ref->black; doc->white = ref->white;   // frames stay comparable
        doc->batchId = ref->batchId;                        // a stack is in ONE batch
        doc->texDirty = true;
        doc->uid = app.nextUid++;
        app.imagesRev++;
        app.images.push_back(std::move(doc));
    }
    for (auto& s : app.seqs)
        if (s.id == info.id) s.lastImageIdx = firstIdx;
    registerFrom();
    fprintf(stderr, "picture stack: %s - %zu frames (%dx%d %dch)\n", label.c_str(),
            nPic, ref->w, ref->h, ref->ch);
    return {};
}

// ONE picture out of one file, for the background sequence loader - the same
// role decodeNpy plays, and it touches no app state for the same reason.
//
// A folder of .exr (or of .png, or of single-page .tif) is a stack, and the
// frame axis comes from the FILES: that is what makes this function's contract
// "exactly one picture". A file that holds several is refused rather than
// silently reduced to its first, because a folder of multi-page TIFFs is a
// stack of stacks and this loader has no way to be that - and dropping pages
// without a word is the failure this whole seam is arranged to avoid.
static std::unique_ptr<ImageDoc> decodeImageFileFrame(const std::string& path,
                                                      std::string& errOut) {
    // identity BEFORE the bytes (§6.2): see decodeNpyFrame, whose twin this is.
    // It used to stat AFTER the decode, which on this side of the seam is the
    // longer window of the two - a folder of .exr is decompressed frame by
    // frame on this thread - and an overwrite landing inside it would have
    // stamped the NEW disk state onto the OLD pixels, so the tuple would claim
    // bytes it never held and the next open would adopt them.
    FrameSource st;
    st.path = path;
    statSourceFile(st);
    std::vector<uint8_t> buf;
    if (!readFileBytes(path, buf)) { errOut = "cannot read file"; return {}; }
    std::vector<imagefile::Image> imgs;
    if (!imagefile::decode(path, buf, imgs, errOut)) return {};
    if (imgs.size() != 1) {
        errOut = "this file holds " + std::to_string(imgs.size()) +
                 " pictures, so it is a stack of its own and not one frame of "
                 "a folder's stack - open it on its own";
        return {};
    }
    auto im = imageDocFromPicture(imgs[0], path, 0, baseName(path), st);
    // A folder's frame is named by its FILE, never "file:layer", even when the
    // one picture in it is a named part. The frame axis here comes from the
    // files, so the file name is what distinguishes one frame from the next -
    // and the registry-adoption branch in the sequence worker names it that way
    // too, so a stack whose frames were half decoded and half adopted would
    // otherwise show two naming schemes in one list.
    im->name = baseName(path);
    return im;
}

// ---- §3.3: say it again, and mean it ----------------------------------------
// The successor to --npy-axis. Not one guess corrected by another: the reading
// is a DECLARATION, so it is remembered on the source, saved with the session,
// and applied to every frame of the stack it rebuilds.

// What re-reading COSTS, named before it happens (§3.3 requires this said in
// advance). Re-reading builds a new document with a new identity, so anything
// that pointed at the old one by identity - a compare slot pinned to it, a
// frame number that other state refers to - points at nothing afterwards.
// Empty = nothing is riding on this document and the re-read costs nothing.
static std::string npyReReadLoss(const ImageDoc* d) {
    if (!d) return {};
    std::vector<std::string> lost;
    std::string slots;
    for (const auto& q : app.images) {
        if (q->seqId != 0 ? q->seqId != d->seqId : q.get() != d) continue;
        if (app.compareBUid == q->uid) slots += slots.empty() ? "B" : ", B";
        for (size_t i = 0; i < app.cmpExtra.size(); i++)
            if (app.cmpExtra[i] == q->uid) {
                if (!slots.empty()) slots += ", ";
                slots += slotName(i);
            }
    }
    if (!slots.empty()) lost.push_back("compare slot " + slots + " unpins");
    // A crop is a rectangle in a grid the new reading may not even have, so it
    // is dropped rather than carried onto pixels it no longer describes.
    if (d->src->srcW > 0 && (d->w != d->src->srcW || d->h != d->src->srcH))
        lost.push_back("the crop is dropped (the new reading is a different grid)");
    int frames = d->seqId != 0 ? (int)framesOfSeq(d->seqId).size() : 1;
    if (frames > 1)
        lost.push_back("the stack's " + std::to_string(frames) +
                       " frames are rebuilt, so anything keyed to a frame NUMBER "
                       "(follow-frame pairing, a pinned frame) is re-established");
    if (lost.empty()) return {};
    std::string s = "re-reading rebuilds this document: ";
    for (size_t i = 0; i < lost.size(); i++) {
        if (i > 0) s += "; ";
        s += lost[i];
    }
    return s;
}

// Read the SAME file again under reading r. The old document is dropped only
// after the new one exists, so a re-read that cannot happen leaves what was on
// screen exactly where it was.
static std::string npyReReadAs(ImageDoc* d, int r) {
    if (!d || !d->src) return "no image";
    const std::string path = d->src->path, member = d->src->member;
    if (path.empty()) return "these pixels have no file to read again";
    const std::string url = d->src->remoteUrl;
    // BEFORE "not a .npy". A document opened through a peer older than protocol
    // 9 has an empty npyShape too - not because the file has no shape, but
    // because that peer has no way to say it (issue #124). Answering "not a
    // .npy" there would blame the file for a limit that belongs to the link,
    // which is the same mistake #111 fixed on the other side of this function.
    if (!url.empty() && d->src->remoteProto > 0 && d->src->remoteProto < 9)
        return rp::npyReReadTooOldText(d->src->remoteProto);
    if (d->src->npyShape.empty()) return "not a .npy: there is no other reading of it";
    if (npyReadLabel(d->src->npyShape, r).empty())
        return rp::npyNotThatWayText(d->src->npyShape);
    // A document opened through a peer re-reads THERE (issue #124). Same
    // sentence in front of it, same confirm, same loss notice - the difference
    // is only which door the second decode goes through, and it has to be the
    // peer's, because the point of the link is that the pixels never crossed it
    // in the first place.
    if (!url.empty()) {
        const int oldSeqR = d->seqId;
        const uint64_t oldUidR = d->uid;
        const int cfaR = d->cfa, patR = d->cfaPattern, lutR = d->displayLut;
        const bool colR = d->cfaColorize;
        const int batchR = d->batchId;
        const size_t beforeR = app.images.size();
        const int prevBatchR = app.loadBatchId;
        app.loadBatchId = batchR;
        const bool quietWasR = g_quietLoad;
        g_quietLoad = true;
        // Frame 0, not the frame that happens to be on screen: a different
        // reading is a different frame axis (48 frames of 1x40 where there was
        // one 40x48 picture), so "the frame the user was on" names nothing in
        // the array they are about to get.
        const bool okR = openRemote(url, false, 0, r);
        g_quietLoad = quietWasR;
        app.loadBatchId = prevBatchR;
        if (!okR || app.images.size() == beforeR)
            return "the peer could not read it that way";   // nothing was closed
        std::vector<ImageDoc*> madeR;
        for (size_t k = beforeR; k < app.images.size(); k++) madeR.push_back(app.images[k].get());
        if (oldSeqR != 0) closeStack(oldSeqR);
        else {
            for (size_t k = 0; k < app.images.size(); k++)
                if (app.images[k]->uid == oldUidR) { closeImages({ (int)k }); break; }
        }
        for (ImageDoc* m : madeR) {
            m->cfa = cfaR; m->cfaPattern = patR; m->cfaColorize = colR;
            m->displayLut = lutR;
            m->texDirty = true;
        }
        for (size_t k = 0; k < app.images.size(); k++)
            if (app.images[k].get() == madeR[0]) { app.current = (int)k; break; }
        app.imagesRev++;
        return {};
    }
    // What belongs to the FILE and not to the reading travels across; the range
    // does not, because a different reading is a different set of pixels.
    const int cfa = d->cfa, pat = d->cfaPattern, lut = d->displayLut, batch = d->batchId;
    const bool col = d->cfaColorize;
    const int oldSeq = d->seqId;
    const uint64_t oldUid = d->uid;

    const size_t before = app.images.size();
    const int prevBatch = app.loadBatchId;
    app.loadBatchId = batch;              // a re-read stays in the batch it was in
    const bool quietWas = g_quietLoad;
    g_quietLoad = true;                   // selection is set below, once
    std::string err = member.empty() ? loadNpy(path, r) : loadNpz(path, member, r);
    g_quietLoad = quietWas;
    app.loadBatchId = prevBatch;
    if (err.empty() && app.images.size() == before) err = "nothing opened";
    if (!err.empty()) return err;         // nothing was closed: the old doc stands

    std::vector<ImageDoc*> made;
    for (size_t k = before; k < app.images.size(); k++) made.push_back(app.images[k].get());
    // now, and only now, the reading it replaces goes
    if (oldSeq != 0) closeStack(oldSeq);
    else {
        for (size_t k = 0; k < app.images.size(); k++)
            if (app.images[k]->uid == oldUid) { closeImages({ (int)k }); break; }
    }
    for (ImageDoc* m : made) {
        m->cfa = cfa; m->cfaPattern = pat; m->cfaColorize = col;
        m->displayLut = lut;
        m->texDirty = true;
    }
    for (size_t k = 0; k < app.images.size(); k++)
        if (app.images[k].get() == made[0]) { app.current = (int)k; break; }
    app.imagesRev++;
    return {};
}

// The Inspector ASKS; the work happens here, between frames. Re-reading
// destroys the very document whose panel requested it, so running it inside the
// draw would pull the ground out from under the rest of that panel.
static uint64_t g_reReadAsk  = 0;            // uid whose confirm popup is up
static int      g_reReadWant = NR_NATIVE;    // the reading it is asking about
static uint64_t g_reReadGo   = 0;            // uid confirmed; runs next frame
static void pumpReRead() {
    if (!g_reReadGo) return;
    const uint64_t uid = g_reReadGo;
    const int want = g_reReadWant;
    g_reReadGo = 0; g_reReadAsk = 0; g_reReadWant = NR_NATIVE;
    ImageDoc* d = nullptr;
    for (const auto& q : app.images) if (q->uid == uid) { d = q.get(); break; }
    if (!d) return;                          // closed while the popup was up
    const std::string label = npyReadLabel(d->src->npyShape, want);
    const std::string name = baseName(d->src->path);
    std::string e = npyReReadAs(d, want);
    if (!e.empty()) toast(name + ": " + e, true);
    else            toast(name + ": read as " + label);
}

static void runProcessor(int idx) {
    ImageDoc* im = cur();
    if (!im || idx < 0 || idx >= (int)plugin_host::processors().size()) return;
    const ProcessorPluginInfo& p = plugin_host::processors()[idx];
    psFrame in = makeFrame(*im), out = {};
    char err[256] = { 0 };
    if (p.v.process(&in, &out, plugin_host::hostApi(), err, sizeof err) != 0) {
        toast(p.name + ": " + (err[0] ? err : "failed"), true);
        return;
    }
    // contract validation — a misbehaving plugin must never crash the host
    if (!out.data || out.dtype != PS_DTYPE_F32 || out.loc != PS_MEM_CPU ||
        out.ch < 1 || out.ch > 4 || out.w < 1 || out.h < 1 || out.w > 32768 || out.h > 32768 ||
        out.pitch_bytes < (size_t)out.w * out.ch * sizeof(float)) {
        if (out.data) plugin_host::frameFree(out.data);
        toast(p.name + ": plugin returned an invalid frame", true);
        return;
    }
    auto doc = std::make_unique<ImageDoc>();
    doc->name = im->name + " [" + p.name + "]";
    FrameSource& S = *doc->src;            // the plugin's result: new pixels, no file
    S.w = (int)out.w; S.h = (int)out.h; S.ch = (int)out.ch;
    S.dtype = "f32";
    doc->note = "processed by " + p.name;
    doc->cfa = out.cfa_type; doc->cfaPattern = out.cfa_pattern & 3;
    S.data.resize((size_t)out.w * out.h * out.ch);
    size_t rowFloats = (size_t)out.w * out.ch;
    for (uint32_t y = 0; y < out.h; y++)   // pitch-aware copy into the ImageDoc
        memcpy(S.data.data() + (size_t)y * rowFloats,
               (const char*)out.data + (size_t)y * out.pitch_bytes, rowFloats * sizeof(float));
    doc->syncMirrors();
    plugin_host::frameFree(out.data);      // host frees, always
    float bk = out.black, wt = out.white;
    // processed results have no file path: sessions skip them (v2: re-run recipe)
    addImage(std::move(doc));
    if (wt > bk) { cur()->black = bk; cur()->white = wt; cur()->texDirty = true; }
    toast("processed: " + cur()->name);
}
