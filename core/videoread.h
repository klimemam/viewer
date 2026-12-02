#pragma once
// core/videoread.h - a video FILE opened as one stack, decoded by the ffmpeg
// and ffprobe on PATH (issue #335). 担当: ローダ
//
// WHAT CHANGED, AND WHAT DID NOT. docs/features/media/video-support.md measured
// why a decoded 8-bit lossy frame is not DN (a known sigma_t of 40 DN16 comes
// back as 0.00) and decided that this build links no libavcodec (§4: size,
// licence, three-OS CI). Both stand. What §6 left open was condition 3 - "a
// VIEW-ONLY request, taken through a door that is not the measurement path" -
// and #335 is that request. So:
//
//   * nothing is linked: ffprobe and ffmpeg are EXTERNAL PROCESSES found on
//     PATH, exactly the way the FFV1 export already finds ffmpeg
//     (videowrite::ffmpegPath), and started through the one spawn path that
//     holds processSpawnMutex (remote::Child, #327);
//   * a LOSSLESS codec whose values can reach us bit-exact (the table below) is
//     read as measured values, the same standing as a .y4m;
//   * everything else opens as DECODED VIDEO and says so on every surface that
//     shows a value: `provenance` below is not empty, and the app prints it in
//     amber beside the numbers. §6's "values do not flow into statistics" is
//     read as "values that flow into statistics always name themselves"
//     (the 2026-12-02 ruling, video-support.md §6).
//
// NEVER THE WHOLE FILE IN MEMORY. A 1080p clip of ten thousand frames is 60 GB
// as float RGB. A Decoder holds ONE long-lived ffmpeg whose stdout is the next
// frames in order: stepping forward reads the pipe. A jump, or a step back past
// what is resident, starts a NEW ffmpeg with an ACCURATE input seek (-ss before
// -i, which decodes from the keyframe before the target and discards up to it -
// never "the nearest keyframe", which would hand back the wrong picture under
// the right number). Stepping backwards reads a CHUNK that ends at the asked
// frame, so the frames behind it are already there for the next steps back.
// What stays resident is the app's decision (core/app/video_stack.inc).
//
// Nothing here knows about App, ImageDoc or ImGui - bytes, paths and processes
// only - which is what lets the selftest drive it with a stand-in ffmpeg.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "remote.h"   // remote::Child - the one spawn path

namespace videoread {

// ---- the lossless table ------------------------------------------------------
// By ffprobe's codec_name. A codec is in this table because its bitstream
// reconstructs the stored samples EXACTLY; it is marked lossless=false here when
// it is famous enough to be mistaken for lossless and is not (ProRes 4444 XQ is
// "visually lossless": a transform codec with quantisation). A codec not in the
// table is lossy as far as this viewer knows, which is the safe direction - the
// worst case is an amber label on values that were in fact exact.
struct CodecRow {
    const char* codec;       // ffprobe codec_name
    bool lossless;
    const char* why;         // one clause, for the note and the manual's table
};
const std::vector<CodecRow>& codecTable();
const CodecRow* codecRow(const std::string& codec);

// The containers this door takes, by NAME (lower-case, dot included). The same
// list core/y4mread.cpp's videoRefusal names, so "what is a video file" is one
// answer whether it is being opened or refused.
bool isVideoName(const std::string& path);

// ---- the tools ---------------------------------------------------------------
// The argv that stands for each tool: {"<abs path>"} found on PATH, or {} when
// absent. Not cached, for videowrite::ffmpegPath's reason: a selftest points
// PATH at an empty directory to assert the absent branch, and a user may
// install ffmpeg while the viewer is open.
std::vector<std::string> ffmpegArgv();
std::vector<std::string> ffprobeArgv();
bool toolsPresent();
// TEST HOOK, setSshProgramForTest's shape: what stands for ffmpeg / ffprobe
// (`<this binary> --fake-ffmpeg`). Empty = back to PATH. Not synchronised: set
// it before anything decodes and put it back after. {""} stands for ABSENT:
// the refusal path, asserted on a machine that does have ffmpeg.
void setProgramsForTest(const std::vector<std::string>& ffmpeg,
                        const std::vector<std::string>& ffprobe);
// What is missing, as the clause a refusal carries ("no `ffmpeg` / `ffprobe` on
// PATH ..."). The way out is in it.
std::string missingToolsClause();

// ---- what a file is ----------------------------------------------------------
struct Info {
    std::string path;
    std::string container;          // ffprobe format_name ("mov,mp4,m4a,3gp,3g2,mj2")
    std::string codec;              // codec_name ("h264")
    std::string pixFmt;             // the STREAM's pix_fmt ("yuv420p")
    int w = 0, h = 0;
    std::string fpsText;            // avg_frame_rate as ffprobe wrote it ("30000/1001")
    double fps = 0;                 // ...as a number; 0 = not declared
    int frames = 0;                 // N: the video packets the demuxer will hand out
    int declaredFrames = 0;         // nb_frames as the container DECLARES it; 0 = not declared
    double startTime = 0;           // format start_time: input -ss is relative to it
    std::vector<double> ptsAbs;     // per frame, presentation order, stream seconds
    std::vector<double> t;          // ...relative to the first frame: the `time (s)` axis
    bool ptsFromRate = false;       // no packet said its time: t = k / fps, and the note says so
    // What the decode was decided to be, from the two columns above:
    bool lossless = false;          // codec in the table AND the output path is bit-exact
    int ch = 3;                     // 1 = grey / luma, 3 = RGB
    int bytesPerSample = 1;         // 1 or 2 (little-endian on the pipe)
    std::string outPixFmt;          // what ffmpeg is asked to write ("rgb24", "gray16le" ...)
    std::string filter;             // -vf, "" for none ("extractplanes=y" for lossless YUV)
    std::string dtype;              // "u8" / "u16": what reached us, for the range defaults
    // "" when lossless. Otherwise the ONE string every surface prints:
    //   decoded video (h264, yuv420p) — display-referred, not DN
    std::string provenance;
    std::string note;               // what was done, for the Inspector
    size_t frameBytes() const { return (size_t)w * h * ch * bytesPerSample; }
};
// The provenance string for a codec / pix_fmt pair - public so the selftest
// asserts the very sentence the panels draw.
std::string provenanceFor(const std::string& codec, const std::string& pixFmt);

// Ask ffprobe. false + `err` (a sentence, ffprobe's own words in it) when the
// tools are absent, the file is not a video ffprobe can read, or it has no
// video stream.
bool probe(const std::string& path, Info& out, std::string& err,
           const std::atomic<bool>* abort = nullptr);

// ---- frames -------------------------------------------------------------------
class Decoder {
public:
    explicit Decoder(const Info& info);
    ~Decoder();                       // kills the child: closing the stack ends it
    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;

