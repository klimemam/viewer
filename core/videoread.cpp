// core/videoread.cpp - see videoread.h. 担当: ローダ
#include "videoread.h"
#include "videowrite.h"   // programOnPath: ffprobe is found the way ffmpeg is

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace videoread {

// ---------------------------------------------------------------- the table --
const std::vector<CodecRow>& codecTable() {
    static const std::vector<CodecRow> T = {
        { "ffv1",     true,  "FFV1: lossless intra-frame coding" },
        { "huffyuv",  true,  "HuffYUV: lossless Huffman coding" },
        { "ffvhuff",  true,  "FFmpeg HuffYUV: lossless" },
        { "utvideo",  true,  "Ut Video: lossless" },
        { "magicyuv", true,  "MagicYUV: lossless" },
        { "rawvideo", true,  "uncompressed" },
        { "v210",     true,  "v210: uncompressed 10-bit 4:2:2" },
        { "v410",     true,  "v410: uncompressed 10-bit 4:4:4" },
        { "r210",     true,  "r210: uncompressed 10-bit RGB" },
        { "png",      true,  "PNG frames: lossless" },
        { "qtrle",    true,  "QuickTime Animation: lossless run-length" },
        // The one people take for lossless. It is not: a DCT codec with a
        // quantiser, "visually lossless" by design - so its values are decoded,
        // not stored, and it gets the label like any other transform codec.
        { "prores",   false, "ProRes (including 4444 XQ): a quantised DCT codec, visually but not numerically lossless" },
    };
    return T;
}

const CodecRow* codecRow(const std::string& codec) {
    for (const CodecRow& r : codecTable())
        if (codec == r.codec) return &r;
    return nullptr;
}

bool isVideoName(const std::string& path) {
    static const char* const EXTS[] = {
        ".mp4", ".m4v", ".mov", ".mkv", ".webm", ".avi", ".wmv", ".flv", ".mpg",
        ".mpeg", ".m2v", ".ts", ".m2ts", ".mts", ".3gp", ".ogv", ".264", ".h264",
        ".avc", ".265", ".hevc",
    };
    std::string low = path;
    for (char& c : low) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    const size_t slash = low.find_last_of("/\\");
    for (const char* e : EXTS) {
        const size_t n = strlen(e);
        if (low.size() >= n && low.compare(low.size() - n, n, e) == 0 &&
            (slash == std::string::npos || low.size() - n > slash + 1))
            return true;
    }
    return false;
}

// ---------------------------------------------------------------- the tools --
static std::vector<std::string> g_ffmpegForTest, g_ffprobeForTest;

void setProgramsForTest(const std::vector<std::string>& ffmpeg,
                        const std::vector<std::string>& ffprobe) {
    g_ffmpegForTest = ffmpeg;
    g_ffprobeForTest = ffprobe;
}

// {""} is the test hook's ABSENT: "there is no such program", whatever PATH says.
static std::vector<std::string> hooked(const std::vector<std::string>& v) {
    return v.size() == 1 && v[0].empty() ? std::vector<std::string>{} : v;
}

std::vector<std::string> ffmpegArgv() {
    if (!g_ffmpegForTest.empty()) return hooked(g_ffmpegForTest);
    const std::string p = videowrite::ffmpegPath();
    return p.empty() ? std::vector<std::string>{} : std::vector<std::string>{ p };
}
std::vector<std::string> ffprobeArgv() {
    if (!g_ffprobeForTest.empty()) return hooked(g_ffprobeForTest);
    const std::string p = videowrite::programOnPath("ffprobe");
    return p.empty() ? std::vector<std::string>{} : std::vector<std::string>{ p };
}
bool toolsPresent() { return !ffmpegArgv().empty() && !ffprobeArgv().empty(); }

std::string missingToolsClause() {
    const bool ff = !ffmpegArgv().empty(), fp = !ffprobeArgv().empty();
    std::string which = !ff && !fp ? "no `ffmpeg` and no `ffprobe`"
                      : !ff        ? "no `ffmpeg`"
                                   : "no `ffprobe`";
    return which + " on PATH. Put both on PATH and this viewer opens the file "
           "VIEW-ONLY: one stack, frame by frame, every value labelled "
           "\"decoded video - display-referred, not DN\" (it links no codec of "
           "its own; ffmpeg decodes, as an external program).";
}

// ---------------------------------------------------------------- pix_fmt ----
namespace {

bool startsWith(const std::string& s, const char* p) { return s.compare(0, strlen(p), p) == 0; }

// Bits per sample a pix_fmt name stores. "yuv420p10le" 10, "gray16le" 16,
// "rgb48le" 16, "rgb24" 8, "yuv420p" 8, "nv12" 8, "p010le" 10.
int depthOf(const std::string& pf) {
    if (startsWith(pf, "nv")) return 8;
    if (startsWith(pf, "p0") || startsWith(pf, "p2") || startsWith(pf, "p4")) {   // p010le, p016le
        int d = atoi(pf.c_str() + 2);
        return d > 8 ? d : 8;
    }
    std::string s = pf;
    if (s.size() > 2 && (s.compare(s.size() - 2, 2, "le") == 0 || s.compare(s.size() - 2, 2, "be") == 0))
        s.resize(s.size() - 2);
    size_t e = s.size();
    while (e > 0 && isdigit((unsigned char)s[e - 1])) e--;
    if (e == s.size()) return 8;                      // no trailing number
    const int n = atoi(s.c_str() + e);
    const bool packedRgb = startsWith(pf, "rgb") || startsWith(pf, "bgr") ||
                           startsWith(pf, "argb") || startsWith(pf, "abgr") ||
                           startsWith(pf, "0rgb") || startsWith(pf, "0bgr");
    if (packedRgb) {
        if (n == 0 || n == 24 || n == 32 || n == 8 || n == 4) return 8;
        if (n == 48 || n == 64) return 16;
        return n > 8 ? n : 8;
    }
    if (n <= 1) return 8;                             // "yuva420p"... nothing after p
    return n;
}

bool isGrayFmt(const std::string& pf) {
    return startsWith(pf, "gray") || startsWith(pf, "ya8") || startsWith(pf, "ya16") ||
           startsWith(pf, "monow") || startsWith(pf, "monob");
}
bool isRgbFmt(const std::string& pf) {
    for (const char* p : { "rgb", "bgr", "gbr", "argb", "abgr", "0rgb", "0bgr", "x2rgb",
                           "x2bgr", "pal8" })
        if (startsWith(pf, p)) return true;
    return false;
}
bool isFloatFmt(const std::string& pf) { return pf.find("f32") != std::string::npos ||
                                                pf.find("f16") != std::string::npos; }

std::string fmtSec(double s) {
    char b[48];
    snprintf(b, sizeof b, "%.6f", s);
    return b;
}

// The last lines of a tool's stderr that say anything, joined.
std::string gist(const std::string& text, size_t keepLines = 3) {
    std::vector<std::string> keep;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) keep.push_back(line);
    }
    std::string out;
    for (size_t i = keep.size() > keepLines ? keep.size() - keepLines : 0; i < keep.size(); i++) {
        if (!out.empty()) out += " / ";
        out += keep[i];
    }
    return out;
}