    const Info& info() const { return info_; }
    // Every frame decoded on the way to k is handed over, in order, k last:
    // the frames a forward skip passes and the chunk a backward step reads
    // are not thrown away - the caller decides which of them to keep.
    using Sink = std::function<void(int index, std::vector<float>&& px)>;
    // Decode frame k (0-based). `backChunk` > 1: if k is BEHIND the pipe, start
    // that many frames earlier so the frames before k arrive in the same read.
    // false + err when the decoder cannot produce frame k - and then err says
    // what happened: the decoder's own words, and "n of N" once the stream has
    // been found to end early.
    bool fetch(int k, int backChunk, const Sink& sink, std::string& err);
    void close();                     // kill the pipe (the next fetch respawns)

    // Frames proven readable: N until the stream ends early, then n.
    int readable() const { return readable_; }
    bool truncated() const { return readable_ < info_.frames; }
    std::string truncationText() const;   // "" when not truncated

    // What the selftest counts. A forward step must NOT spawn.
    int spawns() const { return spawns_; }
    int pipePos() const { return next_; }       // the frame the pipe gives next; -1 none
    const std::vector<std::string>& lastArgv() const { return lastArgv_; }

private:
    bool spawnAt(int start, std::string& err);
    bool readOne(std::vector<float>& px, std::string& err);
    Info info_;
    remote::Child child_;
    int next_ = -1;
    int lastK_ = -1;
    int readable_ = 0;
    int spawns_ = 0;
    std::string stopWords_;           // the decoder's stderr when it stopped early
    std::vector<std::string> lastArgv_;
    std::vector<uint8_t> raw_;
};

// ---- the stand-in (selftests) -----------------------------------------------
// `<this binary> --fake-ffprobe ...` / `--fake-ffmpeg ...`: an ffprobe and an
// ffmpeg that understand exactly the arguments this file sends, over a tiny
// text-headed "video" whose frame k carries k in its first sample. It honours
// -noaccurate_seek by landing on the keyframe before the target, which is what
// lets the selftest see an inaccurate seek go red without a real codec.
// main() runs it before anything else and returns its status.
int runFake(int argc, char** argv);
// Write that stand-in file. `truncateAt` < n: the stream ends after that many
// frames and the fake decoder says so on stderr.
bool writeFakeVideo(const std::string& path, int w, int h, int n, int fpsNum, int fpsDen,
                    int gop, const std::string& codec, const std::string& pixFmt,
                    int truncateAt, std::string& err);

}  // namespace videoread