double parseRate(const std::string& r) {
    const size_t sl = r.find('/');
    if (sl == std::string::npos) return atof(r.c_str());
    const double num = atof(r.substr(0, sl).c_str()), den = atof(r.substr(sl + 1).c_str());
    return den > 0 ? num / den : 0;
}

bool runTool(const std::vector<std::string>& argv, std::string& out, std::string& errText,
             int& code, std::string& err, const std::atomic<bool>* abort) {
    remote::Child c;
    c.setAbort(abort);
    c.setIdleTimeout(60.0);           // a probe of a slow share still sends bytes
    if (!c.start(argv, err)) return false;
    const bool ok = c.readAll(out, (size_t)256 << 20);
    code = c.wait(5.0);
    errText = c.stderrText();
    c.stop();
    if (!ok) {
        err = abort && abort->load() ? "stopped" : "ffprobe did not finish (no output for 60 s)";
        return false;
    }
    return true;
}

}  // namespace

std::string provenanceFor(const std::string& codec, const std::string& pixFmt) {
    return "decoded video (" + codec + ", " + pixFmt + ") — display-referred, not DN";
}

// ---------------------------------------------------------------- probe ------
bool probe(const std::string& path, Info& I, std::string& err, const std::atomic<bool>* abort) {
    I = Info{};
    I.path = path;
    const std::vector<std::string> fp = ffprobeArgv();
    if (fp.empty() || ffmpegArgv().empty()) { err = missingToolsClause(); return false; }

    // 1. The stream and the container, in key=value lines.
    std::vector<std::string> a = fp;
    for (const char* s : { "-v", "error", "-select_streams", "v:0", "-show_entries",
                           "stream=codec_name,pix_fmt,width,height,avg_frame_rate,r_frame_rate,nb_frames"
                           ":format=format_name,start_time",
                           "-of", "default=noprint_wrappers=1" })
        a.push_back(s);
    a.push_back(path);
    std::string out, etext;
    int code = -1;
    if (!runTool(a, out, etext, code, err, abort)) return false;
    std::map<std::string, std::string> kv;
    {
        std::istringstream in(out);
        std::string line;
        while (std::getline(in, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            const size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = line.substr(0, eq);
            if (!kv.count(k)) kv[k] = line.substr(eq + 1);
        }
    }
    if (code != 0 || kv["codec_name"].empty()) {
        const std::string g = gist(etext);
        err = code != 0 ? "ffprobe could not read it as video" + (g.empty() ? std::string() : ": " + g)
                        : "ffprobe found no video stream in it";
        return false;
    }
    I.codec = kv["codec_name"];
    I.pixFmt = kv["pix_fmt"];
    I.w = atoi(kv["width"].c_str());
    I.h = atoi(kv["height"].c_str());
    I.container = kv["format_name"];
    I.fpsText = kv["avg_frame_rate"];
    I.fps = parseRate(I.fpsText);
    if (!(I.fps > 0)) { I.fpsText = kv["r_frame_rate"]; I.fps = parseRate(I.fpsText); }
    if (!(I.fps > 0) || !std::isfinite(I.fps)) { I.fps = 0; I.fpsText.clear(); }
    I.declaredFrames = atoi(kv["nb_frames"].c_str());
    {
        const std::string st = kv["start_time"];
        I.startTime = st.empty() || st == "N/A" ? 0.0 : atof(st.c_str());
    }
    if (I.w < 1 || I.h < 1 || I.w > 32768 || I.h > 32768) {
        err = "ffprobe reports a " + std::to_string(I.w) + "x" + std::to_string(I.h) +
              " picture, which this viewer will not allocate";
        return false;
    }
    if (I.pixFmt.empty() || I.pixFmt == "unknown") {
        err = "ffprobe names no pixel format for its video stream (" + I.codec + ")";
        return false;
    }

    // 2. The frames: one line per video PACKET, demuxed only (nothing is
    // decoded, so this is the speed of reading the file). Packets come in
    // DECODE order; their presentation times, sorted, are the frame axis. A
    // packet the container marks discarded (an edit list trimming the head) is
    // not a frame anybody will see and is not counted.
    a = fp;
    for (const char* s : { "-v", "error", "-select_streams", "v:0", "-show_entries",
                           "packet=pts_time,dts_time,flags", "-of", "csv=p=0" })
        a.push_back(s);
    a.push_back(path);
    if (!runTool(a, out, etext, code, err, abort)) return false;
    std::vector<double> pts;
    int noTime = 0, total = 0;
    {
        std::istringstream in(out);
        std::string line;
        while (std::getline(in, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (line.empty()) continue;
            std::vector<std::string> f;
            size_t b = 0;
            for (;;) {
                const size_t c = line.find(',', b);
                f.push_back(line.substr(b, c == std::string::npos ? std::string::npos : c - b));
                if (c == std::string::npos) break;
                b = c + 1;
            }
            const std::string flags = f.size() > 2 ? f[2] : std::string();
            if (flags.find('D') != std::string::npos) continue;
            total++;
            const std::string& p = !f.empty() && f[0] != "N/A" && !f[0].empty() ? f[0]
                                 : f.size() > 1 ? f[1] : std::string();
            if (p.empty() || p == "N/A") { noTime++; continue; }
            pts.push_back(atof(p.c_str()));
        }
    }
    if (total == 0) {
        const std::string g = gist(etext);
        err = "ffprobe lists no video frames in it" + (g.empty() ? std::string() : ": " + g);
        return false;
    }
    I.frames = total;
    if (noTime > 0 || (int)pts.size() != total) {
        // Some packet would not say when it is shown (raw elementary streams,
        // AVI's packed B-frames). Then the only clock is the declared rate, and
        // the note says the axis came from it rather than from the file.
        I.ptsFromRate = true;
        const double fps = I.fps > 0 ? I.fps : 25.0;
        I.ptsAbs.resize((size_t)total);
        for (int k = 0; k < total; k++) I.ptsAbs[(size_t)k] = I.startTime + k / fps;
    } else {
        std::sort(pts.begin(), pts.end());
        I.ptsAbs = pts;
    }
    I.t.resize(I.ptsAbs.size());
    for (size_t k = 0; k < I.ptsAbs.size(); k++) I.t[k] = I.ptsAbs[k] - I.ptsAbs[0];
    if (!(I.fps > 0) && I.t.size() > 1 && I.t.back() > 0) {
        I.fps = (I.t.size() - 1) / I.t.back();
        char b[32];
        snprintf(b, sizeof b, "%.6g", I.fps);
        I.fpsText = b;
    }

    // 3. What reaches us, and whether it is a measurement.
    const CodecRow* row = codecRow(I.codec);
    const int depth = depthOf(I.pixFmt);
    const bool gray = isGrayFmt(I.pixFmt), rgb = isRgbFmt(I.pixFmt);
    const bool yuv = !gray && !rgb;
    if (isFloatFmt(I.pixFmt)) {
        err = "a floating-point pixel format (" + I.pixFmt + ") - not one this door reads";
        return false;
    }
    std::string how;
    if (row && row->lossless && (gray || yuv)) {
        // The luma plane exactly as stored - the .y4m rule (core/y4mread.h):
        // making colour out of subsampled chroma is interpolation, and an
        // interpolated value is not a measurement. extractplanes copies the
        // plane; a -pix_fmt conversion would rescale or range-convert it.
        I.lossless = true;
        I.ch = 1;
        I.bytesPerSample = depth > 8 ? 2 : 1;
        I.outPixFmt = depth > 8 ? "gray" + std::to_string(depth) + "le" : "gray";
        if (depth == 16) I.outPixFmt = "gray16le";
        if (yuv) I.filter = "extractplanes=y";
        how = std::to_string(depth) + "-bit " + (yuv ? "luma plane" : "grey") +
              (yuv ? " (chroma present, NOT read - an interpolated colour is not a measurement)" : "") +
              "; " + row->why + " - values are as stored";
    } else if (row && row->lossless && rgb && depth == 8) {
        I.lossless = true;
        I.ch = 3;
        I.bytesPerSample = 1;
        I.outPixFmt = "rgb24";
        how = "8-bit RGB; " + std::string(row->why) + " - values are as stored";
    } else {
        I.lossless = false;
        I.ch = gray ? 1 : 3;
        I.bytesPerSample = depth > 8 ? 2 : 1;
        I.outPixFmt = gray ? (depth > 8 ? "gray16le" : "gray") : (depth > 8 ? "rgb48le" : "rgb24");
        I.provenance = provenanceFor(I.codec, I.pixFmt);
        how = std::string(gray ? "grey" : "RGB") + " as ffmpeg converts it to " + I.outPixFmt +
              (row && !row->lossless ? std::string("; ") + row->why
               : row ? std::string("; ") + row->why + ", but " + I.pixFmt +
                       " reaches " + I.outPixFmt + " only through a rescale"
                     : std::string("; a lossy codec")) +
              " - the values are a PICTURE of the scene, not the sensor's numbers";
    }
    I.dtype = I.bytesPerSample == 2 ? "u16" : "u8";
    char fr[64] = "";
    if (I.fps > 0) snprintf(fr, sizeof fr, ", %.6g fps", I.fps);
    I.note = I.codec + " " + I.pixFmt + " in " + I.container + fr + ", decoded by ffmpeg: " +
             how + ". Time axis: " +
             (I.ptsFromRate ? "from the declared frame rate (packets carry no presentation time)"
                            : "each frame's presentation time") + ".";
    if (I.declaredFrames > 0 && I.declaredFrames != I.frames)
        I.note += " The container declares " + std::to_string(I.declaredFrames) +
                  " frames; " + std::to_string(I.frames) + " were found.";
    return true;
}

// ---------------------------------------------------------------- Decoder ----
// -fps_mode is ffmpeg 5.1's name for what -vsync used to be. Asked with the new
// spelling first and the old one once the new one is refused: rawvideo has no
// timestamps, so without PASSTHROUGH ffmpeg would duplicate or drop frames to
// make a constant rate - and frame k on the pipe would stop being frame k.
static int g_fpsModeSpelling = 0;   // 0 "-fps_mode", 1 "-vsync"

Decoder::Decoder(const Info& info) : info_(info), readable_(info.frames) {}
Decoder::~Decoder() { close(); }

void Decoder::close() {
    child_.stop();
    next_ = -1;
}

std::string Decoder::truncationText() const {
    if (!truncated()) return {};
    std::string s = "the decoder stopped after frame " + std::to_string(readable_) + " - " +
                    std::to_string(readable_) + " of " + std::to_string(info_.frames) +
                    " frames could be decoded";
    if (!stopWords_.empty()) s += " (ffmpeg: " + stopWords_ + ")";
    return s;
}

bool Decoder::spawnAt(int start, std::string& err) {
    close();
    std::vector<std::string> a = ffmpegArgv();
    if (a.empty()) { err = missingToolsClause(); return false; }
    for (const char* s : { "-nostdin", "-hide_banner", "-v", "error" }) a.push_back(s);
    if (start > 0) {
        // ACCURATE input seek: -ss before -i decodes from the keyframe before
        // the target and discards every frame up to it. The target is the
        // midpoint between frame start-1 and frame start, so a timestamp that
        // rounds a microsecond either way still lands on `start`.
        double T;
        if (info_.ptsFromRate || info_.ptsAbs.size() != (size_t)info_.frames) {
            const double fps = info_.fps > 0 ? info_.fps : 25.0;
            T = (start - 0.5) / fps;
        } else {
            T = 0.5 * (info_.ptsAbs[(size_t)start - 1] + info_.ptsAbs[(size_t)start]) - info_.startTime;
        }
        if (T < 0) T = 0;
        a.push_back("-ss");
        a.push_back(fmtSec(T));
    }
    a.push_back("-i");
    a.push_back(info_.path);
    a.push_back("-map");
    a.push_back("0:v:0");
    if (!info_.filter.empty()) { a.push_back("-vf"); a.push_back(info_.filter); }
    a.push_back(g_fpsModeSpelling == 0 ? "-fps_mode" : "-vsync");
    a.push_back("passthrough");
    for (const char* s : { "-f", "rawvideo", "-pix_fmt" }) a.push_back(s);
    a.push_back(info_.outPixFmt);
    a.push_back("-");
    lastArgv_ = a;
    std::string e;
    if (!child_.start(a, e)) { err = "could not start ffmpeg: " + e; return false; }
    child_.setIdleTimeout(30.0);
    spawns_++;
    next_ = start;
    return true;
}

bool Decoder::readOne(std::vector<float>& px, std::string& err) {
    const size_t nb = info_.frameBytes();
    raw_.resize(nb);
    size_t got = 0;
    if (!child_.readExact(raw_.data(), nb, &got)) {
        // Did the pipe END, or did it go quiet? Only an end is a fact about
        // the file; quiet is a fact about this read, and it is said as such.
        const int code = child_.wait(2.0);
        const std::string g = gist(child_.stderrText());
        const int at = next_;
        close();
        if (code < 0) {
            err = "ffmpeg stopped answering while decoding frame " + std::to_string(at + 1) +
                  " (nothing for 30 s)";
            return false;
        }
        if (at >= 0 && at < readable_) readable_ = at;
        stopWords_ = g;
        err = truncationText();
        if (err.empty())
            err = "ffmpeg produced no frame " + std::to_string(at + 1) +
                  (g.empty() ? std::string() : " (ffmpeg: " + g + ")");
        return false;
    }
    px.resize((size_t)info_.w * info_.h * info_.ch);
    if (info_.bytesPerSample == 1) {
        for (size_t i = 0; i < px.size(); i++) px[i] = (float)raw_[i];
    } else {
        for (size_t i = 0; i < px.size(); i++)
            px[i] = (float)((uint32_t)raw_[2 * i] | ((uint32_t)raw_[2 * i + 1] << 8));
    }
    return true;
}

bool Decoder::fetch(int k, int backChunk, const Sink& sink, std::string& err) {
    if (k < 0 || k >= info_.frames) {
        err = "frame " + std::to_string(k + 1) + " is outside 1.." + std::to_string(info_.frames);
        return false;
    }
    if (k >= readable_) { err = truncationText(); return false; }
    // How far ahead of the pipe a step may be and still be READ rather than
    // SEEKED to. A seek costs a process start plus the decode from the
    // keyframe before the target, so a short hop forward is cheaper read; a
    // long one is not. #334's fast playback skips frames by small strides and
    // stays on the pipe.
    const int kMaxSkip = 16;
    const bool backward = lastK_ >= 0 && k < lastK_;
    const bool streamable = next_ >= 0 && child_.started() && k >= next_ && k - next_ <= kMaxSkip;
    for (int attempt = 0; attempt < 2; attempt++) {
        bool fresh = false;
        if (!streamable || attempt > 0) {
            int start = k;
            if (backward && backChunk > 1) start = std::max(0, k - backChunk + 1);
            if (!spawnAt(start, err)) return false;
            fresh = true;
        }
        const int from = next_;
        bool failed = false;
        while (next_ <= k) {
            std::vector<float> px;
            if (!readOne(px, err)) { failed = true; break; }
            const int idx = next_++;
            sink(idx, std::move(px));
        }
        if (!failed) { lastK_ = k; return true; }
        // A first read that died on the option's name: an ffmpeg older than
        // 5.1. Once, with the old spelling, from the same frame.
        if (fresh && next_ < 0 && from >= 0 && g_fpsModeSpelling == 0 &&
            stopWords_.find("fps_mode") != std::string::npos) {
            g_fpsModeSpelling = 1;
            readable_ = info_.frames;
            stopWords_.clear();
            continue;
        }
        return false;
    }
    return false;
}

// ---------------------------------------------------------------- the fake ---
namespace {

struct FakeHdr {
    int w = 0, h = 0, n = 0, num = 30, den = 1, gop = 10, trunc = 0;
    std::string codec, pixFmt;
};

bool readFakeHdr(const std::string& path, FakeHdr& H) {
    std::ifstream f(path, std::ios::binary);
    std::string magic;
    int ver = 0;
    if (!(f >> magic >> ver) || magic != "VIEWER-FAKE-VIDEO" || ver != 1) return false;
    return (bool)(f >> H.w >> H.h >> H.n >> H.num >> H.den >> H.gop >> H.codec >> H.pixFmt >> H.trunc);
}

void outBinary() {
#if defined(_WIN32)
    _setmode(_fileno(stdout), _O_BINARY);
#endif
}

int fakeProbe(const std::vector<std::string>& args) {
    if (args.empty()) { fprintf(stderr, "fake ffprobe: no input\n"); return 1; }
    FakeHdr H;
    if (!readFakeHdr(args.back(), H)) {
        fprintf(stderr, "%s: Invalid data found when processing input\n", args.back().c_str());
        return 1;
    }
    bool packets = false;
    for (const std::string& a : args) if (a.find("packet=") != std::string::npos) packets = true;
    outBinary();
    if (!packets) {
        printf("codec_name=%s\nwidth=%d\nheight=%d\npix_fmt=%s\nr_frame_rate=%d/%d\n"
               "avg_frame_rate=%d/%d\nnb_frames=%d\nformat_name=fake\nstart_time=0.000000\n",
               H.codec.c_str(), H.w, H.h, H.pixFmt.c_str(), H.num, H.den, H.num, H.den, H.n);
        return 0;
    }
    // A discarded packet ahead of the stream (an edit list's trim) and B-frame
    // style DECODE order - 0, 2, 1, 4, 3 ... - so the probe has to drop one and
    // sort the rest, as it must for a real H.264.
    printf("%.6f,%.6f,K_D\n", -(double)H.den / H.num, -2.0 * H.den / H.num);
    std::vector<int> order;
    order.push_back(0);
    for (int k = 1; k < H.n; k += 2) {
        if (k + 1 < H.n) { order.push_back(k + 1); order.push_back(k); }
        else order.push_back(k);
    }
    for (int k : order)
        printf("%.6f,%.6f,%s\n", (double)k * H.den / H.num, (double)(k - 1) * H.den / H.num,
               k % H.gop == 0 ? "K__" : "___");
    return 0;
}

int fakeMpeg(const std::vector<std::string>& args) {
    std::string in, pf, vf;
    double ss = -1;
    bool inaccurate = false;
    for (size_t i = 0; i < args.size(); i++) {
        const std::string& a = args[i];
        auto next = [&]() { return i + 1 < args.size() ? args[++i] : std::string(); };
        if (a == "-ss") ss = atof(next().c_str());
        else if (a == "-noaccurate_seek") inaccurate = true;
        else if (a == "-i") in = next();
        else if (a == "-pix_fmt") pf = next();
        else if (a == "-vf") vf = next();
        else if (a == "-fps_mode" || a == "-vsync" || a == "-map" || a == "-f" || a == "-v") next();
    }
    FakeHdr H;
    if (in.empty() || !readFakeHdr(in, H)) {
        fprintf(stderr, "%s: Invalid data found when processing input\n", in.c_str());
        return 1;
    }
    int bps = 1, ch = 1;
    if (pf == "rgb24") ch = 3;
    else if (pf == "rgb48le") { ch = 3; bps = 2; }
    else if (pf == "gray") {}
    else if (pf.compare(0, 4, "gray") == 0) bps = 2;
    else { fprintf(stderr, "fake ffmpeg: pix_fmt %s not faked\n", pf.c_str()); return 1; }
    int start = 0;
    if (ss > 0) {
        while (start < H.n && (double)start * H.den / H.num < ss - 1e-9) start++;
        if (inaccurate) start -= start % H.gop;       // the keyframe at or before
    }
    const int end = H.trunc > 0 && H.trunc < H.n ? H.trunc : H.n;
    outBinary();
    std::vector<uint8_t> buf((size_t)H.w * H.h * ch * bps);
    for (int k = start; k < end; k++) {
        for (size_t i = 0; i < (size_t)H.w * H.h; i++)
            for (int c = 0; c < ch; c++) {
                const size_t o = (i * ch + c) * bps;
                if (bps == 1) buf[o] = (uint8_t)((k + i * 7 + c * 50) & 0xFF);
                else {
                    const uint32_t v = ((uint32_t)k * 1000u + (uint32_t)i + (uint32_t)c * 7u) & 0xFFFFu;
                    buf[o] = (uint8_t)(v & 0xFF);
                    buf[o + 1] = (uint8_t)(v >> 8);
                }
            }
        if (fwrite(buf.data(), 1, buf.size(), stdout) != buf.size()) return 0;   // reader left
    }
    fflush(stdout);
    if (end < H.n)
        fprintf(stderr, "[fake @ 0x0] Invalid NAL unit size: the stream ends inside frame %d\n",
                end + 1);
    return 0;
}

}  // namespace

int runFake(int argc, char** argv) {
    std::vector<std::string> args;
    int mode = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--fake-ffprobe")) { mode = 1; continue; }
        if (!strcmp(argv[i], "--fake-ffmpeg")) { mode = 2; continue; }
        args.push_back(argv[i]);
    }
    return mode == 1 ? fakeProbe(args) : mode == 2 ? fakeMpeg(args) : 2;
}

bool writeFakeVideo(const std::string& path, int w, int h, int n, int fpsNum, int fpsDen,
                    int gop, const std::string& codec, const std::string& pixFmt,
                    int truncateAt, std::string& err) {
    std::ofstream f(path, std::ios::binary);
    if (!f) { err = "cannot write " + path; return false; }
    f << "VIEWER-FAKE-VIDEO 1 " << w << " " << h << " " << n << " " << fpsNum << " " << fpsDen
      << " " << gop << " " << codec << " " << pixFmt << " " << truncateAt << "\n";
    return (bool)f;
}

}  // namespace videoread
