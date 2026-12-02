// viewer v0.1 — native image viewer for engineering data
// Features: .npy / .bin/.raw / .png/.jpg loading, hover pixel inspection, rulers,
//           zoom/pan, black/white point normalization.
#if defined(__APPLE__)
  #define GL_SILENCE_DEPRECATION
  #include <OpenGL/gl3.h>            // 3.2+ core declarations
#elif defined(_WIN32)
  #define WIN32_LEAN_AND_MEAN
  #define NOMINMAX
  #include <windows.h>               // GL/gl.h needs APIENTRY/WINGDIAPI
  #include <GL/gl.h>
#else
  #include <GL/gl.h>
#endif
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include "imgui.h"
#include "imgui_internal.h"          // DockBuilder for the default layout
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "portable-file-dialogs.h"
#include "plugin_host.h"
#include "miniz.h"                   // deflate for compressed .npz members
#include "ui_theme.h"
#include "version.h"                 // the commit this binary was built from
#include "remote.h"
#include "adapter.h"                 // running an input adapter (docs/features/adapters/input-adapters.md §4)
#include "spawn_lock.h"              // every fork / CreateProcess here takes it (#327)
#include "imagefile.h"               // PNG / JPEG / TIFF, behind one seam
#include "remote_proto.h"
#include "vstream.h"                 // the reader stream's tree check, shared with the peer
#include "setfold.h"                 // the fold half of a set analysis, shared with the peer
#include "app_icon.h"
#include "window_frame.h"

#include <algorithm>
#include <map>
#include <set>              // remoteRawSameSize's group dedupe
#include <atomic>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <csignal>
#include <fstream>
// low-level IO for the crash handler: it must not go through iostreams
#include <fcntl.h>
#include <sys/stat.h>
#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#include <sys/wait.h>              // the detached double-fork in spawnDetached
#endif
#if defined(__APPLE__)
#include <sys/sysctl.h>           // sysctlbyname for the physical-memory budget
#include <mach-o/dyld.h>          // _NSGetExecutablePath: selfExePath has no /proc here
#endif
#include <memory>
#include <unordered_map>
#include <unordered_set>              // residentImageBytes: dedupe by srcId
#include <mutex>
#include <condition_variable>
#include <limits>
#include <iomanip>
#include <array>
#include <sstream>
#include <string>
#include <chrono>
#include <ctime>                      // wall-clock stamp on measurement results
#include <thread>
#include <vector>

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif

// state.h first (P6): self-contained, and util.inc below uses its pathFromUtf8.
#include "app/state.h"
// THE App instance. state.h declares it extern; the definition stays in the
// spine (docs/background/project/split-plan.md §6) — external linkage since P6, so the real TUs
// state.h exists for (core/analysis/, #84) link against this one object.
App app;

// P7 (docs/background/project/split-plan.md §3): Browse compiles as its own two TUs
// (core/browse/nav.cpp, core/browse/panel.cpp). What the spine, the fragments
// below and the selftests inside main() may call of it is declared in
// browse.h; the seam the browse side calls back through is g_browseHost
// (host.h), filled at the end of the include block where all fifteen targets
// are visible. host.h also declares the viewer-side helpers the browse TUs
// call by name (and owns struct PathSeg), so it precedes util.inc.
#include "browse/host.h"
#include "browse/browse.h"

#include "app/util.inc"

#include "app/remote_client.inc"

#include "app/series_model.inc"

#include "app/annotations.inc"

#include "app/plugin_glue.inc"

#include "app/loader_npz.inc"

#include "app/loader_npy_raw.inc"

// How big to draw the UI (#257). Pure arithmetic over a coordinate system, a
// content scale and an override - it touches neither GLFW nor App - so it goes
// in before session.inc, which is the first file that needs the answer
// (fitSavedWindow's caller) and long before startup bakes the font with it.
#include "app/uiscale.inc"

// session.inc restores two settings before settings.inc defines the origin
// ledger.  Resolve them by canonical path once that ledger is available.
static void settingsOriginSessionPath(const char* path);
// ...and it must be able to say "these settings moved because a DOCUMENT was
// read, not because a hand moved a control", for the same reason and in the same
// direction: the watcher that notices GUI changes lives one file later.
static void settingsResyncGuiSnapshot();

#include "app/session.inc"

// settings.jsonc (issue #50 stage 1, docs/features/settings/settings-inventory.md). AFTER
// session.inc, which owns viewerConfigDir() - the settings file deliberately
// does NOT resolve the config directory a third time (§3.4 already carries two
// copies of that rule, board row 185). BEFORE open_dispatch.inc, which asks it
// for the peer's repo URL (判断17).
#include "app/settings.inc"

#include "app/sequence.inc"
// A video file as one stack (#335): its frame documents, the decoder behind
// them and the residency of their pixels. After sequence.inc for seqMemBudget
// and selectImage's neighbours; before open_dispatch.inc, which lands it.
#include "app/video_stack.inc"

// A whole STACK out as a lossless video (issue #253), at the levels on screen.
// Here rather than beside saveViewPng in export.inc because the subject is a
// STACK: it needs framesOfSeq and seqInfo, and export.inc is included from
// remote_client.inc, long before sequence.inc defines either. Everything it
// exports THROUGH - exportRefusalFor, exportHighlightNote, renderDocRGBA - is
// already in scope from there, which is the point: one mapping, one refusal.
#include "app/export_video.inc"

#include "app/temporal_model.inc"

// The detrend STAGE (docs/features/analysis/flat-field-stats.md 判断6/7): pure, no app state,
// and BEFORE setanalysis.inc because that file gets its cutoff wording and its
// shading figure from here - one definition of what was done to the pixels,
// and one spelling of how it is declared.
#include "app/detrend.inc"

#include "app/setanalysis.inc"

#include "app/setanalysis_remote.inc"

#include "app/open_dispatch.inc"
// Watch (docs/features/watch/watch-design.md): after open_dispatch because the [Reload] its
// line offers is that file's reloadStackFromDisk, and after sequence.inc
// because the membership it re-derives every poll uses that file's sibling rule.
#include "app/watch.inc"
// Playing a stack like a video (#334): after sequence.inc (selectImage,
// framesOfSeq) and remote_client.inc (the fetch queue it reads ahead in).
#include "app/playback.inc"

// ---------------------------------------------------------------- view helpers
static bool tileEngaged();   // fwd: defined with the tile geometry below
static void fitToCanvas(ImVec2 canvasSize) {
    ImageDoc* im = cur();
    if (!im || canvasSize.x < 10 || canvasSize.y < 10) return;
    // Fit spans the LARGER dimensions of what is on screen (user decision,
    // 2026-07-30): every side shares one view anchored at image (0,0), so
    // fitting A alone crops a bigger B. The extras join the union exactly when
    // the tiles have them on screen. Compare off: A alone, as always.
    float w = (float)im->w, h = (float)im->h;
    if (ImageDoc* b = cmpB()) {
        w = std::max(w, (float)b->w);
        h = std::max(h, (float)b->h);
    }
    if (tileEngaged())
        for (const ResolvedSlot& rs : resolveSlots()) {
            w = std::max(w, (float)rs.doc->w);
            h = std::max(h, (float)rs.doc->h);
        }
    app.view.zoom = std::min(canvasSize.x / w, canvasSize.y / h) * 0.97f;
    app.view.center = ImVec2(w * 0.5f, h * 0.5f);
}

// One pixel value, printed. THE DIGITS MUST BE EARNED.
//
// An integer dtype prints "%.0f", which spells every digit of the float it is
// handed and therefore claims all of them. float32 carries a 24-bit
// significand, so it holds every integer up to 2^24 and then starts landing on
// the wrong one: a u32 file holding 16777217 arrives here as 16777216.0f and
// used to print "16777217"'s neighbour as if it were the file's number, and a
// file holding 4294967295 printed "4294967296" - a value a u32 cannot even
// take. Silently. That is the defect: not that the viewer narrows (that is a
// storage decision, and rp::F32Loss measures what it costs), but that the
// narrowed number was presented with the authority of an exact one.
//
// So from the boundary up, the digits get a "~". The marker means "this
// program cannot vouch for these digits", and the boundary is where that
// becomes true - which is AT 2^24 and not above it. 2^24 itself is exactly
// representable, but so is nothing between it and 2^24+2, so a file holding
// 2^24+1 rounds (ties to even) onto exactly 2^24 and is then indistinguishable
// from a file that really held 2^24. 2^24-1 has no such neighbour and is
// unambiguous. The rule is therefore |v| >= 2^24, and it is about what can be
// CONCLUDED from the float in hand, never about what the file happened to say -
// 16777218 is representable and is still marked, because the program cannot
// know it was not 16777217. u8/u16/i8/i16/bool can never reach the boundary, so
// nothing but u32/i32 is ever marked.
//
// The float branch is left alone: %.5g claims five significant digits and
// float32 carries about seven, so it over-claims nothing. What f64 loses is
// therefore not visible HERE (it is in the ROI mean, the histogram bins and
// every export) and is declared per array instead, by the Inspector, from the
// census the decoders recorded.
static std::string fmtVal(float v, const std::string& dtype) {
    char b[64];
    if (dtype == "u8" || dtype == "u16" || dtype == "i8" || dtype == "i16" ||
        dtype == "u32" || dtype == "i32" || dtype == "bool")
        // Only a FINITE value past the boundary is marked. "nan" and "inf"
        // already say they are not a measurement, and "~nan" would be a marker
        // on a word rather than on digits.
        snprintf(b, 64, std::isfinite(v) && fabsf(v) >= (float)rp::F32_EXACT_INT_MAX
                            ? "~%.0f" : "%.0f", v);
    else
        snprintf(b, 64, "%.5g", v);
    return b;
}

// ---- the hover readout: three numbers for one sample ------------------------
// What the Inspector's Pixel table and the status bar print for the sample under
// the cursor (issue #292). ONE function for both surfaces, so they cannot
// disagree about one pixel: the rounding of x and the byte are decided here and
// nowhere else, and the byte is DisplayMap::byteOf - the texture's own mapping
// (compare.inc), which is what makes the screen column the screen's value and
// not a second formula for it. --hover-selftest asserts the three surfaces
// against each other.
struct HoverReadout {
    std::string raw;     // 生値:   fmtVal's text
    std::string x;       // 表示値 x: %.4f, NOT clamped - out of range stays out of range
    std::string screen;  // 画面値:  the byte, decimal (with a colormap: the LUT index)
};
static HoverReadout hoverReadoutOf(const ImageDoc& im, const DisplayMap& M, float v) {
    HoverReadout r;
    r.raw = fmtVal(v, im.dtype);
    char b[32];
    snprintf(b, sizeof b, "%.4f", (double)M.xOf(v));
    r.x = b;
    snprintf(b, sizeof b, "%d", (int)M.byteOf(v));
    r.screen = b;
    return r;
}
// The status bar's marker for the screen value: hoverScreenMarkFor and
// g_hoverScreenMark, util.inc, set by fontAtlasBake from the baked atlas.
// The status bar's hover part: "  |  A (12, 34) [Gr] = 1023  x 0.0156  →4" -
// raw / 表示値 / 画面値, one group per number and every channel in each group,
// every number from hoverReadoutOf. `budget` is how many bytes the status bar
// still has room for: when the three do not fit, the screen value is dropped
// first, then x; when not even the raw value fits WHOLE, the result is empty -
// a number cut off mid-digit (355.75 shown as 355) is a value that does not
// exist, and no number is better than that one (--hover-selftest T5, T10).
static std::string hoverStatusText(const ImageDoc& hv, bool compare, bool inB,
                                   int x, int y, size_t budget) {
    std::string head = "  |  ";
    if (compare) head += inB ? "B " : "A ";
    head += "(" + std::to_string(x) + ", " + std::to_string(y) + ")";
    if (hv.cfa) head += std::string(" [") + CFA_CH_NAMES[cfaChannelAt(hv, x, y)] + "]";
    head += " =";
    const DisplayMap M = displayMapOf(hv);
    std::string raws, xs, screens;
    for (int c = 0; c < hv.ch; c++) {
        const HoverReadout r = hoverReadoutOf(hv, M, hv.sample(x, y, c));
        raws += " " + r.raw;
        xs += (c ? " " : "") + r.x;
        screens += (c ? " " : "") + r.screen;
    }
    const std::string rawOnly = head + raws;
    const std::string withX = rawOnly + "  x " + xs;
    const std::string withAll = withX + "  " + g_hoverScreenMark + screens;
    if (withAll.size() <= budget) return withAll;
    if (withX.size() <= budget) return withX;
    if (rawOnly.size() <= budget) return rawOnly;
    return std::string();
}
// The status bar's text left of the remote indicators: name, frame, size,
// dtype, then the hover part in what is left of 511 bytes. Split out of the
// frame loop so --hover-selftest reads the surface itself, not only
// hoverStatusText's return value.
static std::string statusBarText() {
    ImageDoc* im = cur();
    if (!im) return "no image";
    char st[512];
    // the readout follows the pane: in a split compare, values under
    // the cursor in pane B are B's, and must say so
    ImageDoc* hv = app.hoverInB && cmpB() ? cmpB() : im;
    char seqInfoStr[64] = "";
    if (im->seqId != 0) {
        std::vector<int> fr = framesOfSeq(im->seqId);
        int pos = 0;
        for (int i = 0; i < (int)fr.size(); i++) if (fr[i] == app.current) pos = i;
        snprintf(seqInfoStr, sizeof seqInfoStr, "  frame %d/%d", pos + 1, (int)fr.size());
    }
    // zoom moved into the Image View footer (C3): magnification is
    // a property of the pixels being looked at, so it sits beside
    // them, not at the far edge of the screen
    snprintf(st, 512, "%s%s   %dx%d %dch %s",
             im->name.c_str(), seqInfoStr, im->w, im->h, im->ch,
             im->dtype.c_str());
    if (app.hoverX >= 0 && app.hoverX < hv->w && app.hoverY < hv->h) {
        // The hover part gets what is left of the 512 after the name and
        // the size, and is either whole or absent: hoverStatusText returns
        // nothing rather than a part that would be cut here mid-number.
        const size_t used = strlen(st);
        const std::string hover = hoverStatusText(*hv, cmpB() != nullptr, app.hoverInB,
                                                  app.hoverX, app.hoverY, 511 - used);
        snprintf(st + used, 512 - used, "%s", hover.c_str());
    }
    return st;
}

// The status bar's amber mark for a decoded-video frame (#335), "" otherwise.
// Its own function so --vread-selftest reads what the bar draws.
static std::string statusBarVideoMark() {
    return docProvenance(cur()).empty() ? std::string() : "|  decoded video - not DN";
}

// ---------------------------------------------------------------- UI
#include "ui/canvas.inc"
#include "ui/panel_preferences.inc"
#include "ui/inspector.inc"
#include "app/profile_noise.inc"
#include "ui/panel_histogram.inc"
#include "ui/panel_projection.inc"
#include "ui/modal_series.inc"
#include "ui/panel_series_analysis.inc"
#include "ui/panel_temporal.inc"
#include "ui/panel_rois.inc"
#include "ui/panel_analysis.inc"
// The detrend stage's PRODUCT (docs/analysis-layers.md §5). After
// panel_projection.inc because it folds through computeStackStats - the one
// accumulator - and before file_list.inc, which is where the stage is asked for.
#include "app/preprocess.inc"

#include "ui/modal_derive.inc"
// The fps/format question a stack-to-video export has to settle before the OS
// save dialog can be given a default extension (#253).
#include "ui/modal_video.inc"
#include "ui/file_list.inc"
// after file_list: the Files selection (g_aSetSelId) is what picks this panel's
// subject, exactly as the selection picks the layer for every General panel
#include "ui/panel_setanalysis.inc"
#include "ui/menus.inc"
#include "app/cli.inc"

// ---------------------------------------------------------------- BrowseHost
// The browse -> viewer seam, filled (docs/background/project/split-plan.md §3 P7). Every target
// is a static function of THIS TU: the addresses cross the TU boundary, the
// internal linkage stays - de-statics were only paid where browse calls a
// helper by name (host.h lists those). Plain function pointers, so the table
// is constant-initialized and no browse call can ever beat it. This sits after
// cli.inc because the spine has only now seen all fifteen definitions.
static void browseWakeUi() { glfwPostEmptyEvent(); }   // rbWorker's UI wake
// Board row 134: §4.12 asked at the panel's layer. It IS openRemoteMemoFirst -
// the door the registered remote open already goes through - with the out
// parameter dropped, because what the panel needs to know is only "has this door
// taken it", and a reader that cannot run has said so itself. One spelling, so a
// row opened from a selection and the same row opened by its own double-click
// cannot come to disagree about which reader is remembered for it. The name
// carries "Remote" and the argument may be a bare local path: startReader has
// split those two since #180 and the memo is keyed in whichever vocabulary the
// choice was made in (rbReaderKey).
static bool browseOpenViaReaderMemo(const std::string& path) {
    bool opened = false;
    return openRemoteMemoFirst(path, opened);
}
const BrowseHost g_browseHost = {
    &toast,
    &savePrefs,
    &browseWakeUi,
    // The Browse panel's door takes no recipe: a headerless row needs one and
    // the panel does not have one to give yet (that is stage 4 of
    // docs/features/remote/remote-headerless-design.md, where the double-click raises the RAW
    // dialog). A trampoline rather than widening core/browse/host.h now, so
    // the panel's ABI moves once, when it has something to put in the field.
    &browseOpenRemote,
    &openRemoteRawRow,
    &openRemoteStack,
    &openStackForAverage,
    &requestBrowseTemporal,
    &openPickerWith,
    &openFolder,
    &openReaderPicker,
    &browseOpenViaReaderMemo,
    &browseFolderDialog,
    &selectImage,
    &promotePreview,
    &dropPreview,
    &stepPreviewFrame,
};

// ---------------------------------------------------------------- main
// Idle throttling: an immediate-mode UI normally redraws 60x per second, which
// over ssh X11 forwarding means pushing the whole window across the network
// continuously. Input wakes the loop; when nothing happens we block in
// glfwWaitEventsTimeout and draw nothing at all.
//
// The wake budget is a DEADLINE, not a frame count. ImGui's own timers run on
// io.DeltaTime - a submenu needs 300 ms of hovering, a modal backdrop 167 ms to
// fade - and three frames after an input is ~1 ms of wall clock on a fast
// machine, so those timers used to advance by almost nothing and fire only on
// the next idle timeout. Low-bandwidth mode restores the old frame-count
// behaviour for remote sessions.
static double g_wakeUntil = 0;
static uint64_t g_inputSeq = 0;      // bumped by every real input: idle can tell
                                     // a genuine event from a spurious wake-up
// Set once in main(); lets the window callbacks draw a frame themselves while the
// OS holds the thread in a modal loop (resizing / moving the window).
static std::function<void()> g_drawFrame;
static bool g_inFrame = false;
static void redrawNow() {
    if (!g_drawFrame || g_inFrame) return;   // never reenter a frame
    g_inFrame = true;
    g_drawFrame();
    g_inFrame = false;
}
// ---- bench coverage: which panels the measured frames actually PAID FOR ------
// `ImGui::Begin` returns false for a window that is not visible - the unselected
// tab of a dock node being the case that matters here - and a panel whose Begin
// returned false costs the frame nothing. So a bench that opens nine panels and
// then measures frames in which three of them are tabbed behind one another
// reports a number for LESS WORK THAN IT NAMES, and nothing in its output says
// so. That is what happened after ba40ba8: scripted runs correctly stopped
// reading the user's layout.ini, which also stopped them inheriting the
// arrangement being measured, and the default layout docks Projection,
// Histogram and Temporal into one node as tabs. Every default `--bench` run
// from then until this commit paid for exactly one of the three.
//
// The cure is not to trust the layout code - it is to COUNT. Every panel the
// bench opens goes through panelBegin() instead of ImGui::Begin, each benched
// frame records whether the panel drew, and the bench prints the list beside
// its timings and FAILS when a panel it opened never drew. A benchmark that
// cannot name its own scope will be read as covering more than it did; one
// that names it wrongly is worse still, so the naming is measured, not
// declared.
static bool g_benchMeasuring = false;      // true only while a BENCHED frame draws
struct BenchPanelCov { int open = 0, drew = 0; };
static std::map<std::string, BenchPanelCov> g_benchCov;   // panel title -> counts
static std::vector<std::string> g_benchCovOrder;          // ...in first-draw order
// The label is ImGui's, id and all; the report says the part before "###",
// because that is the panel's NAME and the id behind it is bookkeeping
// ("Series Analysis###Linearity", see the panel's own comment).
static bool panelBegin(const char* label, bool* open, ImGuiWindowFlags flags = 0) {
    bool vis = ImGui::Begin(label, open, flags);
    if (g_benchMeasuring) {
        const char* hash = strstr(label, "###");
        std::string name = hash ? std::string(label, (size_t)(hash - label)) : label;
        auto it = g_benchCov.find(name);
        if (it == g_benchCov.end()) {
            g_benchCovOrder.push_back(name);
            it = g_benchCov.emplace(name, BenchPanelCov{}).first;
        }
        it->second.open++;
        if (vis) it->second.drew++;
    }
    return vis;
}
// ---- where the FLOATING panels open on a first launch ------------------------
// ImGui's name-addressed SetWindowPos goes through FindWindowByName, so it moves
// NOTHING on a window that has never been Begin'd. The DockBuilder branch below
// used it on "ROIs" and "Analysis" - the two panels it deliberately leaves
// undocked, and so the two with no Begin before it - and both therefore opened
// where ImGui puts a brand-new window: measured ROIs (60,60) 690x450 and
// Analysis (60,60) 630x390, one on top of the other over the corner of the
// image. (Reported from PR #216: this is the ground a click landed on "another
// window" from.) The comment there said x = 34% and meant it; nothing did it.
//
// So the reset ARMS a one-shot per panel, and each panel's own Begin - where
// SetNextWindowPos does work, because it is addressed to the window about to be
// submitted rather than to a name - spends it. ImGuiCond_Always, not
// FirstUseEver: View > Reset layout has to move windows that already exist, and
// FirstUseEver is exactly the condition that would refuse to.
//
// The geometry is a pure function of the work area and the UI scale, so the
// expected numbers are arithmetic and not a function of this machine's display
// (--tile-selftest T14). The x both panels share is the 34% the old code
// intended. What changed is the y: ROIs at 8% and Analysis at 42% of the work
// HEIGHT overlap for every work area shorter than roisHeight / 0.34 - 1059
// logical px at scale 1, 1588 at 1.5, i.e. most of them - so Analysis is
// stacked directly under ROIs instead, and the pair is lifted back inside the
// work area when it would hang off the bottom. Two windows opening on top of
// each other is the whole defect; replacing one overlap with another would not
// be a fix.
struct FloatPlace {
    bool armed = false;
    ImVec2 pos = ImVec2(0, 0), size = ImVec2(0, 0);
};
static FloatPlace g_placeRois, g_placeAnalysis;
static void floatPanelPlacement(ImVec2 workPos, ImVec2 workSize, float scale,
                                FloatPlace& rois, FloatPlace& analysis) {
    rois.size     = ImVec2(620 * scale, 360 * scale);
    analysis.size = ImVec2(560 * scale, 420 * scale);
    const float gap = 8 * scale;
    // ONE x for both, pulled left if the wider of the two would hang off the
    // right edge - never left of the work area itself.
    const float widest = std::max(rois.size.x, analysis.size.x);
    float x = std::min(workPos.x + workSize.x * 0.34f,
                       std::max(workPos.x, workPos.x + workSize.x - widest));
    const float y = workPos.y + workSize.y * 0.08f;
    rois.pos     = ImVec2(x, y);
    analysis.pos = ImVec2(x, y + rois.size.y + gap);
    // ...and never above the TOP of the work area: a title bar the user cannot
    // reach is worse than a window hanging off the bottom.
    const float over = analysis.pos.y + analysis.size.y - (workPos.y + workSize.y);
    if (over > 0) {
        const float lift = std::min(over, rois.pos.y - workPos.y);
        rois.pos.y     -= lift;
        analysis.pos.y -= lift;
    }
    rois.armed = analysis.armed = true;
}
// Spent at the panel's Begin, once. Cleared BEFORE the calls, so a panel that
// somehow never draws cannot leave the arming behind for a later frame.
static void floatPlaceApply(FloatPlace& p) {
    if (!p.armed) return;
    p.armed = false;
    ImGui::SetNextWindowPos(p.pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(p.size, ImGuiCond_Always);
}
static double g_lastInputAt = 0;      // for the input-latency readout
static void wakeUi(int frames = 3) {
    app.wakeFrames = std::max(app.wakeFrames, frames);
    g_inputSeq++;
    if (g_lastInputAt == 0) g_lastInputAt = nowSec();   // first of a burst
    if (!app.lowBandwidth) g_wakeUntil = nowSec() + 0.25;
}

// ---- window / taskbar icon ---------------------------------------------------
// Drawn, not loaded (core/app_icon.cpp), for one reason beyond having no asset
// file to ship: it can be redrawn while the app runs. A window looking at a
// server's pixels gets the green frame the status bar uses for a live peer, so
// two viewer buttons in the taskbar say which is which before you hover them.
// macOS is excluded: there glfwSetWindowIcon is documented to fail (the dock
// icon comes from the .app bundle, which tools/install_shortcut.sh writes).
static void applyWindowIcon(GLFWwindow* w, bool remote) {
#if !defined(__APPLE__)
    static const int SIZES[] = {16, 24, 32, 48, 64, 128};
    constexpr int N = (int)(sizeof(SIZES) / sizeof(SIZES[0]));
    // rendered once per variant and kept: the pixels must outlive the call, and
    // a reconnect must not re-rasterize six bitmaps
    static std::vector<unsigned char> pix[2][N];
    const int v = remote ? 1 : 0;
    GLFWimage imgs[N];
    for (int i = 0; i < N; i++) {
        if (pix[v][i].empty())
            pix[v][i] = app_icon::render(SIZES[i], remote ? app_icon::Remote : app_icon::Local);
        imgs[i].width = imgs[i].height = SIZES[i];
        imgs[i].pixels = pix[v][i].data();
    }
    glfwSetWindowIcon(w, N, imgs);
#else
    (void)w; (void)remote;
#endif
}

static void dropCallback(GLFWwindow*, int count, const char** paths) {
    wakeUi(4);
    // One drop is one selection: the session-first rule of an open dialog's
    // selection applies to it unchanged (openSelection, #307).
    openSelection(std::vector<std::string>(paths, paths + count));
}
static void installWakeCallbacks(GLFWwindow* win) {
    // installed BEFORE ImGui's backend, which chains to these
    glfwSetCursorPosCallback(win, [](GLFWwindow*, double, double) { wakeUi(); });
    glfwSetMouseButtonCallback(win, [](GLFWwindow*, int, int, int) { wakeUi(4); });
    glfwSetScrollCallback(win, [](GLFWwindow*, double, double) { wakeUi(4); });
    glfwSetKeyCallback(win, [](GLFWwindow*, int, int, int, int) { wakeUi(4); });
    glfwSetCharCallback(win, [](GLFWwindow*, unsigned int) { wakeUi(4); });
    glfwSetCursorEnterCallback(win, [](GLFWwindow*, int) { wakeUi(); });
    glfwSetWindowFocusCallback(win, [](GLFWwindow*, int) { wakeUi(4); });
    // these two fire from inside the OS resize/move modal loop: draw right here,
    // or the window stays frozen for as long as the user holds the edge
    glfwSetWindowSizeCallback(win, [](GLFWwindow*, int, int) { wakeUi(4); redrawNow(); });
    // ... and so does a move: with an integrated frame the OS runs the drag in
    // its own modal loop, and without this the window content freezes mid-drag
    glfwSetWindowPosCallback(win, [](GLFWwindow*, int, int) { wakeUi(2); redrawNow(); });
    glfwSetWindowRefreshCallback(win, [](GLFWwindow*) { wakeUi(2); redrawNow(); });
}

#if defined(_WIN32)
// The black window a double-click leaves behind, and why this is not solved by
// building for the WINDOWS subsystem.
//
// viewer.exe stays a CONSOLE-subsystem binary on purpose: cmd does not wait for
// a GUI-subsystem process, so `viewer --help`, `--bench N`, `--lin-selftest`
// and `--remote-selftest` would all return the prompt before printing anything,
// and their exit codes would stop reaching the shell (the VSCode tasks read
// both). The console is the cost of keeping the command line honest.
//
// It is only unwanted in one case, and that case is detectable: when nothing
// else is attached to the console, it was created FOR this process - Explorer,
// a desktop shortcut, a file association - rather than inherited from a shell,
// and closing it immediately is exactly right. Started from a terminal, that
// terminal is in the list too and this does nothing.
// (install_shortcut.ps1 also marks its shortcuts "start minimized", so the
// console does not even flash in the moment before we get here.)
static void dropOwnConsole() {
    DWORD pids[2];
    if (GetConsoleProcessList(pids, 2) == 1) FreeConsole();
}
#endif

// ---- the GL context this binary asks for, and whether the machine has one ---
//
// The hints live in one function because the probe below and the real window
// must ask for exactly the SAME context. A machine that will hand out a context
// but not a 3.0 (3.2 core on macOS) one is precisely the case the probe exists
// to catch, and it would miss it the moment the two lists drifted apart.
// glslVersion travels with them: it is one decision, not two.
static const char* applyGlContextHints() {
#if defined(__APPLE__)
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    return "#version 150";
#else
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    return "#version 130";
#endif
}

// GLFW's own account of the last thing that went wrong. It is only STORED here,
// never printed on arrival: the failure sites decide what is worth saying, and
// say it once. Until this existed GLFW's reason was simply discarded, so every
// failure to make a window said "window creation failed" and nothing more -
// which is exactly what the Windows and macOS runners printed, once per test,
// with no way to tell a dead runner from a broken viewer.
static std::string g_glfwLastError;
// ...and whether glfwInit() has actually succeeded. glfwGetPlatform() is a
// GLFW_NOT_INITIALIZED error before that, and the two callers below - the UI
// scale decision and the window restore - both run on the --no-window path
// too, where GLFW is never started at all.
static bool g_glfwUp = false;
static void glfwErrorSink(int code, const char* desc) {
    g_glfwLastError = "GLFW error " + std::to_string(code) + ": " +
                      (desc && *desc ? desc : "(no description)");
}
static std::string glfwReasonOr(const char* fallback) {
    return g_glfwLastError.empty() ? std::string(fallback) : g_glfwLastError;
}

// --gl-probe: "this machine cannot make a GL context" and "an assert failed"
// are different events, and until this existed nothing could tell them apart.
// Startup opens a real 1600x1000 window unconditionally, so every selftest but
// one dies inside glfwCreateWindow on a runner that has no context, and each of
// them reads as a broken test - which is how CI stayed red for hours with
// nothing in the output that said why. Answering it once, out loud, is the fix.
//
// The probe does what those tests do in their first moments - glfwInit, the
// same hints, one window - and when it cannot, it says WHY in GLFW's own words,
// taken from the error callback rather than guessed at from the failure site.
// Exit 0: there is a context, run everything. Exit 3: there is not, and
// tools/run_selftests.sh turns that into a named skip instead of a red matrix.
// It answers for the harness today; the app can ask it the same question later.
static int glProbe() {
    // The no-GL branch of run_selftests.sh has to be provable on a machine that
    // HAS GL, or nobody watches it work until CI does - and CI is unreadable.
    if (const char* f = getenv("VIEWER_FORCE_NO_GL"); f && *f && strcmp(f, "0")) {
        printf("no OpenGL context on this machine: forced by VIEWER_FORCE_NO_GL=%s\n", f);
        return 3;
    }
    glfwSetErrorCallback(glfwErrorSink);
    if (!glfwInit()) {
        printf("no OpenGL context on this machine: %s\n",
               glfwReasonOr("glfwInit failed, no GLFW error reported").c_str());
        return 3;
    }
    applyGlContextHints();
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);   // a probe must never flash a window
    // This is the call the runners die in - 0.08-0.20 s per test, 21 times a run.
    GLFWwindow* w = glfwCreateWindow(64, 64, "viewer gl probe", nullptr, nullptr);
    if (!w) {
        printf("no OpenGL context on this machine: %s\n",
               glfwReasonOr("window creation failed, no GLFW error reported").c_str());
        glfwTerminate();
        return 3;
    }
    glfwMakeContextCurrent(w);
    // Named, because "which GL did that machine actually get" is the next
    // question every time a render result differs between a runner and a desk.
    const char* rend = (const char*)glGetString(GL_RENDERER);
    const char* ver  = (const char*)glGetString(GL_VERSION);
    printf("OpenGL context OK: %s / %s\n", rend ? rend : "(no renderer)",
                                           ver  ? ver  : "(no version)");
    glfwDestroyWindow(w);
    glfwTerminate();
    return 0;
}

// ---- restoring and remembering the window -----------------------------------
// The three things fitSavedWindow cannot know on its own, all of them questions
// about the machine at THIS moment rather than about the saved numbers. They sit
// here because they need glfwInit() to have happened and nothing else.

// The monitors as they are right now, work areas only. GLFW promises the primary
// monitor is first, which is what makes work[0] the sane fallback.
static std::vector<WinRect> monitorWorkAreas() {
    std::vector<WinRect> out;
    int n = 0;
    GLFWmonitor** m = glfwGetMonitors(&n);
    for (int i = 0; i < n && m; i++) {
        WinRect r;
        glfwGetMonitorWorkarea(m[i], &r.x, &r.y, &r.w, &r.h);
        if (r.w > 0 && r.h > 0) out.push_back(r);
    }
    return out;
}

// Which platform GLFW picked, as the number the uiscale helpers switch on.
// GLFW_PLATFORM_NULL stands in for "there is no platform to ask" - a
// --no-window run, or any moment before glfwInit().
static int uiGlfwPlatform() {
    return g_glfwUp ? glfwGetPlatform() : GLFW_PLATFORM_NULL;
}

// Are this platform's WINDOW COORDINATES logical rather than device pixels?
// The whole of #257 turns on this one question; see core/app/uiscale.inc for
// what each answer costs. Cocoa is compile-time (it has no other backend);
// everywhere else it is Wayland or it is not, and only the running session can
// say which - the same binary takes the X11 backend under an X session.
static bool uiLogicalCoords() {
#if defined(__APPLE__)
    return true;
#else
    return uiGlfwPlatform() == GLFW_PLATFORM_WAYLAND;
#endif
}

// ...and can a client know or choose WHERE it is? Not the same question: macOS
// has logical coordinates and perfectly ordinary window positions, while
// Wayland has neither a get nor a set (glfwGetWindowPos leaves the ints alone
// and raises GLFW_FEATURE_UNAVAILABLE). fitSavedWindow is told, so that a
// platform with no positions clamps the size and places nothing.
static bool uiWindowPosKnown() {
    return uiGlfwPlatform() != GLFW_PLATFORM_WAYLAND;
}

// The scale to turn the SAVED logical size back into screen coordinates: the
// content scale of the monitor the saved position falls on, expressed the way
// startup expresses uiScale so the two can never drift apart. Asked before the
// window exists, which is the whole reason it goes by position rather than by
// glfwGetWindowContentScale.
//
// 1.0 wherever window coordinates are already LOGICAL (#257): prefs.txt stores
// the size in logical units, so on Cocoa and on Wayland the saved number IS the
// number to create the window with, and multiplying it by the content scale is
// how a 1600x1000 window came back at 3200x2000 on a 200% Wayland laptop - twice
// the width of the screen it was restored onto. Asking the monitor is right only
// where a window unit is a device pixel.
static float scaleAtPos(int x, int y) {
    if (uiLogicalCoords()) { (void)x; (void)y; return 1.0f; }
#if defined(__APPLE__)
    return 1.0f;                     // unreachable: uiLogicalCoords() is true here
#else
    int n = 0;
    GLFWmonitor** m = glfwGetMonitors(&n);
    GLFWmonitor* hit = (n > 0 && m) ? m[0] : nullptr;
    for (int i = 0; i < n && m; i++) {
        WinRect r;
        glfwGetMonitorWorkarea(m[i], &r.x, &r.y, &r.w, &r.h);
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) { hit = m[i]; break; }
    }
    if (!hit) return 1.0f;
    float sx = 1, sy = 1;
    glfwGetMonitorContentScale(hit, &sx, &sy);
    (void)sy;
    return sx > 0.1f ? std::max(sx, 1.0f) : 1.0f;
#endif
}

// What to remember, read off the live window.
//
// Maximized is a STATE, not a size. A maximized window reports the maximized
// rectangle, and writing that back would mean quitting maximized and coming back
// to a window that fills the screen but no longer knows how to restore DOWN. So
// the flag is always sampled and the rectangle only while the window is not
// maximized: together they say "come up maximized, and this is what the restore
// button gives back". Fullscreen is NOT in scope - this viewer has no fullscreen
// mode to be in; window_frame's two modes are System and Integrated, and both
// are ordinary windows.
//
// The divisor is app.uiScale, fixed at startup from the monitor the window was
// born on. It does not follow the window to a differently scaled screen, and it
// should not: it is the scale the app is actually DRAWING at, so it is the scale
// the size on screen actually means.
// A geometry change that has been seen but not yet written, waiting out the
// rate limit below. It is at file scope because the IDLE path has to know the
// loop still owes prefs.txt a write: the frame body is skipped entirely while
// nothing is happening, and "nothing is happening" is the precise state a
// window sits in for the two seconds after it was resized. Without this, a
// resize followed by a kill loses the resize.
static bool g_geomWriteDue = false;

static void sampleWindowGeometry(GLFWwindow* w) {
    app.winMax = glfwGetWindowAttrib(w, GLFW_MAXIMIZED) == GLFW_TRUE;
    if (app.winMax) return;
    int x = 0, y = 0, ww = 0, hh = 0;
    glfwGetWindowPos(w, &x, &y);
    glfwGetWindowSize(w, &ww, &hh);
    if (ww <= 0 || hh <= 0) return;
    float s = app.uiScale > 0.1f ? app.uiScale : 1.0f;
    app.winX = x;
    app.winY = y;
    app.winW = (int)lround(ww / s);
    app.winH = (int)lround(hh / s);
}

// One-time migration: the browser window was renamed "Remote" ->
// "Browse###Remote". ImHashStr treats the ### part as the whole identity, so a
// saved [Window][Remote] entry no longer matches and the panel would silently
// lose its docked place. Rewrite the ini before ImGui reads it.
//
// Beside the file and then over it (writeFileAtomically), not an ofstream on
// the target: this reads the WHOLE ini and writes the whole thing back, so the
// truncate at the top of that write is the only copy of the user's docking
// layout going away, and it is a startup path - a machine that dies while the
// app is starting is not a rare shape of accident. The one thing this must
// never do is turn "the Browse panel is in the wrong place" into "there is no
// layout at all", and until now that is exactly the trade it made.
//
// No handshake, unlike the autosave (saveSession): nothing holds this file open
// across the rename. ImGui reads the ini in ImFileLoadToMemory and writes it in
// SaveIniSettingsToDisk, both of which open, do their business and close inside
// the one call, and neither has run yet - the first read happens in the first
// NewFrame, which is after this. Checked in the vendored copy rather than
// assumed, because it is the assumption that cost #113 its one-line fix.
static void migrateLayoutIni(const std::string& iniPath) {
    if (iniPath.empty()) return;
    std::string txt;
    if (!readWholeFile(iniPath, txt)) return;
    if (txt.find("[Window][Remote]") == std::string::npos) return;
    size_t p;
    while ((p = txt.find("[Window][Remote]")) != std::string::npos)
        txt.replace(p, strlen("[Window][Remote]"), "[Window][Browse###Remote]");
    std::string why;
    if (!writeFileAtomically(iniPath, [&](std::ostream& f) { f << txt; }, &why))
        // The panel comes up where the un-migrated entry puts it, which is the
        // defect this migration exists to fix - and that is a great deal better
        // than the layout being gone. Said once, in the log: it is startup,
        // there is no window to toast into yet.
        logMsg("panel layout NOT migrated: " + why +
               " - the previous layout.ini is unchanged", true);
}

#include "selftest/util.inc"

// settings.jsonc (issue #50 stage 1). Here rather than in the block inside
// main() because it is a function like roiStatsSelftest(), and it needs
// bootstrapScript() (判断17) and prefsPath(), both of which exist by now.
#include "selftest/settings.inc"

// Named recipes for headerless RAW (issue #166). Here, beside the settings
// test, for the same two reasons: it is a function like settingsSelftest(), and
// its subject is half a settings file - the recipe LIBRARY - and half a thing
// that must never reach one, the session's size -> recipe binding.
#include "selftest/rawrecipe.inc"

#include "selftest/roi-export.inc"

#include "selftest/anaprov.inc"

#include "selftest/stackana.inc"

#include "selftest/bundled.inc"

#include "selftest/rplugin.inc"

#include "selftest/rset.inc"

// The value highlight (#68). Here rather than in the block inside main() for
// abEqSelftest's reason: it is a function, and it drives the real Statistics
// panel through real frames.
#include "selftest/histhl.inc"
// The histogram zoom (#309), beside the highlight it shares the drag with.
#include "selftest/histzoom.inc"

// The three numbers of one hovered sample (#292): raw, 表示値 x, 画面値, on the
// Inspector's Pixel table, the status bar and the texture. Here beside histhl
// because it is the same kind of test - it drives the real Inspector through
// real frames and reads the texture's bytes from renderDocRGBA.
#include "selftest/hover.inc"

// Frame stepping keeps the picture's size (#250). Here beside histhl because it
// is a function like histHlSelftest() and needs nothing more than selectImage
// and app.view - both of which exist by now.
#include "selftest/framesize.inc"

// How big to draw the UI (#257). Here beside framesize because it is the same
// kind of test - a function over numbers derived by hand - and because it needs
// nothing at all from startup: uiScaleDecision() and fitSavedWindow() are both
// pure, and both have existed since the include block above.
#include "selftest/uiscale.inc"

// Japanese and Chinese filenames draw as themselves (板306). Here rather than
// earlier because it needs BOTH ends of the spine: cjkFontRanges / jpFontChoice
// from app/util.inc at the top, and undrawableCount / undrawableNote from
// ui/file_list.inc, which is one of the last fragments in.
#include "selftest/cjkfont.inc"

// A stack out as a lossless video (#253). Here beside framesize for its reason:
// it is a function like frameSizeSelftest(), its documents are built in memory,
// and everything it drives - startStackVideoExport, pumpVideoExport,
// saveViewPng, selectImage - exists by now.
#include "selftest/video.inc"

// ...and the other direction: a video FILE read as one stack (#335). A
// function for video.inc's reason; it drives openPath, selectImage and the
// panels' own text builders, all of which exist by now.
#include "selftest/vread.inc"

// The open WORKER (#232 stage 2). Beside video for the same reason: a function,
// its own fixtures, and everything it drives - openPath, pumpOpenJob,
// openJobPhase, closeAll, the source registry - exists by now.
#include "selftest/asyncopen.inc"

int main(int argc, char** argv) {
    // --sshfail-selftest's stand-in for ssh (remote::runFakeSsh): first, before
    // anything else, because it is not this program - it is an ssh that prints
    // what its host name says and exits with that status.
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--fake-ssh")) return remote::runFakeSsh(argc, argv);
    // ...and --vread-selftest's stand-ins for ffprobe / ffmpeg (#335), for the
    // same reason: not this program, a tool with a fixed script.
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--fake-ffmpeg") || !strcmp(argv[i], "--fake-ffprobe"))
            return videoread::runFake(argc, argv);
#if defined(_WIN32)
    {
        // --serve is the exception: its stdin/stdout are the protocol, and it is
        // started by ssh, never by a person clicking something.
        bool serve = false;
        for (int i = 1; i < argc; i++) serve |= !strcmp(argv[i], "--serve");
        if (!serve) dropOwnConsole();
    }
#endif
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { printUsage(); return 0; }
    // Serve mode is what ssh starts on the machine holding the data: no window,
    // no GL, no socket - it answers pixel requests on stdin/stdout. It must be
    // handled before anything touches GLFW.
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--serve")) {
            // ...and the gate the launcher opened, read out of the same argv
            // (docs/features/remote/remote-reader-design.md §2). Same flag, same default, same
            // meaning as core/serve_main.cpp: which binary is being the peer is
            // an installation detail and must not change what it consents to.
            for (int k = 1; k < argc; k++)
                if (!strcmp(argv[k], "--serve-readers")) rp::setServeReaders(true);
            return rp::runServeMode();
        }
    // THE FILE THIS PROCESS IS, for everything below that starts a peer by it:
    // the local Browse reader, a local:// open, the reload and watch workers and
    // the selftests that run `<this> --serve`. selfExePath() asks the OS
    // (GetModuleFileNameW / _NSGetExecutablePath / readlink /proc/self/exe):
    // absolute, and UTF-8.
    // argv[0] is neither - it is the launcher's SPELLING (`viewer.exe`,
    // `.\viewer.exe`, `build-mingw\viewer.exe`), which CreateProcessW then
    // resolves against whatever the cwd is when the peer is spawned, and on
    // Windows it is ACP bytes that spawn() reads as UTF-8 (#289). It is kept
    // only as the fallback for an OS query that failed, where it is all there is.
    app.exePath = selfExePath();
    if (app.exePath.empty()) app.exePath = argv[0];
    {   // --remote-exe must reach the selftest too, or "test the standalone peer"
        // silently tests this binary against itself
        const char* rexe = nullptr;
        for (int i = 1; i + 1 < argc; i++)
            if (!strcmp(argv[i], "--remote-exe")) rexe = argv[i + 1];
        for (int i = 1; i + 1 < argc; i++)
            if (!strcmp(argv[i], "--remote-selftest"))
                return remoteSelfTest(rexe ? rexe : app.exePath.c_str(), argv[i + 1]);
        // ...and the same for ABI v3 §10: it starts a peer of its own and must
        // reach the standalone one for the identical reason - a client talking
        // to itself cannot tell "the peer has that plugin" from "I do".
        for (int i = 1; i + 1 < argc; i++)
            if (!strcmp(argv[i], "--rplugin-selftest"))
                return rpluginSelfTest(rexe ? rexe : app.exePath.c_str(), argv[i + 1]);
    }
    // Asked before prefs are read and before an autosave slot is claimed: a
    // question ABOUT the machine must not alter the machine it is asking about.
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--gl-probe")) return glProbe();
    // --no-window: the startup path that makes no window and touches no GL.
    //
    // Startup created a window unconditionally, so every selftest but
    // --remote-selftest died inside glfwCreateWindow on a runner with no GL
    // context - even though most of them never draw anything. They load data,
    // call the panels' own helpers and assert on the state that comes back;
    // the window they were given was pure ceremony. This flag skips the whole
    // ceremony: no glfwInit, no window, no ImGui backends, no OpenGL symbol
    // called at any point. Everything else about startup is unchanged - prefs,
    // plugins, the ImGui context itself and the CLI are all still there,
    // because those are what the tests are made of.
    //
    // Which selftests can take it is declared ONCE, in CMakeLists.txt: the word
    // NOGL on a viewer_selftest() line both labels the test for
    // tools/run_selftests.sh and passes this flag. A test that DOES draw and is
    // marked NOGL by mistake stops at needWindow() below with its name and the
    // line to fix, rather than dying inside a backend with no device.
    bool noWindow = false;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--no-window")) noWindow = true;
    // Is this run SCRIPTED - a selftest, a bench, or the windowless path? Then
    // its window is a fixed 1600x1000 and nothing about it is written back.
    //
    // ba40ba8 stopped scripted runs reading the user's layout.ini for exactly
    // this reason, and tonight's benchmark that was silently measuring one panel
    // of three is what it costs when a measurement inherits geometry instead of
    // naming it. A remembered WINDOW size is the same hazard with the same
    // answer: a suite whose window is whatever the developer last dragged is a
    // suite that measures the developer. Read once, here, from argv, because
    // that is the only thing that exists this early - the layout.ini guard
    // below reads the same flag, having spent a while asking parseCli's
    // g_browseKeys, which is set hundreds of lines later and was dead for it.
    //
    // --window-offset and g_rbForceW stay exactly as they are: those are
    // overrides a run asked for BY NAME, which is the opposite of inheriting one.
    bool scriptedRun = noWindow;
    for (int i = 1; i < argc; i++) {
        size_t n = strlen(argv[i]);
        if (n >= 9 && !strcmp(argv[i] + n - 9, "-selftest")) scriptedRun = true;
        if (!strncmp(argv[i], "--bench", 7)) scriptedRun = true;
    }
    // ...and published, because openFolder asks it and openFolder is reached
    // from parseCli below (a folder named on the command line) as well as from
    // the window. Set HERE, at the one place the answer is worked out, rather
    // than recomputed anywhere else. See g_scriptedRun in core/app/state.h.
    g_scriptedRun = scriptedRun;
    // --bench N: render N frames in a hidden window and report frame times, so
    // performance can be measured (and regressions caught) instead of guessed.
    int benchFrames = 0, crashAfter = 0, cliFrame = -1;
    int winOffX = 0, winOffY = 0;
    // --ui-scale (#257), read here for --frame's reason and one more of its own:
    // the style is scaled and the font atlas is baked while the window is being
    // created, which is a hundred lines ABOVE parseCli. -1 = not given, so that
    // "--ui-scale 0" can still mean "ignore settings.jsonc, work it out from the
    // display" - a flag has to be able to say the default out loud.
    float cliUiScale = -1.0f;
    for (int i = 1; i + 1 < argc; i++) {
        if (!strcmp(argv[i], "--bench")) benchFrames = std::max(1, atoi(argv[i + 1]));
        // developer flag: verify the crash safety net actually writes a session
        if (!strcmp(argv[i], "--crash-test")) crashAfter = std::max(1, atoi(argv[i + 1]));
        // the window frame has to be decided before the window exists
        if (!strcmp(argv[i], "--frame")) cliFrame = !strcmp(argv[i + 1], "system") ? 0 : 1;
        // ...and so does how big to draw, for the same reason
        if (!strcmp(argv[i], "--ui-scale")) cliUiScale = (float)atof(argv[i + 1]);
        // "Open in new window" cascade: applied right after the window exists
        if (!strcmp(argv[i], "--window-offset"))
            sscanf(argv[i + 1], "%d,%d", &winOffX, &winOffY);
    }
    // --secondary: spawned by "Open in new window". Known before loadPrefs so
    // nothing between here and there can write prefs back (see savePrefs).
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--secondary")) g_secondary = true;
    // --bench-step: advance A by one frame before every benched frame. --bench
    // alone holds one image still, so every cache key stays hit and the loop
    // measures drawing only. The A/B question is the opposite one - what a
    // FRAME STEP costs when compareFollowFrame moves B too and both sides'
    // histogram / projection caches miss - and it cannot be measured without
    // actually stepping.
    bool benchStep = false;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--bench-step")) benchStep = true;
    // --bench-tiles: arm two EXTRA compare slots for the bench, so the frames it
    // renders go through the tiled side-by-side path, and report the pane
    // rectangles drawCanvas actually produced. --tile-selftest proves the
    // geometry is right; this proves the canvas is the thing using it.
    bool benchTiles = false;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--bench-tiles")) benchTiles = true;
    // Dock Projection, Histogram and Temporal SIDE BY SIDE for the bench rather
    // than tabbing them, so all three DRAW - and do it by default, for every
    // --bench run, which is what this line changed.
    //
    // The ordinary layout puts the three in one dock node, and ImGui::Begin
    // returns false for a tab that is not selected, so a bench laid out that
    // way paid for exactly ONE of the three - whichever tab the node happened
    // to select. That was the bench's default from ba40ba8 (which correctly
    // stopped scripted runs reading the user's layout.ini, and thereby stopped
    // them inheriting the arrangement being measured) until here, and it made
    // every default-layout frame time about a fifth of the work it named.
    // 020b196 added --bench-panels so a run could at least NAME the
    // arrangement; leaving it opt-in left the wrong answer as the easy one.
    //
    // Why the bench may differ from the app's default layout at all: the bench
    // already forces every panel OPEN (see benchFrames below) because it is
    // measuring the cost of drawing them, not reproducing a user's session.
    // Where they sit is the same kind of decision as whether they are open, and
    // the honest arrangement is the one where each panel it opened is visible.
    // The user's layout is untouched - a scripted run neither reads nor writes
    // it - and the coverage assert at the end of the run is what keeps this
    // true if the layout code changes again.
    //
    // --bench-panels is still accepted, and still means what it says: the
    // recorded commands in docs/features/compare/ab-stats-plan.md 1 and on the task board all
    // carry it, and a flag that names the arrangement is worth keeping even
    // once the default agrees with it.
    bool benchPanels = benchFrames > 0;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--bench-panels")) benchPanels = true;
    // the out-of-the-box A/B range mode, read before anything can override it:
    // --range-selftest checks it, and prefs on the machine running the test
    // would otherwise decide what "the default" is
    g_abRangeDefault = app.compareRangeMode;
    {   // Which autosave is OURS: claim the lowest free slot before anything
        // reads or writes one - two windows sharing autosave.vsession is how
        // the second one eats the first one's session (todo-open item 28/A7).
        std::string cfgDir = viewerConfigDir();
        if (!cfgDir.empty()) g_instanceSlot = claimAutosaveSlot(cfgDir, g_instanceLockPath);
        // Selftests return from main() early and a normal quit has one exit
        // path already; atexit covers them all. A CRASH skips it on purpose:
        // the stale lock left behind is what marks that autosave reclaimable.
        atexit(releaseAutosaveLock);
    }
    loadPrefs();       // before the theme is applied and before the CLI is parsed
    // ...and THIS is the prefs.txt layer, frozen before anything above it speaks.
    // Everything after this line - settings.jsonc, the flags, a loaded .vsession -
    // changes the EFFECTIVE state, and prefs.txt is written from this record plus
    // whatever the GUI actually changes in this run. Without the freeze, saving
    // one checkbox wrote the whole resolved state back and a file key or a one-off
    // flag became this machine's permanent preference (settings-inventory §11).
    capturePrefsBase();
    // ...and settings.jsonc immediately after it, which IS the precedence
    // (docs/features/settings/settings-inventory.md 判断13/18, and --settings-selftest L2/L5):
    //
    //     built-in defaults  <  prefs.txt  <  settings.jsonc  <  command line
    //
    // The file the user wrote for THIS application beats what the application
    // happened to be in when it last quit; a flag on this one run beats the
    // file. Nothing between these two lines and the cliFrame line below may
    // set a preference, or that order stops being true.
    loadSettings();
    if (cliFrame >= 0) {
        app.frameMode = cliFrame;                  // for this run only: not saved
        // ...and the ledger, so the Preferences row says which of the five layers
        // is deciding the title bar (判断13). --frame is claimed HERE rather than
        // in parseCli because it is read a hundred lines before parseCli runs -
        // the frame is chosen while the window is being created - and a flag that
        // decided a value but claimed nothing is the badge showing "this machine"
        // for something no preference of this machine set.
        settingsOriginCli(SK_titleBar, "--frame");
    }
    // ...and --ui-scale, applied HERE so it beats settings.jsonc (判断13: the
    // command line is the temporary override, and there must not be two truths).
    // A value this program cannot draw at is refused BY NAME and the run carries
    // on with what the display said - the settings file's own rule, so that the
    // flag and the key cannot mean different things for the same number.
    if (cliUiScale >= 0.0f) {
        if (cliUiScale == 0.0f || uiScaleOverrideValid(cliUiScale)) {
            app.uiScaleOverride = cliUiScale;
            g_uiScaleOverrideHow = cliUiScale > 0 ? "--ui-scale" : nullptr;
            settingsOriginCli(SK_uiScale, "--ui-scale");
        } else {
            fprintf(stderr, "--ui-scale expects 0 (work it out from the display) "
                            "or 0.5 .. 4; ignoring %g\n", (double)cliUiScale);
        }
    }
    // --settings-template: print a settings.jsonc carrying THIS user's current
    // non-default values, and exit. It is the migration path off prefs.txt and
    // it writes nothing - 判断3 is that the app never writes this file, and a
    // file the app created behind the user's back is not a file the user wrote.
    // Placed here so that what it prints is the resolved state, flags included.
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--settings-template")) {
            fputs(settingsTemplateText().c_str(), stdout);
            return 0;
        }
    // Installed before anything can fail, so the two messages below can quote
    // GLFW instead of shrugging. Storing only - it prints nothing by itself.
    GLFWwindow* win = nullptr;
    const char* glslVersion = nullptr;
    if (!noWindow) {
        glfwSetErrorCallback(glfwErrorSink);
        if (!glfwInit()) {
            fprintf(stderr, "glfwInit failed: %s\n",
                    glfwReasonOr("no GLFW error reported").c_str());
            return 1;
        }
        // From here glfwGetPlatform() may be asked - which is what decides
        // whether window coordinates are logical or physical (#257), and
        // therefore what the restore below multiplies by.
        g_glfwUp = true;
        glslVersion = applyGlContextHints();   // the same context --gl-probe asks for
        if (benchFrames || !g_browseKeys.empty()) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        // How a Linux desktop matches a window to its launcher: without these the
        // WM_CLASS is GLFW's own "GLFW-Application", the .desktop file written by
        // tools/install_shortcut.sh cannot claim the window, and GNOME/KDE show a
        // generic icon in a second, ungrouped dock entry. Ignored elsewhere.
        glfwWindowHintString(GLFW_X11_CLASS_NAME, "viewer");
        glfwWindowHintString(GLFW_X11_INSTANCE_NAME, "viewer");
        glfwWindowHintString(GLFW_WAYLAND_APP_ID, "viewer");
        // How big, and where. Restored from prefs unless this run has a reason
        // not to, and there are three:
        //   * a SCRIPTED run has to be reproducible on any machine (above);
        //   * a SECONDARY window is placed by the --window-offset cascade it was
        //     spawned with, and restoring the main window's geometry on top of
        //     that offset would undo the one thing the offset exists to do -
        //     it would also come up maximized over the parent that spawned it,
        //     which is the parent it was meant to sit beside;
        //   * nothing has been saved yet, which is every first run.
        // The size is created directly rather than set afterwards, so the window
        // never flashes at 1600x1000 on its way to the size it is supposed to be.
        int startW = WIN_DEF_W, startH = WIN_DEF_H;
        WinRect want;
        bool wantPos = false, wantMax = false;
        if (!scriptedRun && !g_secondary && !winOffX && !winOffY && app.winW > 0) {
            float s = scaleAtPos(app.winX, app.winY);
            want.x = app.winX;
            want.y = app.winY;
            want.w = (int)lround(app.winW * s);
            want.h = (int)lround(app.winH * s);
            wantPos = fitSavedWindow(want, monitorWorkAreas(), uiWindowPosKnown());
            startW = want.w;
            startH = want.h;
            wantMax = app.winMax;
        }
        win = glfwCreateWindow(startW, startH,
                               (std::string("viewer  ") + viewerVersion()).c_str(),
                               nullptr, nullptr);
        if (!win) {
            // THE line the Windows and macOS CI runners printed once per selftest,
            // with no reason attached - which is what made a machine with no GL
            // indistinguishable from 21 broken tests. GLFW knew why the whole time.
            fprintf(stderr, "window creation failed: %s\n",
                    glfwReasonOr("no GLFW error reported").c_str());
            fprintf(stderr, "  is it this machine or is it this test? "
                            "`viewer --gl-probe` answers that alone.\n");
            return 1;
        }
        applyWindowIcon(win, false);
        // The frame comes up before the first frame is drawn, so the window never
        // flashes a system title bar it is about to lose. --frame on the command
        // line wins over the preference for this run and is not written back: it is
        // the way out if a window manager makes a mess of the integrated one.
        window_frame::init(win);
        window_frame::setMode(app.frameMode ? window_frame::Integrated : window_frame::System);
        // After setMode, never before: switching the frame off changes the
        // decoration, and a window manager is entitled to move the window when
        // it does. Maximizing last, so the rectangle above stays the one the
        // restore button gives back.
        if (wantPos) glfwSetWindowPos(win, want.x, want.y);
        if (wantMax) glfwMaximizeWindow(win);
        if (winOffX || winOffY) {
            // "Open in new window" passes --window-offset 40,40: the child must not
            // land exactly on top of its parent, or nobody can tell it opened
            int wx = 0, wy = 0;
            glfwGetWindowPos(win, &wx, &wy);
            glfwSetWindowPos(win, wx + winOffX, wy + winOffY);
        }
        glfwMakeContextCurrent(win);
        glfwSwapInterval(benchFrames ? 0 : 1);   // benchmark must not be vsync-limited
        installWakeCallbacks(win);        // before ImGui's backend: it chains to these
        glfwSetDropCallback(win, dropCallback);
        g_haveWindow = true;
    }   // if (!noWindow)

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    // a blinking caret would force a redraw several times per second, which over
    // ssh X11 means retransmitting the window just to animate a cursor
    io.ConfigInputTextCursorBlink = false;
    // remember the panel layout between runs (user preference, not session data)
    static std::string iniPath;
    {
        std::error_code ec;
        std::filesystem::path cfg;
#if defined(_WIN32)
        if (const char* ad = getenv("APPDATA")) cfg = std::filesystem::u8path(ad);
#else
        if (const char* hm = getenv("HOME")) cfg = std::filesystem::u8path(hm) / ".config";
#endif
        // scripted runs (selftest, bench, --no-window) must neither read nor
        // write the user's layout - same rule the exit path applies to
        // autosave/prefs, and the same rule the window geometry above applies.
        // A run with no window has no layout to remember either.
        //
        // scriptedRun, read from argv a few hundred lines up, because that is
        // the only thing that exists this early. This used to ask parseCli's
        // `!g_browseKeys.empty()` instead, which is set BELOW this point and so
        // was always false here: every GUI selftest read and wrote a layout.ini,
        // and only the APPDATA that CMakeLists.txt pins kept ctest off the
        // developer's own (defect D-1 in
        // docs/verification/results/20260803-ui.md measured the md5 changing on
        // a run by hand). Closing that hole used to make selftest.browse-dbl fail
        // every time, because its scripted double-click was aimed at a panel
        // whose place came from the layout.ini an EARLIER test in the shared
        // home left behind. That defect is fixed where it belonged - the run
        // that pins the panel's width now pins its display order too, see
        // g_rbForceW below - so the hole closes here with nothing propping it.
        if (scriptedRun) cfg.clear();   // covers --no-window and --bench* too
        if (!cfg.empty()) {
            cfg /= "viewer";
            std::filesystem::create_directories(cfg, ec);
            if (!ec) {
                iniPath = (cfg / "layout.ini").u8string();
                io.IniFilename = iniPath.c_str();
                app.resetLayout = !std::filesystem::exists(cfg / "layout.ini", ec);
            }
        }
        if (iniPath.empty()) { io.IniFilename = nullptr; app.resetLayout = true; }
    }
    migrateLayoutIni(iniPath);   // before ImGui reads it; see the function

    float xs = 1, ys = 1;
    // 1.0 with no window: the scale is a property of the monitor the window
    // landed on, and there is neither. Everything downstream (uiScale, the font
    // size, ui_theme) then reads exactly what a 100% display would give.
    if (win) glfwGetWindowContentScale(win, &xs, &ys);
    (void)ys;
    // #257. The OS name decided nothing here any more: what decides it is
    // whether a window unit is a device pixel or a logical one, and on the
    // platforms where it is logical the platform has ALREADY multiplied. See
    // core/app/uiscale.inc - this is the one call site the whole issue is about,
    // and scaleAtPos() above answers the same question for the window size.
    // "prefs.txt" is the fourth answer and it is not a fallback: the Preferences
    // row writes there, and a value nothing NAMED (no flag, no settings.jsonc
    // line) but that is nevertheless set came from this machine's own prefs.
    const UiScaleDecision uis =
        uiScaleDecision(uiLogicalCoords(), xs, app.uiScaleOverride,
                        g_uiScaleOverrideHow ? g_uiScaleOverrideHow : "prefs.txt");
    const float uiScale = uis.ui;
    const float fontScale = uis.font;
    // ONE line, on stderr, every start. The next report of this shape is
    // answered by asking for it instead of by guessing which backend a laptop
    // took: it names the platform GLFW actually chose, what the monitor said,
    // both numbers that came out, and who decided them.
    fprintf(stderr, "ui scale: platform=%s content=%.2f -> ui %.2f font %.2f (%s)\n",
            uiScalePlatformName(uiGlfwPlatform()), xs, uiScale, fontScale, uis.how);
    app.uiScale = uiScale;
    ui_theme::apply(app.themeVariant, app.themeAccent, uiScale, app.compactUi);
    // ---- ARMED BEFORE THE FIRST UNTRUSTED BYTE (review) --------------------
    // This used to sit below, after the GL backends were initialised, which put
    // it AFTER the font atlas is baked - and a font file is the first input
    // this process reads that it did not write itself. stb_truetype cannot be
    // made safe against a truncated one (see sfntLooksSane), so the crash it
    // can still take has to at least leave a line behind; without this, the
    // measured failure was exit 139 with no output and no crash record.
    //
    // Nothing here depends on GL or on ImGui: openCrashFile() needs
    // autosavePath(), which needs the instance slot, and that was claimed
    // hundreds of lines above. The handler itself only write()s.
    openCrashFile();
    for (int sig : { SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGTERM }) signal(sig, crashHandler);
    // WHICH font, and - if none - which paths were looked at. The override is
    // read from settings.jsonc / prefs.txt, both of which have already loaded
    // by the time the window is made (loadPrefs and loadSettings are hundreds
    // of lines above), so a value typed there is in force on the very next
    // start rather than the one after it.
    // ...and the BREADCRUMB from the last start (review P1-A layer 2). If it is
    // there, the last run of this program did not survive baking the fonts it
    // names, so those files are passed over now - see fontBakeCrumbWrite below
    // and the long comment at fontBakeCrumbPath() for why no amount of checking
    // replaces this.
    const std::vector<std::string> crumb = fontBakeCrumbRead();
    const std::vector<std::string> crumbForever = fontBakeCrumbForever();
    g_fontChoice = jpFontChoice(g_settingsFontPath, crumb, crumbForever);
    // READ, ACTED ON, ACCOUNTED - in that order and in one place (review round
    // 5 P2, corrected in round 6). `crumb` is what the rest of this start
    // reasons from (the choice above, cjkMergeFontPath below, and the font
    // message), so the lines on disk have done their whole job the moment the
    // choice is made, and a start that skipped EVERY candidate must account
    // them exactly like one that skipped a single file - the round-5 reason,
    // which still holds.
    //
    // What round 5 got wrong was the ACT: it DELETED the line, so the start
    // after it had no record and baked the same file again, and on a machine
    // with one usable font every other start died for ever. Accounting turns
    // the line into a record instead, which is what lets the retry happen once
    // and then stop. The whole policy is beside fontBakeCrumbRead().
    fontBakeCrumbAccount();
    const std::string fontPath = g_fontChoice.path;
    static ImVector<ImWchar> fontRanges;
    cjkFontRanges(io.Fonts, fontRanges);
    // ...and BEFORE a single byte of a font file is touched, write down which
    // files are about to be read. If the process dies between here and
    // fontBakeCrumbClear() below, the next start finds this and does not repeat
    // it. Both faces go in: a merge reads two files and either can be the one
    // that kills the process.
    {
        std::vector<std::string> about;
        if (!fontPath.empty()) about.push_back(fontPath);
        if (const std::string m = cjkMergeFontPath(fontPath, crumb); !m.empty())
            about.push_back(m);
        fontBakeCrumbWrite(about);
    }
    ImFont* jp = fontPath.empty() ? nullptr
        : io.Fonts->AddFontFromFileTTF(fontPath.c_str(), CJK_FONT_PX * fontScale, nullptr,
                                       fontRanges.Data);
    // ---- the SECOND face, merged on top of the first (板306 B) --------------
    // THE ORDER IS THE POINT, and it is why this is a merge rather than a
    // choice. ImFontAtlas merges FIRST COME FIRST SERVED - imgui_draw.cpp's
    // builder skips a code point the earlier face already claimed
    // ("if (dst_tmp.GlyphsSet.TestBit(codepoint)) continue;") - so with Meiryo
    // added first and YaHei merged after it, every Japanese kana and kanji is
    // still drawn by MEIRYO and only the characters Meiryo does not have come
    // from YaHei. Swap the two lines and Japanese text quietly changes typeface
    // to a Chinese face's shapes for the same code points, which is the defect
    // this arrangement exists to avoid. See cjkMergeFontPath() for why Windows
    // needs a second file at all.
    //
    // Nothing is said when there is no second file: the merge is an improvement
    // where it is possible and its absence is not a new failure. What the user
    // is owed is the state of the RESULT, and that is what the two messages
    // below report - either the atlas has the kana or it says which font does
    // not have them.
    std::string mergePath;
    std::vector<std::string> mergeSkipped;       // ...and what the crumb took
    if (jp) mergePath = cjkMergeFontPath(fontPath, crumb, &mergeSkipped);
    if (!mergePath.empty()) {
        ImFontConfig m;
        m.MergeMode = true;
        if (!io.Fonts->AddFontFromFileTTF(mergePath.c_str(), CJK_FONT_PX * fontScale, &m,
                                          fontRanges.Data))
            mergePath.clear();          // unreadable: one face, and say nothing
    }
    g_fontMergePath = mergePath;
    if (!jp) {
        ImFontConfig cfg; cfg.SizePixels = 13.0f * fontScale;
        io.Fonts->AddFontDefault(&cfg);
    }
    fontAtlasBake(fontRanges, fontScale, /*fontLoadFailed=*/!fontPath.empty() && !jp);
    // SURVIVED. The breadcrumb's whole meaning is "a start got this far and did
    // not come back", so it is removed the instant this one does - immediately
    // after the bake returns, before anything else can fail for its own reasons
    // and leave a crumb that blames the font.
    fontBakeCrumbClear();
    // ---- EVERY WAY THIS CAN HAVE GONE WRONG REACHES A SENTENCE OF ITS OWN,
    // except for the one pair that is deliberately one sentence (review P1 /
    // P2-8 / P2-9, corrected in round 7). AFTER the bake, because only the
    // built atlas can tell some of them apart.
    //
    // THE PAIR: items 2 and 3 below are two routes to cjkFontUnreadableText -
    // a file that would not load at all and a file stb_truetype could not
    // parse. They are one sentence on purpose, because what the reader must do
    // is the same and the sentence names the file; the earlier wording claimed
    // the list was a set of distinct sentences, which it never was. C7's
    // pairwise matrix is over the SENTENCES, so it does not contradict this.
    //
    // THE HEADING DOES NOT COUNT THEM, and that is deliberate: it said "FOUR"
    // while listing five, a sixth was added inside the chain, and the fifth
    // item's own text then said "one of the five" - three statements of the
    // size of one set, two of them wrong (review round 6). A number here is a
    // second copy of something the code below already says; the test is what
    // asserts that every cause has a sentence of its own.
    //
    //  1. Nothing was found at all              -> the list of paths looked at.
    //  2. A file WAS chosen and would not load  -> which file. (This used to
    //     say "no CJK font found", which sent the reader to look for a font
    //     they already had.)
    //  3. It loaded and stb_truetype could not parse it -> which file, and that
    //     only Latin will draw. CFF2 is the case with a name.
    //  4. It parsed and simply has no CJK       -> which file. fc-match answers
    //     sans:lang=ja with DejaVu Sans on a machine with no Japanese font, so
    //     this is what the fallback actually produces on the Ubuntu runner.
    //  5. A START DIED baking a font, so this one skipped it -> which file,
    //     what is being used instead, and how to get out of it. It comes FIRST
    //     because it is the only one here the user must act on to restore what
    //     they asked for. It has two forms, and the breadcrumb file's path is
    //     passed in because the second one names it: a file that has killed two
    //     starts is not tried again, and deleting that record is one of the two
    //     ways back.
    if (g_fontChoice.skippedAfterCrash) {
        toast(cjkFontCrashSkipText(g_fontChoice, fontBakeCrumbPath()), true);
    } else if (!jp) {
        if (g_fontChoice.path.empty()) toast(cjkFontMissingText(g_fontChoice), true);
        else                           toast(cjkFontUnreadableText(g_fontChoice), true);
    } else if (g_fontAtlasCost.buildFailed) {
        toast(cjkFontUnreadableText(g_fontChoice), true);
    } else if (!g_fontAtlasCost.mergeDropped.empty()) {
        //  6. Two faces would not bake together and the primary alone did, so
        //     the second face's characters are gone. Before the "no CJK" check
        //     below because the atlas DOES have CJK in this case - it is the
        //     simplified half that is missing, and only this sentence says so.
        toast(cjkFontMergeDroppedText(g_fontAtlasCost, g_fontChoice), true);
    } else if (!fontAtlasHasCjk()) {
        toast(cjkFontNoGlyphsText(g_fontChoice), true);
    } else if (strcmp(g_fontChoice.how, "Chinese face (no Japanese face on this machine)") == 0) {
        // Not an error: the names DRAW. But 板306 B exists to keep Japanese
        // glyphs in a Japanese face, and this is the one path where that is
        // impossible - so it is said rather than left to be discovered.
        toast(cjkFontChineseFallbackText(g_fontChoice), true);
    }
    // ...and the SECOND FACE the breadcrumb took away, which is independent of
    // every branch above: the primary can be perfectly fine and the merge face
    // still gone, and until round 7 that happened in silence.
    //
    // ONLY WHEN THERE IS NO SECOND FACE AT ALL. Round 7 toasted on "a candidate
    // was skipped", and a machine with two Chinese faces skips the first and
    // merges the second - so it said "baked one face, simplified Chinese will
    // show '?'" about an atlas that had both (review round 8 P2).
    // cjkMergeFontPath now clears the list when it takes a later candidate, and
    // this says the same thing a second way, because the toast is the half the
    // reader sees.
    if (mergePath.empty() && !mergeSkipped.empty())
        toast(cjkFontMergeSkippedText(mergeSkipped, g_fontChoice), true);
    // ...and the settings file's refusal, held since loadSettings() because
    // that ran before there was a context to draw a toast in (see the function).
    // After the font toast, so that "your settings file would not parse" is the
    // one left on screen if both happened.
    settingsToastIfAny();
    // The glyphs were baked at fontScale but the UI is laid out at uiScale, so
    // wherever the two differ the atlas has to be shrunk back to the size the
    // layout expects. That is the whole trick of a LOGICAL-coordinate platform
    // (#257): text is rasterized at the display's real resolution and then
    // drawn one point per point. It used to be spelled `#if __APPLE__`, which
    // was the same condition by accident - Cocoa was the only logical platform
    // the code knew about - and Wayland fell through it into a 4x UI.
    if (fontScale > 0.0f && fontScale != uiScale)
        io.FontGlobalScale = uiScale / fontScale;

    // The two BACKENDS - platform and renderer - are the only part of ImGui that
    // needs the window and the GL context. The context itself, the style, the
    // font atlas and every panel helper that computes rather than draws are
    // pure CPU and are set up above regardless, which is what lets a selftest
    // run with --no-window. Drawing a frame still needs these: see needWindow().
    if (win) {
        ImGui_ImplGlfw_InitForOpenGL(win, true);
        ImGui_ImplOpenGL3_Init(glslVersion);
    }

#if !defined(_WIN32)
    signal(SIGPIPE, SIG_IGN);   // a dead ssh peer must not kill the viewer mid-write
#endif

    plugin_host::loadAll(
        { plugin_host::exeDir() + "/plugins", plugin_host::exeDir() + "/../plugins" },
        [](const std::string& m, bool err) {
            if (err) toast(m, true);
            fprintf(stderr, "%s\n", m.c_str());
        });

    parseCli(argc, argv);

    {   // #319: a start that names nothing comes back where the last one left
        // off. After parseCli, because what the command line named is the
        // decision's main input; before any selftest, because S0 of
        // --startup-selftest asserts on what this very run decided. A scripted
        // run does not even scan: the user's autosave is not its business.
        StartupRestoreIn in;
        in.scripted = scriptedRun;
        in.noSession = g_cliNoSession;
        in.cliOpens = g_cliNamesOpen;
        if (!scriptedRun) {
            in.offer = recoveryOfferIn(viewerConfigDir(), currentPid(), nullptr);
            std::error_code ec;
            if (!in.offer.empty())
                in.offerBytes = std::filesystem::file_size(pathFromUtf8(in.offer), ec);
        }
        g_startupRestore = startupRestoreDecide(in);
        startupRestoreApply(g_startupRestore);
        // The decision puts scripted first; this is the line that keeps it
        // there for every selftest, not only the one that asks.
        if (scriptedRun && g_startupRestore.why != SR_Scripted) {
            fprintf(stderr, "startup: a scripted run decided \"%s\" - refusing to "
                            "go on with the user's session\n",
                    startupRestoreWhyName(g_startupRestore.why));
            return 1;
        }
    }

    #include "selftest/picker.inc"

    #include "selftest/localbrowse.inc"

    #include "selftest/fmtgate.inc"

    #include "selftest/browse.inc"

    #include "selftest/rtemporal.inc"

    #include "selftest/batch.inc"

    #include "selftest/sessiondoor.inc"

    #include "selftest/startup.inc"

    #include "selftest/export.inc"

    #include "selftest/series.inc"

    #include "selftest/sweepfile.inc"

    #include "selftest/close.inc"

    #include "selftest/newwin.inc"

    #include "selftest/srcmap.inc"

    #include "selftest/watch.inc"

    // ...and the same rule with a PEER on the other side of it (watch-design
    // §1's remote bullet). Its own file for selftest.rtemporal's reason: it
    // needs the standalone viewer-serve binary, or "the peer grouped that
    // folder" cannot be told from "I did".
    #include "selftest/rwatch.inc"

    // ...and a READER on the other side of the link (issue #180). Its own file
    // for rwatch's reason exactly: it needs the standalone viewer-serve binary,
    // because "the reader ran in the PEER's python" cannot be told from "it ran
    // in mine" by a client talking to itself - and that IS the claim.
    #include "selftest/rreader.inc"
    #include "selftest/rnpz.inc"

    // ...and the aggregate computed WHERE those pixels are (stage 5). Same
    // reason for the standalone peer, one level up: "the peer measured it"
    // cannot be told from "this process did" without a peer.
    #include "selftest/rmeasure.inc"

    #include "selftest/media.inc"

    // settings.jsonc: the dialect, the load order and the two refusals.
    // Windowless because every assertion is a value or a string, and it takes
    // no fixture directory because it writes its own into its per-test TMP -
    // which for THIS test is the point, not the housekeeping (see the file).
    if (g_settingsSelftest) return settingsSelftest();

    // Named recipes for headerless RAW (#166): the library in settings.jsonc,
    // the session's size -> recipe binding, and the two negatives - a saved
    // recipe never applies on its own, and a binding survives nothing.
    // Windowless for the settings reasons: every assertion is a pixel value, a
    // width or a string. It writes its own fixtures into its own temp dir.
    if (g_rawRecipeSelftest) return rawRecipeSelftest();

    // The ROI table's numbers. Windowless, so it runs on every runner in the
    // matrix rather than only on the one that has a GL context - see
    // roiStatsSelftest(), and V19 below for the half of it that does draw.
    if (g_roiStatsSelftest) return roiStatsSelftest();

    // The same panel's table as a DOCUMENT (issue #67), including the rectangle
    // it is the only table to carry as a value. Windowless for the roistats
    // reasons and one more: buildRoiExport() draws no frame at all.
    if (g_roiExportSelftest) return roiExportSelftest();

    // A and B on one document. Windowless for the same reason - what it asserts
    // is what the Statistics panel PRINTS, and that is CPU on both sides of the
    // window branch.
    if (g_abEqSelftest) return abEqSelftest();

    // The value highlight (#68): the drag -> interval mapping, the paint inside
    // renderDocRGBA, the count the painting loop makes, and what the panel and
    // the badge SAY. Windowless for the abeq reasons - fixtures in memory, and
    // every assertion is a byte, a count or a string.
    if (g_histHlSelftest) return histHlSelftest();
    // The histogram zoom (#309): re-binning, the linked range, the drag switch.
    // Windowless for the histhl reasons.
    if (g_histZoomSelftest) return histZoomSelftest();

    // The hover readout (#292): the Inspector's Pixel table, the status bar and
    // the texture say the same three numbers about one sample. Windowless for
    // the histhl reasons - fixtures in memory, every assertion a string or a
    // byte.
    if (g_hoverSelftest) return hoverSelftest();

    // Frame stepping never changes the picture's size on screen (#250): the
    // shared view against frames sitting at two resolution levels. Windowless
    // for the histhl reasons - the fixtures are sizes and every assertion is a
    // product of two numbers.
    if (g_frameSizeSelftest) return frameSizeSelftest();

    // How big to draw the UI (#257): the decision table over logical vs
    // physical window coordinates, and the restored window clamped into a work
    // area. Windowless for the framesize reasons and one that is stronger here -
    // the platform under test is one no machine in this project can run, so the
    // decision is a pure function and this asserts it as one.
    if (g_uiScaleSelftest) return uiScaleSelftest();

    // Japanese and Chinese filenames draw as themselves (板306). Windowless for
    // the uiScaleSelftest reasons and one that is stronger here: the subject IS
    // the font atlas, the atlas is rasterised on the CPU by stb_truetype, and
    // start-up builds it whether or not there is a renderer to hand it to - so
    // this test interrogates the very atlas the user would be looking at.
    if (g_cjkFontSelftest) return cjkFontSelftest();
    if (g_videoSelftest) return videoSelftest();
    if (g_vreadSelftest) return vreadSelftest();

    // The open worker (#232 stage 2): openPath returns with nothing read, the
    // loop runs while the reading happens, pumping lands what the synchronous
    // door lands, Stop leaves nothing - and the scripted default still opens
    // synchronously, without which the other four prove nothing. Windowless for
    // the videoSelftest reasons: counts, pixels and registry lookups.
    if (!g_asyncOpenSelftest.empty()) return asyncOpenSelftest(g_asyncOpenSelftest);

    // Which dll computed the Analysis grid (#46 stage 1): the host's ledger,
    // through the real panel. Windowless because every assertion is a string.
    if (g_anaProvSelftest) return anaProvSelftest();

    // The stack mouth (ABI v3 §5) and the partial-load contract (§6): a fixture
    // dll pulling a real stack. Windowless for the same reason - the subject is
    // a number derived by hand and the order two decisions are made in.
    if (g_stackAnaSelftest) return stackAnaSelftest();

    // The five SHIPPED analyzers on the v3 mouth (docs/reference/abi-v3.md §1): what each
    // declares, where the declaration surfaces, and - the larger half - that
    // moving them there moved no result. Windowless for the anaprov reasons.
    if (g_bundledSelftest) return bundledSelftest();

    #include "selftest/verify.inc"

    #include "selftest/aset.inc"

    #include "selftest/setanalysis.inc"

    // The same rows folded on a peer. Late rather than beside --rplugin-selftest
    // because its LOCAL half opens the fixture through the real loader, which
    // needs the startup this block sits after; --remote-exe still has to reach
    // it, or "test the standalone peer" silently tests this binary against
    // itself (the #134 reason, unchanged).
    if (!g_rsetSelftest.empty())
        return rsetSelfTest((app.remoteExe.empty() ? app.exePath : app.remoteExe).c_str(),
                            g_rsetSelftest.c_str());

    #include "selftest/detrend.inc"

    #include "selftest/derive.inc"

    #include "selftest/reload.inc"

    #include "selftest/fmtreg.inc"

    #include "selftest/stackavg.inc"

    // The values a float32 cannot hold, and what is shown for them. Beside
    // stackavg because it is the same kind of test - fixtures whose expected
    // answer is arithmetic, asserted on the NUMBER and never on a menu item -
    // and after it because stackavg's "a sum float32 cannot carry" fixture is
    // the nearest neighbour this claim has in the tree.
    #include "selftest/precision.inc"
    #include "selftest/profile-noise.inc"

    // The four sites that compute "sigma of the row / column means" (板 303).
    // Directly after profile-noise.inc because one of the four IS
    // computeProfileNoise and the fixtures are of the same kind - analytic, with
    // the expected value a rational derived by hand.
    #include "selftest/rowcolsigma.inc"

    // The Projection frame statistics over every pixel, on a worker, keyed
    // (issue #283). Beside rowcolsigma.inc: the same panel's numbers, held
    // against a scan written out in the test.
    #include "selftest/projframe.inc"

    // The Projection table's numbers, lined up on the point (issue #313). Beside
    // projframe.inc: the same table, and the same claim that the TSV is untouched.
    #include "selftest/numalign.inc"

    // An ssh that failed says so (issue #324): deployPeer, runSshCommand and the
    // Session's handshake against `<this binary> --fake-ssh`. Here because it
    // drives deployPeer, which open_dispatch.inc defines well above.
    #include "selftest/sshfail.inc"

    // A second window on the same host loads the stack (issue #330): the
    // relayed fetch, the new-window argv opened through parseCli, and the
    // install temporaries. After sshfail.inc for the fake ssh it shares, and
    // here for what it calls: openRemoteStack, newWindowArgv, deployPeer's
    // install commands.
    #include "selftest/twowin.inc"

    // The three shipped analyzers that had no value assertion at all (板 304).
    // Beside rowcolsigma.inc because it is the same discipline on the other side
    // of the ABI: analytic fixtures whose answer can be written down.
    #include "selftest/anavalue.inc"

    // A stack plays like a video (#334): the state machine on an injected
    // clock, Space, B's follow, the remote wait, y4m's F and the session.
    // After anavalue.inc only because it is the newest; it needs openPath and
    // the session, both long defined by here.
    #include "selftest/playback.inc"

    #include "selftest/abstats.inc"

    #include "selftest/tile.inc"

    #include "selftest/scan.inc"

    // ...and the LOCAL half of the same door, pinned as an ANSWER rather than
    // as a count: #236 rewrote how scanFolderGroups computes it and claims the
    // answer is untouched. Beside scan.inc because the two are one question
    // asked over two transports.
    #include "selftest/folderscan.inc"

    #include "selftest/range.inc"

    #include "selftest/export-tsv.inc"

    #include "selftest/framestats.inc"

    #include "selftest/lin.inc"

    #include "selftest/seriespanel.inc"

    // Everything past this point draws. Every selftest that can run windowless
    // has returned above, so reaching here with no window means either
    // --no-window on a test that needs one (say so, by name) or --no-window on
    // a normal start, which is a window the user asked for and cannot have.
    // Set for a scripted run that must be the only writer of the state it asserts;
// read by the frame loop, which would otherwise clear watchPaused every frame.
static bool g_watchSuppressed = false;

// The keyboard test drives the Browse panel by hand and asserts what the
    // panel SAYS. A Watch poll (PR #162) re-lists the same directory every few
    // seconds over the same session, and the reply carries the peer's real
    // protocol version - which overwrites the one `setpv` injected a few
    // actions earlier, so `chkproto` finds an agreeing peer and no notice.
    // Seen on main, Linux CI: `chkproto:1 -> peer v10 line="10 items"`. Nothing
    // about that is wrong for a user (the version DOES come from the
    // connection); it is a test that wants no other writer while it is
    // asserting. So this run does not watch anything - the Watch behaviour has
    // its own tests (--watch-selftest, --rwatch-selftest, browse B0-B6).
    //
    // watchPaused, NOT watchEnabled: the latter is the prefs key `watchfiles`,
    // and this process saves its preferences on the way out. Written the other
    // way, one keyboard run leaves `watchfiles 0` in the pinned prefs and every
    // LATER test in that home starts with Watch off - which is exactly what
    // happened when this was first written, and it read as "the poll never
    // issues" in the browse B group rather than as anything to do with prefs.
    if (!g_browseKeys.empty()) g_watchSuppressed = true;
    if (!g_haveWindow) {
        if (!g_browseKeys.empty()) needWindow("--browse-keys-selftest");
        else if (benchFrames)      needWindow("--bench");
        else fprintf(stderr, "--no-window: there is nothing to run without a "
                             "window - it exists for the selftests that never "
                             "draw, and none was asked for.\n");
        return 1;
    }

    #include "selftest/browse-keys.inc"

    std::vector<double> benchMs;
    int benchLeft = benchFrames;
    if (benchFrames) {                 // exercise every panel, not just the defaults
        app.showFiles = app.showInspector = app.showRois = app.showAnalysis = true;
        app.showHistogram = app.showTemporal = app.showProjection = true;
        app.showSeriesAnalysis = true;      // ...which now includes the series selector
        benchMs.reserve(benchFrames);
    }
    if (benchTiles) {
        // ...except here. Every panel open squeezes the canvas to its 50 px
        // floor, where four panes are correctly REFUSED - which is the one
        // thing this run is not trying to measure.
        app.showFiles = app.showInspector = app.showRois = app.showAnalysis = false;
        app.showHistogram = app.showTemporal = app.showProjection = false;
        app.showSeriesAnalysis = false;
    }
    double lastFrameEnd = nowSec();
    // The frame body lives in a callable so it can also run from the window
    // refresh/size callbacks. Win32 runs a MODAL message loop while the user
    // drags a window edge: DispatchMessage never returns until the drag ends, so
    // a main loop that only draws between events shows a frozen window for the
    // whole resize. GLFW 3.4 sets no timer there, so the repaint has to come from
    // inside the callback.
    g_drawFrame = [&]() {
        double frameBodyT0 = nowSec();
        // ONE PASS, ONE NUMBER (板 275 R4). uiFrame is bumped by the loop below,
        // but the window refresh / size / pos callbacks call redrawNow() ->
        // g_drawFrame() while the OS owns the thread during a resize, so a
        // single uiFrame can contain several complete draws. Anything asking
        // "did this happen in the pass on screen right now" counts passes: with
        // uiFrame, a window resize made the value highlight's stamps stale
        // INSIDE one frame and the footer fell silent over visible paint.
        app.drawPass++;
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        if (g_injMouse.x >= 0) {            // see g_injMouse: after the backend
            io.AddMousePosEvent(g_injMouse.x, g_injMouse.y);
            static int injHeld = -1;
            if (injHeld != g_injMouseBtn) {
                if (injHeld >= 0) io.AddMouseButtonEvent(injHeld, false);
                if (g_injMouseBtn >= 0) io.AddMouseButtonEvent(g_injMouseBtn, true);
                injHeld = g_injMouseBtn;
            }
        }
        ImGui::NewFrame();
        // --browse-keys "blur": give focus to nothing, so the next keys prove
        // the main view still owns them when the Browse panel does not
        if (g_browseKeysBlur) { g_browseKeysBlur = false; ImGui::SetWindowFocus(nullptr); }
        // ImGui hands input out over several frames (ConfigInputTrickleEventQueue):
        // NewFrame stops mid-queue on a wheel-after-move or a second action on one
        // button and KEEPS the rest for later. An event-driven loop that sleeps
        // there replays stale input at the idle timeout instead - one wheel notch
        // every 250 ms, for seconds, after the user has stopped. Measured: a
        // 30-event burst took ~15 s to drain; with this line, ~7 ms.
        if (!ImGui::GetCurrentContext()->InputEventsQueue.empty()) wakeUi(1);

        // shortcuts
        pollFileDialog();
        pollReader();          // a running reader, and what it has printed so far
        // modals (RAW dialog etc.) own the keyboard: no global shortcuts underneath —
        // Ctrl+W during reinterpret would shift the replaceIdx target image
        bool popupOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        // The Browse panel binds the arrows, Home/End and Ctrl+F for its own
        // row navigation, gated on ITS focus. This block runs before any panel
        // draws and knows nothing about focus, so every key both of them bind
        // fires TWICE - once here on the main view, once there on the listing.
        // One rule, computed once, applied to every key the panel claims.
        ImGuiWindow* nav = ImGui::GetCurrentContext()->NavWindow;
        bool remoteFocused = nav && nav->RootWindow &&
                             rbIsBrowseWindowName(nav->RootWindow->Name);
        if (!io.WantTextInput && !popupOpen) {
            // Cmd/Ctrl+O means "open what is selected" (2026-08-03, user), the
            // way it does on macOS - not "show me a file dialog". Inside Browse
            // it rides with Enter, where the selection is. Outside it, there is
            // no selection to open, so it goes to the place where there would
            // be one rather than doing nothing at all.
            if (!remoteFocused && ImGui::IsKeyChordPressed(MODK | ImGuiKey_O))
                rbShowInstance(rbActive());
            // Open Folder keeps its chord: nothing else claims it.
            if (ImGui::IsKeyChordPressed(MODK | ImGuiMod_Shift | ImGuiKey_O)) openFolderDialog();
            if (ImGui::IsKeyChordPressed(MODK | ImGuiKey_W)) closeCurrent();
            // the layer variants (docs/terminology.md): frame-only escape hatch
            // and whole-batch close
            if (ImGui::IsKeyChordPressed(MODK | ImGuiMod_Alt | ImGuiKey_W)) closeCurrent(true);
            if (ImGui::IsKeyChordPressed(MODK | ImGuiMod_Shift | ImGuiKey_W) && cur())
                closeBatch(cur()->batchId);
            if (ImGui::IsKeyChordPressed(MODK | ImGuiKey_S)) saveSessionDialog();
            // Emacs-style navigation: time axis = C-f/C-b, stack axis = C-n/C-p,
            // sequence start/end = C-a/C-e (always Ctrl, also on macOS).
            // Ctrl+F is "find" while the Remote browser owns focus (it jumps to
            // the filter box there), so frame-stepping must yield to it.
            if (!remoteFocused && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F)) gotoFrame(1);
            if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_B)) gotoFrame(-1);
            if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_N)) gotoStack(1);
            if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_P)) gotoStack(-1);
            if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_A)) gotoFrame(0, true, true);
            if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_E)) gotoFrame(0, true, false);
            // Shift+C: the comparison PAST B. It has to be a chord - the
            // plain-key block below is gated on KeyMods == None, so a Shift
            // test inside it can never be true. (It was written there first,
            // and the item was simply dead.) Shift+Backslash is NOT an alias:
            // that is the swap, further down, and 5419de1 briefly binding both
            // keys to both actions made one press do the two at once.
            if (ImGui::IsKeyChordPressed(ImGuiMod_Shift | ImGuiKey_C))
                showCompareSlots();
            // ...and the chord the context menu has been advertising. Tested
            // BEFORE the Shift+C above would ever see it - IsKeyChordPressed
            // matches the modifier set exactly, so the two do not overlap - and
            // it is the same constant the menu prints, so there is no second
            // place for the two to disagree (core/app/state.h CHORD_COPY_DOT).
            if (ImGui::IsKeyChordPressed(CHORD_COPY_DOT)) copyViewDotByDot();
        }
        if (!io.WantTextInput && !popupOpen && io.KeyMods == ImGuiMod_None) {   // plain keys
            if (ImGui::IsKeyPressed(ImGuiKey_F, false)) app.fitRequested = true;
            if (ImGui::IsKeyPressed(ImGuiKey_1, false) || ImGui::IsKeyPressed(ImGuiKey_Keypad1, false))
                app.view.zoom = 1.0f;
            if (ImGui::IsKeyPressed(ImGuiKey_G, false)) {
                app.showGrid = !app.showGrid;
                settingsDisplayGuiChanged(SK_pixelGrid, "appearance.pixelGrid");
            }
            // C is an alias: ImGuiKey_Backslash follows the US scancode, which is
            // not where "\" sits on a JIS keyboard
            if (ImGui::IsKeyPressed(ImGuiKey_Backslash, false) ||
                ImGui::IsKeyPressed(ImGuiKey_C, false)) cycleCompare();
            // B is hold-to-see-B (handled in drawCanvas); Shift+B pins A as B.
            // In blink mode it is a toggle instead - "ぱちぱち" needs a tap, not
            // a held key. Space doubles as the toggle there (it only pans while
            // a drag is in progress, which a blink comparison never is) - that
            // half lives in playSpaceKey below, which owns every Space press.
            if (app.compareMode == App::CmpFlip && cmpB()) {
                if (ImGui::IsKeyPressed(ImGuiKey_B, false)) {
                    app.flipShowB = !app.flipShowB;
                    app.flipNext = ImGui::GetTime() + std::max(app.flipPeriod, 0.05f);
                }
            }
            // nudge the divider: small differences show up when you step it, not
            // when you sweep it with the mouse
            if (app.compareMode != App::CmpOff) {
                float& fr = app.compareMode == App::CmpSplit ? app.splitFrac : app.wipeFrac;
                if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) fr = std::clamp(fr - 0.01f, 0.03f, 0.97f);
                if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) fr = std::clamp(fr + 0.01f, 0.03f, 0.97f);
            }
            // bare O is not bound either - same reasoning as the chord above
            if (ImGui::IsKeyPressed(ImGuiKey_H, false)) app.showHelp = !app.showHelp;
            // M = measure again: rerun the selected analyzer on the current
            // image and ROI set, and bring the Analysis panel forward. This is
            // the whole multi-image comparison loop: arrow key, M, read.
            if (ImGui::IsKeyPressed(ImGuiKey_M, false) && cur() &&
                !plugin_host::analyzers().empty())
                requestMeasure(app.anaSel);
            // P drops a pin at the pixel under the cursor - no click, no modifier
            if (ImGui::IsKeyPressed(ImGuiKey_P, false) && app.hoverX >= 0 &&
                !annBlockedOnPreview())
                addAnn(1, app.hoverX, app.hoverY, 0, 0);
            // X/Y: TOGGLE the selected ROI between its rect and full width / height.
            // Press once = row/column band, press again = restore the remembered rect.
            if (ImGui::IsKeyPressed(ImGuiKey_X, false)) toggleBand(true);
            if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) toggleBand(false);
            // arrows: horizontal = time (frames), vertical = stacks. These six
            // are the Browse panel's row navigation too, so they yield to it
            // exactly as Ctrl+F does - otherwise one Down both steps the browse
            // cursor AND moves the main view to the next STACK, an image the
            // user never navigated to (with the old per-frame range mode that
            // also rewrote its stored black/white; #321 made that rule display
            // only).
            bool navKey = ImGui::IsKeyPressed(ImGuiKey_RightArrow) ||
                          ImGui::IsKeyPressed(ImGuiKey_LeftArrow) ||
                          ImGui::IsKeyPressed(ImGuiKey_DownArrow) ||
                          ImGui::IsKeyPressed(ImGuiKey_UpArrow) ||
                          ImGui::IsKeyPressed(ImGuiKey_Home, false) ||
                          ImGui::IsKeyPressed(ImGuiKey_End, false);
            if (remoteFocused) {
                if (navKey) g_navKeyYielded++;
            } else {
                if (navKey) g_navKeyGlobal++;
                if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) gotoFrame(1);
                if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) gotoFrame(-1);
                if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) gotoStack(1);
                if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) gotoStack(-1);
                if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) gotoFrame(0, true, true);
                if (ImGui::IsKeyPressed(ImGuiKey_End, false)) gotoFrame(0, true, false);
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && app.selectedAnn >= 0)
                deleteAnn(app.selectedAnn);
            // ESC steps outward: deselect the ROI, or - nothing selected -
            // leave the comparison, seats kept. ONE dispatch (escapePressed),
            // never two handlers racing on the same press.
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) escapePressed();
            if (ImGui::IsKeyPressed(ImGuiKey_Equal, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, false))
                app.view.zoom = std::clamp(app.view.zoom * 2.0f, 1.0f / 512, 256.0f);
            if (ImGui::IsKeyPressed(ImGuiKey_Minus, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, false))
                app.view.zoom = std::clamp(app.view.zoom * 0.5f, 1.0f / 512, 256.0f);
        }
        // Shift+\ : flip which one is on top. C is NOT an alias here the way it
        // is for the plain key: Shift+C belongs to the slots (showCompareSlots,
        // above), and both bindings firing on one press swapped A and B at the
        // very moment you asked for the tiles. JIS keyboards keep the swap on
        // the status-bar button and the Files row menu.
        if (!io.WantTextInput && !popupOpen && io.KeyMods == ImGuiMod_Shift &&
            ImGui::IsKeyPressed(ImGuiKey_Backslash, false))
            swapCompare();
        if (!io.WantTextInput && !popupOpen && io.KeyMods == ImGuiMod_Shift &&
            ImGui::IsKeyPressed(ImGuiKey_B, false))
            pinCurrentAsB();
        // Space / Shift+Space (#334): play / pause, play backward - or, in a
        // blink comparison, the A/B toggle. Plain or Shift only; the edges go
        // to playSpaceKey, which decides (core/app/playback.inc).
        {
            const bool keysOk = !io.WantTextInput && !popupOpen &&
                                (io.KeyMods == ImGuiMod_None || io.KeyMods == ImGuiMod_Shift);
            const bool mouseDown = ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
                                   ImGui::IsMouseDown(ImGuiMouseButton_Right) ||
                                   ImGui::IsMouseDown(ImGuiMouseButton_Middle);
            playSpaceKey(keysOk && ImGui::IsKeyPressed(ImGuiKey_Space, false),
                         keysOk && ImGui::IsKeyReleased(ImGuiKey_Space),
                         ImGui::IsKeyDown(ImGuiKey_Space),
                         io.KeyMods == ImGuiMod_Shift, mouseDown);
        }
        // ...and one playback step, BEFORE anything draws: the frame that
        // follows describes the document the step landed on, top to bottom.
        playTick();
        if (!io.WantTextInput && !popupOpen && io.KeyMods == ImGuiMod_Shift &&
            app.compareMode != App::CmpOff) {   // Shift+[ ] : coarse divider steps
            float& fr = app.compareMode == App::CmpSplit ? app.splitFrac : app.wipeFrac;
            if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) fr = std::clamp(fr - 0.10f, 0.03f, 0.97f);
            if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) fr = std::clamp(fr + 0.10f, 0.03f, 0.97f);
        }
        // the caption / exclusion rectangles are rebuilt every frame: menus grow
        // and shrink with the plugins that are loaded
        window_frame::beginFrame(uiScale);
        drawMenuBar(win);
        // before any panel draws: the B cache slots exist only while compare does
        abStatsFrame();
        // B's server aggregate, once per (stack, state), whether or not the
        // Temporal panel is open - A's is fired at the open the same way (#320).
        // cmpB and not abStatsB: a remote B with no frame here yet is exactly
        // the stack the server answers for.
        ensureServerTemporalB(cmpB());
        // ...and before any panel draws, because it closes documents (§3.3)
        pumpReRead();

        ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::Begin("##root", nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings);
        ImGui::PopStyleVar(2);

        const float STATUS_H = 26 * uiScale;
        // dock space fills everything above the status bar; panels dock into it
        ImGuiID dockId = ImGui::GetID("MainDock");
        ImGui::DockSpace(dockId, ImVec2(0, ImGui::GetContentRegionAvail().y - STATUS_H),
                         ImGuiDockNodeFlags_PassthruCentralNode);
        if (app.resetLayout) {        // first run, or View > Reset layout
            app.resetLayout = false;
            ImGui::DockBuilderRemoveNode(dockId);
            ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
            ImGui::DockBuilderSetNodeSize(dockId, ImVec2(vp->WorkSize.x, vp->WorkSize.y - STATUS_H));
            ImGuiID center = dockId, left, right, bottom;
            left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.17f, nullptr, &center);
            right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.24f, nullptr, &center);
            bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.28f, nullptr, &center);
            ImGui::DockBuilderDockWindow("Files", left);
            ImGui::DockBuilderDockWindow("Browse###Remote", left);   // tabbed with Files
            ImGui::DockBuilderDockWindow("Image View", center);
            ImGui::DockBuilderDockWindow("Inspector", right);
            // Tab order = dock order, so Projection leads. The SetWindowFocus
            // below was written to make it the SELECTED tab as well - but that
            // is not what comes out: with the three tabbed, the bench's
            // coverage probe measured HISTOGRAM as the panel that drew, every
            // frame, and Projection as one that never did. Recorded rather than
            // corrected, because which tab leads is a UI question and the bench
            // no longer depends on the answer (it lays all three out side by
            // side, above), and because a comment asserting the opposite of
            // what was measured is how the wrong number got believed.
            if (benchPanels) {          // every --bench run: all three at once
                ImGuiID bp1 = bottom, bp2, bp3;
                bp2 = ImGui::DockBuilderSplitNode(bp1, ImGuiDir_Right, 0.66f, nullptr, &bp1);
                bp3 = ImGui::DockBuilderSplitNode(bp2, ImGuiDir_Right, 0.50f, nullptr, &bp2);
                ImGui::DockBuilderDockWindow("Projection", bp1);
                ImGui::DockBuilderDockWindow("Histogram", bp2);
                ImGui::DockBuilderDockWindow("Temporal", bp3);
            } else {
                ImGui::DockBuilderDockWindow("Projection", bottom);
                ImGui::DockBuilderDockWindow("Histogram", bottom);
                ImGui::DockBuilderDockWindow("Temporal", bottom);
            }
            ImGui::DockBuilderFinish(dockId);
            ImGui::SetWindowFocus("Projection");
            // ROIs and Analysis stay floating (they follow the work, not the
            // frame). ARMED here, applied at each panel's own Begin: addressed
            // by NAME from this line, a window neither of them has submitted
            // yet, it moved nothing at all. See floatPanelPlacement.
            floatPanelPlacement(vp->WorkPos, vp->WorkSize, uiScale,
                                g_placeRois, g_placeAnalysis);
        }

        if (app.showFiles) { if (panelBegin("Files", &app.showFiles)) drawFileList(); ImGui::End(); }
        // Browse: N windows, one per instance. Instance 1 is "Browse###Remote"
        // (the singleton's id, so layouts and the dock builder keep working)
        // and only ever HIDES - View > Panels > Browse and the session's
        // "panels" line speak app.showRemote for it, exactly as before. The
        // others are "Browse N###BrowseN" and closing one destroys it (worker
        // joined first). Destruction is collected and done AFTER the loop:
        // the loop is iterating the vector it would mutate.
        {
            rbMain();                       // the primordial instance exists
            int destroyNum = 0;
            for (size_t bi = 0; bi < app.browsePanels.size(); bi++) {
                App::BrowseInstance& I = *app.browsePanels[bi];
                bool primordial = I.num == 1;
                bool& show = primordial ? app.showRemote : I.open;
                // an extra whose flag is already down (the window's X last
                // frame, or a scripted close) is destroyed here too - any
                // path that clears `open` closes the instance
                if (!show) { if (!primordial) destroyNum = I.num; continue; }
                // app.focusRemote = "bring the ACTIVE browse forward" (the
                // Temporal panel hands focus back through it); focusReq is an
                // instance asking for itself
                if (I.focusReq || (app.focusRemote && I.num == g_rbActiveNum)) {
                    ImGui::SetNextWindowFocus();
                    I.focusReq = false;
                    if (I.num == g_rbActiveNum) app.focusRemote = false;
                }
                // --browse-keys-selftest's "w<px>" action: float the panel at
                // an exact width so the toolbar's flow layout can be asserted
                // at the widths a human would drag it to. Off (0) otherwise.
                if (g_rbForceW > 0 && primordial) {
                    ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
                    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + 8, vp->WorkPos.y + 8),
                                            ImGuiCond_Always);
                    ImGui::SetNextWindowSize(ImVec2(g_rbForceW,
                                                    g_rbForceH > 0 ? g_rbForceH
                                                                   : vp->WorkSize.y * 0.8f),
                                             ImGuiCond_Always);
                }
                if (!primordial)
                    ImGui::SetNextWindowSize(ImVec2(420 * uiScale, 520 * uiScale),
                                             ImGuiCond_FirstUseEver);
                // The title names the machine (10.3). Recomputed here, every
                // frame, because connecting and disconnecting change it - and
                // only the part BEFORE ### changes, so ImGui's identity (and
                // with it the docking, the layout file and the session) is
                // exactly what it was when the title was a fixed string.
                I.wtitle = rbPanelTitle(I.num, I.b.connected ? I.b.host : std::string());
                // "+" asked for this one to land beside the panel it came from.
                // Once only: after the first frame the panel is wherever the
                // user dragged it, and the layout file owns that.
                if (I.dockInto) {
                    ImGui::SetNextWindowDockID((ImGuiID)I.dockInto, ImGuiCond_Always);
                    I.dockInto = 0;
                }
                bool vis = ImGui::Begin(I.wtitle.c_str(), &show);
                // ...and the third coordinate. A rectangle is not where a click
                // lands: what lands is whatever is DRAWN there. The panel this
                // test floats starts DOCKED (a virgin config has no layout.ini,
                // so the DockBuilder above puts Browse in the left node), and a
                // docked window lives inside ##root, which carries
                // NoBringToFrontOnFocus and therefore sits behind every
                // floating window - including ROIs and Analysis, which are
                // shown by default and open at ImGui's default 60,60. Undocking
                // it here does not reorder it, so the scripted double-click at
                // (208,414) was measured landing on Analysis
                // (HoveredWindow=Analysis) and the cursor never moved. With a
                // layout.ini the panel is floating from frame one, gets focused,
                // and comes forward - which is the whole of why selftest.
                // browse-dbl used to need another test's leftovers (#206).
                // So the run that pins the width pins the display order too.
                if (g_rbForceW > 0 && primordial)
                    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
                if (vis) drawPanelRemote(I);
                ImGui::End();
                if (!show && !primordial) destroyNum = I.num;
            }
            if (destroyNum) rbDestroyInstance(destroyNum);
        }
        if (app.showMessages) {
            ImGui::SetNextWindowSize(ImVec2(720 * uiScale, 300 * uiScale), ImGuiCond_FirstUseEver);
            if (ImGui::Begin("Messages", &app.showMessages)) drawMessagesPanel();
            ImGui::End();
        }
        if (panelBegin("Image View", nullptr, ImGuiWindowFlags_NoScrollbar |
                                              ImGuiWindowFlags_NoScrollWithMouse))
            drawCanvas(ImGui::GetContentRegionAvail());
        ImGui::End();
        if (app.showInspector) {
            if (panelBegin("Inspector", &app.showInspector)) drawInspector();
            ImGui::End();
        }
        if (app.showHistogram) {
            if (panelBegin("Histogram", &app.showHistogram)) drawPanelHistogram();
            ImGui::End();
        }
        if (app.showTemporal) {
            if (app.focusTemporal) {
                // Surface the tab so the browser-fired result is visible - but
                // give the keyboard straight back to the Browse panel (next
                // frame: its Begin ran earlier this one). Leaving focus here is
                // what killed the , / . preview scrub and the arrow keys right
                // after asking for server stats: the panel the user was
                // browsing in silently stopped being the panel that hears them.
                ImGui::SetNextWindowFocus();
                app.focusTemporal = false;
                app.focusRemote = true;
            }
            if (panelBegin("Temporal", &app.showTemporal)) drawPanelTemporal();
            ImGui::End();
        }
        if (app.showProjection) {
            if (panelBegin("Projection", &app.showProjection)) drawPanelProjection();
            ImGui::End();
        }
        if (app.showSeriesAnalysis) {
            ImGui::SetNextWindowSize(ImVec2(760 * uiScale, 520 * uiScale), ImGuiCond_FirstUseEver);
            // "###Linearity" keeps the window's ImGui IDENTITY while the title
            // says the layer (docs/analysis-layers.md §3.3 renamed the panel):
            // the Browse###Remote precedent, so saved docking survives via the
            // session loader's ini migration.
            if (panelBegin("Series Analysis###Linearity", &app.showSeriesAnalysis))
                drawPanelSeriesAnalysis();
            ImGui::End();
        }
        if (app.showSetAnalysis) {
            ImGui::SetNextWindowSize(ImVec2(760 * uiScale, 460 * uiScale), ImGuiCond_FirstUseEver);
            if (ImGui::Begin("Set Analysis", &app.showSetAnalysis)) drawPanelSetAnalysis();
            ImGui::End();
        }
        if (app.showRois) {   // min size: the table stays readable even if dragged small
            floatPlaceApply(g_placeRois);       // the first place after a layout reset
            ImGui::SetNextWindowSizeConstraints(ImVec2(460 * uiScale, 300 * uiScale),
                                                ImVec2(FLT_MAX, FLT_MAX));
            if (panelBegin("ROIs", &app.showRois)) drawPanelRois();
            ImGui::End();
        }
        if (app.showAnalysis) {
            floatPlaceApply(g_placeAnalysis);   // ...and the one under it
            ImGui::SetNextWindowSizeConstraints(ImVec2(420 * uiScale, 260 * uiScale),
                                                ImVec2(FLT_MAX, FLT_MAX));
            if (panelBegin("Analysis", &app.showAnalysis)) drawPanelAnalysis();
            ImGui::End();
        }

        // status bar
        {
            const std::string st = statusBarText();
            // Remote link indicator, VSCode-style: the leftmost thing on the
            // status bar, always present while a server is involved. A toast
            // expires; "am I connected?" must be answerable at any moment.
            // One segment per Browse INSTANCE that has anything to say (a
            // phase, a connection or a failure) - with one panel open this is
            // byte-for-byte the old bar.
            for (size_t sbi = 0; sbi < app.browsePanels.size(); sbi++) {
                App::BrowseInstance& SI = *app.browsePanels[sbi];
                ImGui::PushID((int)(9100 + SI.num));
                std::string phase;
                { std::lock_guard<std::mutex> lk(SI.mtx); phase = SI.phase; }
                const App::RemoteBrowse& B = SI.b;
                if (!phase.empty()) {
                    // The spinner and the phase text both live in cells of a
                    // FIXED width. The font is proportional, so "|" and "/" are
                    // not the same width: spinning re-laid out the row eight
                    // times a second and walked the cancel button out from
                    // under the cursor - a button that dodges the pointer while
                    // you aim at it. Same for the phase, which changes length
                    // as it goes ("connecting to..." -> "listing...").
                    const char* spin[4] = { "|", "/", "-", "\\" };
                    const int fi = (int)(ImGui::GetTime() * 8) & 3;
                    float sw = 0;
                    for (const char* g : spin) sw = std::max(sw, ImGui::CalcTextSize(g).x);
                    const float pad = ImGui::GetStyle().ItemSpacing.x;
                    const float phaseW = ImGui::CalcTextSize("installing the viewer peer").x;
                    ImVec2 at = ImGui::GetCursorScreenPos();
                    ImDrawList* sdl = ImGui::GetWindowDrawList();
                    const ImU32 amber = ImGui::GetColorU32(ImVec4(1.0f, 0.82f, 0.4f, 1));
                    // centred in its cell, so it turns on the spot
                    float gw = ImGui::CalcTextSize(spin[fi]).x;
                    sdl->AddText(ImVec2(at.x + (sw - gw) * 0.5f, at.y), amber, spin[fi]);
                    sdl->PushClipRect(ImVec2(at.x + sw + pad, at.y),
                                      ImVec2(at.x + sw + pad + phaseW,
                                             at.y + ImGui::GetTextLineHeight()), true);
                    sdl->AddText(ImVec2(at.x + sw + pad, at.y), amber, phase.c_str());
                    sdl->PopClipRect();
                    ImGui::Dummy(ImVec2(sw + pad + phaseW, ImGui::GetTextLineHeight()));
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", phase.c_str());
                    ImGui::SameLine();
                    if (ImGui::SmallButton("cancel##rb")) {
                        // the in-flight ssh still finishes - but its result is
                        // now stale on arrival instead of destructive
                        SI.b.scanGen++;
                        SI.search.gen++;
                        SI.search.running = false;
                        std::lock_guard<std::mutex> lk(SI.mtx);
                        SI.queue.clear();
                        // The click must land NOW. The worker is still inside
                        // its blocking call and cannot notice the bump until
                        // the server answers, so the spinner kept saying
                        // "scanning..." long after the cancel - which read as
                        // the button doing nothing. "cancelling" is the honest
                        // phase: the remote side IS still working, only its
                        // answer is already condemned.
                        if (!SI.phase.empty())
                            SI.phase = "cancelling (the server is still finishing)...";
                    }
                    ImGui::SameLine();
                    ImGui::TextDisabled("|");
                    ImGui::SameLine();
                } else if (B.connected) {
                    ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.55f, 1), "%s  %s",
                                       peerTag(B.host), peerLabel(B.host).c_str());
                    if (ImGui::IsItemHovered()) {
                        // published counters plus this thread's own session: no
                        // draw-path code touches the worker's Session
                        uint64_t rx = B.rxBytes + app.uiSession.bytesReceived();
                        ImGui::SetTooltip(B.host.empty()
                            ? "browsing this machine  -  %s\nthe peer runs here, over a pipe: "
                              "nothing is connected and nothing is on the network\n"
                              "peer protocol v%d, %.1f MB read\nclick to close the browse"
                            : "connected  -  %s\npeer protocol v%d, %.1f MB received\n"
                              "click to disconnect",
                                          B.dir.c_str(), B.peerVersion, rx / 1048576.0);
                    }
                    if (ImGui::IsItemClicked()) {
                        app.uiSession.stop();     // ours to stop
                        App::RbJob j;             // the worker's is the worker's
                        j.kind = App::RbDisconnect;
                        rbEnqueue(SI, std::move(j));
                        SI.b = App::RemoteBrowse{};
                    }
                    ImGui::SameLine();
                    ImGui::TextDisabled("|");
                    ImGui::SameLine();
                } else if (!B.err.empty()) {
                    // The reason is the useful part: a tooltip hides it behind a
                    // hover nobody thinks to try. Show the first line inline and
                    // keep the full text one click away.
                    std::string first = B.err.substr(0, B.err.find('\n'));
                    if (first.size() > 90) first = first.substr(0, 87) + "...";
                    ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "%s  %s",
                                       peerTag(B.host), first.c_str());
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n\n(click for details)", B.err.c_str());
                    if (ImGui::IsItemClicked()) app.showRemoteError = true;
                    ImGui::SameLine();
                    ImGui::TextDisabled("|");
                    ImGui::SameLine();
                }
                ImGui::PopID();
            }
            ImGui::TextUnformatted(st.c_str());
            // Decoded video (#335): the values the bar just quoted are not DN,
            // and the bar says so where they are, in the house amber.
            if (const std::string vm = statusBarVideoMark(); !vm.empty()) {
                ImGui::SameLine();
                ImGui::TextColored(AB_AMBER, "%s", vm.c_str());
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", docProvenance(cur()).c_str());
            }
            // compare is a persistent state: a toast that expires is not enough
            if (app.compareMode != App::CmpOff) {
                ImageDoc* b = cmpB();
                ImGui::SameLine();
                // amber for the states that need attention (no B, or paused on
                // it), the compare blue for a live pair - one text source, so
                // the selftest reads the exact sentence the bar shows
                ImGui::TextColored(b ? ImVec4(0.55f, 0.78f, 1.0f, 1)
                                     : ImVec4(0.95f, 0.72f, 0.35f, 1),
                                   "   |  %s", abStatusChipText().c_str());
                // swapping A and B is a thing you reach for constantly, so it needs
                // a visible control and not only a keyboard shortcut
                if (b) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("swap A/B")) swapCompare();
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Put %s on the A side and %s on the B side"
                                          "   (Shift+\\)",
                                          b->name.c_str(), cur() ? cur()->name.c_str() : "");
                    // how the STATISTICS panels show the same pair, next to the
                    // divider setting they belong with (also in View > Compare A/B)
                    static const char* ABL[3] = { "stats: auto", "stats: overlay",
                                                  "stats: side by side" };
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(ImGui::CalcTextSize(ABL[2]).x +
                                            ImGui::GetFrameHeight() * 1.4f);
                    int alv = std::clamp(app.abStatsLayout, 0, 2);
                    if (ImGui::BeginCombo("##abstatslayout", ABL[alv])) {
                        for (int i = 0; i < 3; i++)
                            if (ImGui::Selectable(ABL[i], alv == i)) app.abStatsLayout = i;
                        ImGui::EndCombo();
                    }
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Histogram / Projection layout for this comparison.\n"
                                          "Auto follows the image: split -> side by side,\n"
                                          "wipe / blink / difference -> overlay.\n"
                                          "Temporal has its own (overlay by default): on the\n"
                                          "Temporal panel's heading, or View > Compare A/B.");
                }
            }
            if (app.showFps) {
                // Frame time alone cannot tell you why the UI feels slow: this app
                // is event-driven, so the interesting number is how long an input
                // waited for its frame. Both are shown, plus the redraw mode,
                // because "low bandwidth" is the one setting that makes typing
                // feel like a teletype.
                ImGui::SameLine();
                ImGui::TextDisabled("   %.1f ms/frame (draw %.1f + present %.1f)   input %.1f ms (max %.0f)%s",
                                    1000.0f / ImGui::GetIO().Framerate, app.cpuMs, app.swapMs,
                                    app.inputLagMs, app.inputLagMaxMs,
                                    app.lowBandwidth ? "   [low bandwidth]" : "");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("draw = building and rendering the frame here.\n"
                                      "present = handing it to the display (SwapBuffers):\n"
                                      "  large = the display path, not this app - a remote\n"
                                      "  X11 link ships the whole window every frame.\n"
                                      "input = event -> the frame answering it.\n"
                                      "Click to reset the maximum.");
                if (ImGui::IsItemClicked()) app.inputLagMaxMs = 0;
            }
            // A toast fades; the place to go read it afterwards has to be visible,
            // or "what did that error say?" has no answer.
            if (!app.msgLog.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("   |");
                ImGui::SameLine();
                if (app.msgUnreadErr) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.5f, 0.4f, 1));
                if (ImGui::SmallButton(app.msgUnreadErr ? "messages (!)" : "messages")) {
                    app.showMessages = true;
                    app.msgUnreadErr = false;
                }
                if (app.msgUnreadErr) ImGui::PopStyleColor();
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s\n\n(everything the app has said, copyable)",
                                      app.msgLog.back().text.c_str());
            }
            // Title bar and taskbar icon both carry "this window is looking at
            // another machine": the title for the window list and the tooltip,
            // the icon (green frame instead of blue) for the button itself.
            // With an integrated frame there is no system title bar to read the
            // title off - it is drawn in the menu bar instead - but it is still
            // what the taskbar button and the window list show.
            // ...and "another machine" is the same test the title uses: a local
            // browse is not a connection, so it gets no green frame either.
            const bool remoteNow = !viewingHost().empty();
            static std::string lastTitle;
            std::string title = windowTitleText();
            if (title != lastTitle) { glfwSetWindowTitle(win, title.c_str()); lastTitle = title; }
            static int lastIconVariant = -1;
            if ((int)remoteNow != lastIconVariant) {
                applyWindowIcon(win, remoteNow);
                lastIconVariant = (int)remoteNow;
            }
        }

        drawRawModal();
        drawSequenceModal();
        drawSeriesModal();
        drawDeriveModal();
        drawVideoExportModal();       // fps and format, before the save dialog (#253)
        drawFolderScanModal();        // ...and the count while that scan walks
        drawFolderPickModal();
        drawNpzPickModal();
        drawReaderPanel();
        drawReaderList();
        drawRawRecipePanel();
        drawPreferencesPanel();
        drawRemoteOpenModal();
        drawRemoteErrorWindow();
        drawHelpAbout();

        // toast
        if (!app.toast.empty() && ImGui::GetTime() < app.toastUntil) {
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            ImVec2 ts = ImGui::CalcTextSize(app.toast.c_str());
            ImVec2 p(vp->WorkPos.x + std::max((vp->WorkSize.x - ts.x) * 0.5f, 12.0f * uiScale),
                     vp->WorkPos.y + vp->WorkSize.y - 60 * uiScale);
            fg->AddRectFilled(ImVec2(p.x - 12 * uiScale, p.y - 6 * uiScale),
                              ImVec2(p.x + ts.x + 12 * uiScale, p.y + ts.y + 6 * uiScale),
                              app.toastErr ? IM_COL32(90, 30, 30, 235) : IM_COL32(35, 42, 48, 235), 6);
            fg->AddText(p, IM_COL32(230, 235, 240, 255), app.toast.c_str());
        }

        ImGui::End();
        // Escape closes a menu or a context popup. ImGui does that itself only
        // with keyboard NAV enabled, and this app cannot enable it - the Browse
        // panel owns the arrow keys, and nav would take them - so a menu opened
        // by accident stayed open until it was clicked away. That is not just
        // untidy: an open menu OWNS the keyboard, and every accelerator typed
        // underneath it went nowhere (a Ctrl+W with the File menu up closed
        // nothing at all). Runs here, after every popup this frame has been
        // submitted, so the stack it reads is complete.
        //   - modals are left alone: theirs is a decision, and their own
        //     Cancel / Escape already owns the key.
        //   - an ACTIVE item gets the key first, so Escape in the "New batch"
        //     field inside Move to batch reverts the text instead of throwing
        //     the whole menu away.
        {
            bool escNow = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
            bool anyPopup = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId |
                                                        ImGuiPopupFlags_AnyPopupLevel);
            if (escNow && !ImGui::IsAnyItemActive() && anyPopup) {
                ImGui::ClosePopupsExceptModals();
                escProbeNote("popup");                  // step 1
            } else if (escNow && io.WantTextInput) {
                // Step 2, and it is ImGui that performs it: an active text item
                // reverts its own edit. Both steps below are gated on this same
                // flag, so nothing else has run - which is exactly the claim
                // that had nowhere to be written down (E7).
                escProbeNote("textedit");
            } else if (escNow && g_escProbeFrame != ImGui::GetFrameCount()) {
                // The press reached no layer at all (a modifier held, say). It
                // still gets an entry: a chain that silently drops presses
                // cannot be read as a chain.
                escProbeNote("unclaimed");
            }
        }
        // The frame boundary for "which document is current" (板 275 R3, and
        // applyPendingSelect's own note): a gesture that steps frames files its
        // request, and it lands HERE - once, after every panel has spoken and
        // before anything is rendered - so every surface in the frame above
        // described the SAME document.
        applyPendingSelect();
        // after every panel has had its say about the mouse: drag, resize and
        // the cursor shape along the window edges
        window_frame::endFrame();
        ImGui::Render();
        int dw, dh;
        glfwGetFramebufferSize(win, &dw, &dh);
        glViewport(0, 0, dw, dh);
        ImVec4 cc = ui_theme::clearColor(app.themeVariant);
        glClearColor(cc.x, cc.y, cc.z, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        // THE one moment the composed frame exists and can be read: the canvas,
        // its overlays, every panel and the toast are drawn, and the swap below
        // gives the buffer away. "Copy view (as displayed)" is filed as a request
        // from inside a frame precisely because it cannot be answered from inside
        // one (core/app/export.inc). Before the swap, not after: on a
        // double-buffered context the buffer we just drew into is the BACK one,
        // and after the swap glReadPixels reads whatever the driver handed back -
        // undefined by the spec, and in practice the frame before last.
        pumpCopyViewRequest();
        // Split the frame: our drawing versus getting it onto the screen. Over a
        // remote display the second number is the whole story (a full window per
        // frame across the link), and no amount of work on our side moves it.
        double swapT0 = nowSec();
        glfwSwapBuffers(win);
        app.swapMs = (float)((nowSec() - swapT0) * 1000.0);
        app.cpuMs = (float)((swapT0 - frameBodyT0) * 1000.0);
        if (g_lastInputAt != 0) {      // this frame answered an input: how late was it?
            float ms = (float)((nowSec() - g_lastInputAt) * 1000.0);
            app.inputLagMs = ms;
            app.inputLagMaxMs = std::max(app.inputLagMaxMs, ms);
            g_lastInputAt = 0;
        }
    };

    // Browse is open when the app comes up, standing where it stood last time
    // (2026-08-03, user). Until now the ONLY way to get a Browse panel was
    // File > Browse Folder (Local)..., which opens the OS folder dialog first -
    // so reaching the tool that replaces the OS dialog required going through
    // it. The place comes from rbRecents, which prefs.txt already carries: the
    // session's rbplace cannot serve here, because the autosave is offered by
    // a menu item and never restored on its own at startup.
    //
    // Not for scripted runs: --bench and the keys selftests drive their own
    // panels, and starting a local peer under them would change what they
    // measure. A CLI path was an explicit request to look at THAT, so the
    // panel stays where it is rather than jumping somewhere else.
    if (!benchFrames && g_browseKeys.empty() && !g_secondary && app.showRemote) {
        App::BrowseInstance& I = rbMain();
        if (!I.b.connected && I.b.host.empty() && I.b.dir == "~") {
            std::string place = app.rbRecents.empty() ? std::string() : app.rbRecents.front();
            if (place.empty()) {
#if defined(_WIN32)
                const char* h = getenv("USERPROFILE");
#else
                const char* h = getenv("HOME");
#endif
                if (h && *h) {
                    std::string hp = h;
                    std::replace(hp.begin(), hp.end(), '\\', '/');
                    place = "local://" + hp;
                }
            }
            if (!place.empty()) goToPlace(I, place);
        }
    }

    while (!glfwWindowShouldClose(win)) {
        double frameT0 = nowSec();
        // 板306 D: a name this atlas cannot draw gets one line in Messages.
        // Here rather than at any of the places that push onto app.images,
        // because a notice added to one of those doors is a notice none of the
        // others give. (How many doors there are is not written down any more:
        // the number here was six and grep says nine - review round 6.)
        //
        // AT THE TOP OF THE LOOP, above the two `continue`s that skip an idle
        // frame (review P1-B). Below them it was not merely late - on an idle
        // frame it was never reached at all, which is half of why the line for
        // the batch just opened never appeared. It returns immediately on every
        // frame where nothing was opened and nothing is pending, so the cost of
        // being here is a counter comparison.
        undrawableReportNewDocs();
        // work that must keep animating even without input
        // rbBusy / mPending: a connect, a peer install or a server measurement is
        // in flight. Without these the idle path draws NOTHING while they run -
        // the window stops repainting and Windows paints it white and calls it
        // "not responding", which is exactly what a spinner is supposed to deny.
        bool busy = app.seqRunning || !app.seqQueue.empty() || app.rfPending > 0 ||
                    rbAnyBusy() || app.mPending > 0 ||
                    app.rdJob != nullptr ||          // a reader is running
                    !app.rdQueue.empty() ||          // ...or is the next one waiting
                    app.openJob != nullptr ||        // a file is being read (#232 s2)
                    !app.openQueue.empty() ||
                    app.reloadJob != nullptr ||      // ...or RE-read (2026-09-28)
                    !app.reloadQueue.empty() ||
                    projFrameBusy(app.uiFrame) ||    // Projection frame stats (#283)
                    app.anyFileDialog() ||
                    (!app.toast.empty() && ImGui::GetTime() < app.toastUntil) ||
                    // the A/B step throttle is a DEADLINE, not an event: without
                    // a frame after it expires, B's statistics stay stale until
                    // the user happens to move the mouse (the input wake tail is
                    // 0.25 s, the throttle 0.30, and low-bandwidth has no tail).
                    // ...and ONE frame past it, which abStepRefreshOwed adds:
                    // the last frame before the deadline still sees the
                    // throttle on, and none was owed after it (#321 §6)
                    abStepRefreshOwed(frameT0) ||
                    // auto blink alternates on a timer, so it needs frames with
                    // no input at all - same case as a background load
                    (app.compareMode == App::CmpFlip && app.flipAuto) ||
                    // a playing stack (#334): frames on a clock, no input
                    playing();
        // --bench on a FOLDER: accept the picker the way the Load button does,
        // and do not start counting until the loaders are idle. Without the
        // first, a folder given to --bench never loads at all; without the
        // second, the numbers are the decode, not the frame.
        static bool benchWarm = false;
        if (!g_browseKeys.empty()) { glfwPollEvents(); app.wakeFrames = 1; busy = true; }
        if (benchFrames) {
            glfwPollEvents(); app.wakeFrames = 1; busy = true;
            if (app.folderPickOpen && !app.folderPickRemote) pickerAccept();
            benchWarm = (app.seqRunning || !app.seqQueue.empty() || seqReadyPending() ||
                         app.folderPickOpen || app.rfPending > 0 ||
                         app.pendingCompare >= 0) &&
                        nowSec() < 600.0;
            // ...and only once the folder HAS loaded can the slots be armed: at
            // setup time app.images is still empty for a folder argument
            if (benchTiles && !benchWarm && app.cmpExtra.empty() && app.images.size() >= 4) {
                selectImage(0);
                setCompareB(app.images[1].get());
                addCompareSlot(app.images[2].get());
                addCompareSlot(app.images[3].get());
                app.compareMode = App::CmpSplit;
                fprintf(stderr, "benchtiles: armed %d extra slot(s), %d image(s), engaged=%d\n",
                        (int)app.cmpExtra.size(), (int)app.images.size(),
                        tileEngaged() ? 1 : 0);
            }
        }
        bool inputActive = app.wakeFrames > 0 || frameT0 < g_wakeUntil;
        // A playing stack draws on its own clock, so it keeps the loop awake
        // without any input (#334) - and paces it, below.
        bool active = inputActive || playing();
        if (active || busy) {
            // Frame pacing lives here, not in the swap: the driver may ignore
            // vsync entirely (measured ~4000 fps with SwapInterval(1)), and this
            // wait returns the instant an event arrives, so it costs no latency.
            // (~100 fps in practice: the OS wait rounds up to its timer tick.)
            double budget = app.lowBandwidth ? 1.0 / 30.0 : 1.0 / 120.0;
            // A playing stack wakes the loop when its next frame is DUE (#334):
            // not a budget later (0.08 s would cap it at 12 fps), and with no
            // input not a budget sooner either - nothing on screen changes
            // between its frames. Waiting for a frame to arrive has no due
            // time; the fetch that lands it wakes the loop itself.
            const double due = playNextDue();
            if (!inputActive)                  // background progress only
                budget = due >= 0 ? std::max(due - lastFrameEnd, 0.0) : 0.08;
            double left = budget - (frameT0 - lastFrameEnd);
            if (due >= 0) left = std::min(left, due - frameT0);
            // Never sleep on a backlog: ImGui hands out one trickled event per
            // frame, so pacing would show a 100-event fling one notch at a time.
            if (!ImGui::GetCurrentContext()->InputEventsQueue.empty()) left = 0;
            if (benchFrames || left <= 0.0005) {
                glfwPollEvents();
            } else if (app.lowBandwidth && !ImGui::GetIO().WantTextInput) {
                // Remote: the budget is a real cap, so keep waiting out the rest
                // of it even when events arrive - bandwidth beats latency here,
                // and it costs latency: ~32 ms on a streamed drag against 0.4 ms
                // in the default mode. The OS wait rounds up to its timer quantum
                // (15.6 ms on Windows), so the rate lands near 20-25 fps.
                //
                // TYPING IS EXEMPT. The bandwidth argument is about redraw floods
                // from mouse drags, not about 20 characters a second - and with
                // the cap applied, typing measured 32 ms per character (49 ms
                // p90) against 1.7 ms without it. That is the difference between
                // a text field and a teletype.
                do { glfwWaitEventsTimeout(left);
                     left = budget - (nowSec() - lastFrameEnd);
                } while (left > 0.0005);
            } else {
                glfwWaitEventsTimeout(left);   // returns at once on input
            }
            if (app.wakeFrames > 0) app.wakeFrames--;
        } else {
            // Idle: block until something happens. The caret does not blink
            // (ConfigInputTextCursorBlink=false), so text fields need no heartbeat.
            // The wait also returns on messages GLFW handles without calling any
            // callback; drawing a frame for those (let alone arming the 250 ms
            // wake tail) is what turned a 1 fps idle into a 40 fps one.
            uint64_t before = g_inputSeq;
            // While a text field owns the keyboard, a wake-up with no callback is
            // not proof that nothing happened: GLFW 3.4 has no IME support, so an
            // entire Japanese composition arrives as WM_IME_* and VK_PROCESSKEY
            // messages that it swallows without calling anything (win32_window.c
            // returns early on VK_PROCESSKEY). Skipping the frame there means the
            // window does not repaint for as long as the user is composing.
            bool typing = ImGui::GetIO().WantTextInput;
            // A worker that starts between the busy check above and this wait
            // must not leave the window unpainted: re-check before skipping.
            glfwWaitEventsTimeout(rbAnyBusy() || app.mPending > 0 ? 0.05 : 1.0);
            bool working = rbAnyBusy() || app.mPending > 0 || app.rfPending > 0 || app.seqRunning;
            // Results a worker has FINISHED but no frame has integrated yet, and
            // modals waiting for a frame to open them. Without these the remote
            // scan's picker never appeared: the worker went idle (working=false),
            // no input arrived, every frame was skipped - and the pumps live
            // inside the frame, so the result that would have opened the dialog
            // sat in rbDone until the user happened to move the mouse. Twice.
            if (!working) {
                working |= rbAnyDonePending();
                { std::lock_guard<std::mutex> lk(app.rfMtx); working |= !app.rfDone.empty(); }
                { std::lock_guard<std::mutex> lk(app.mMtx);  working |= !app.mDone.empty(); }
                working |= seqReadyPending();
                working |= app.folderPickOpen || app.seqAskImage >= 0 || app.remoteDlgOpen;
                // A local folder scan is a worker with a dialog over it: the
                // count has to keep climbing and the answer arrives in a pump,
                // which lives inside the frame. Without this the scan runs but
                // the window that is supposed to be showing it goes to sleep -
                // the shape the remote scan's row two lines up already names.
                working |= app.folderScan.running.load();
                { std::lock_guard<std::mutex> lk(app.folderScan.mtx);
                  working |= app.folderScan.done; }
                working |= app.anyFileDialog();   // pollFileDialog lives in the frame
                // ...and the same argument for the stack-to-video job (#253):
                // it renders ONE frame per UI frame, on this thread, so at 0
                // fps the frames it is waiting for simply never happen and the
                // export stalls at "1 / 300" until the mouse moves. The modal
                // in front of it needs a frame to open on, for drawSequenceModal's
                // reason two rows up.
                working |= app.videoExport.active || app.videoAskOpen;
                working |= app.rdJob != nullptr;  // and so does pollReader
                // ...including the queue behind it: pollReader takes the next
                // one, so a frame that is never drawn is a drop of five files
                // that opens one and stops.
                working |= !app.rdQueue.empty();
                working |= app.seriesEdit.open;   // the create/edit modal wants a frame
                working |= !app.rbOpenQueue.empty() || !app.seqQueue.empty();
                working |= !app.seqRestore.empty();
                // ...and the session lines still waiting for a remote frame to
                // land or a stack to finish streaming (App::RestoreWait)
                working |= !app.restoreWait.empty();
                // a session's series wait for their stacks, then need one frame
                working |= !app.seriesRestore.empty() || !app.seqLevelLegacy.empty();
                working |= !app.seriesPending.empty();   // ...and so do the picker's
                working |= abStepRefreshOwed(nowSec());      // B refresh pending
                // a tree node whose LIST is still out: its "(listing...)" row
                // has to become children without waiting for the mouse to move
                working |= rbAnyTreePending();
                // A window that was just resized owes prefs.txt a write, and it
                // sits perfectly still until the user does something else. The
                // write lives in the frame body, so the frame has to happen.
                working |= g_geomWriteDue;
                // ...and the same argument for a Watch finding (watch-design
                // §3). The worker polls on its OWN timer and never wakes the UI
                // to do it - that is what keeps the 0 fps idle - so the only
                // thing this line lets through is a fact that is already true
                // and is waiting for pumpWatch to put it on screen.
                working |= watchFindingsPending();
                // ...and §9's half of the same argument. An automatic reload is
                // armed by a finding that is ALREADY on screen and runs on the
                // next frame, so at 0 fps that next frame has to happen. Asked
                // as "is a reload DUE" and never as "is one armed": a stack
                // waiting on a measurement answers false, so a long measurement
                // cannot turn the idle into a spin (§11.6's lesson), and with
                // Auto-reload off - the default - this is false always.
                working |= watchAutoDue();
                // ...and §2's second row, which is the ONE place this feature
                // costs the idle loop anything. A Browse panel that is on screen
                // re-lists its folder every few seconds, and the enqueue is a UI
                // thread act (the queue, and RbJob::exe, are the UI thread's), so
                // the frame that issues it has to happen. It is asked as "is a
                // round DUE", never as "is a Browse panel open": no panel drawn,
                // or none connected, and this is false and the idle stays at 0
                // fps exactly as it was. See watch-design §14.2 for the measured
                // cost of the case where it is true.
                working |= rbAnyPollDue(nowSec());
            }
            // (--crash-test counts frames, so it must not be skipped)
            if (g_inputSeq == before && !typing && !working && !crashAfter) continue;
            app.wakeFrames = std::max(app.wakeFrames, 1);   // not wakeUi: no tail
        }
        lastFrameEnd = nowSec();
        if (crashAfter && --crashAfter == 0) raise(SIGSEGV);   // --crash-test
        if (!app.pendingLayout.empty()) {   // between frames: safe point to re-dock
            ImGui::LoadIniSettingsFromMemory(app.pendingLayout.c_str(), app.pendingLayout.size());
            app.pendingLayout.clear();
        }
        if (glfwGetWindowAttrib(win, GLFW_ICONIFIED)) {   // minimised: draw nothing
            app.watchPaused = true;    // ...and poll nothing (watch-design §2)
            glfwWaitEvents();
            continue;
        }
        // ...and back on, unless a scripted run asked for no watcher at all.
        // A plain `= false` here is what made the first attempt at this fail:
        // the suppression was set once at startup and the frame loop cleared it
        // on the very first frame, so the poll went out anyway and CI kept
        // failing on `chkproto` with the fix apparently in place.
        app.watchPaused = g_watchSuppressed;
        // The tick "is this panel on screen" is measured in (watch-design §14.1).
        // Incremented here, once, before anything asks: the pumps below run
        // BEFORE this frame's draw, so an instance drawn in the frame that just
        // finished carries uiFrame - 1 when rbPollDue is asked about it.
        app.uiFrame++;
        pumpOpenJob();                // land a single-file open the worker finished
        pumpReloadJob();              // ...and ONE frame a reload worker re-read
        pumpSequenceAndQueue();       // integrate decoded frames, chain queued stacks
        pumpRemoteFetch();            // swap in full-resolution remote frames
        pumpRestoreWaits();           // session lines waiting for a remote arrival
        pumpMeasure();                // integrate server-side measurement results
        pumpRemoteBrowse();           // connect/list results from the browse worker
        pumpBrowseWatch(nowSec());    // ...and re-list a DRAWN panel's own dir (§2)
        // ...and not while a RAW dialog is standing. A remote Open that needs a
        // geometry raises the same modal the LOCAL folder queue raises, so
        // starting one here would put a second question over the first and
        // leave whichever Open lost the slot waiting for an answer that can
        // never come (review #5/#15). The remote park has its own half of this
        // inside pumpRemoteOpenQueue (App::remoteRawStack); this is the half
        // that cannot live in core/browse/nav.cpp, which does not see rawDlg.
        if (!rawDlg.open)
            pumpRemoteOpenQueue();    // folder-scan stacks, opened one at a time
        pumpFolderScan();             // ...and the LOCAL walk, when it has finished
        pumpWatch();                  // source files that moved on disk (項目20)
        pumpVideoExport();            // ONE frame of the stack-to-video job (#253)
        pumpVideoStacks();            // the video frames on screen hold pixels (#335)
        // --compare, deferred until the files (and their background-loaded frames)
        // are actually here. B is the first doc from a DIFFERENT source file, so a
        // stack on the command line does not end up compared against itself.
        applyPendingView();           // --zoom / --center, once the file is here
        if (app.pendingCompare >= 0 && !app.seqRunning) {
            if (app.pendingCompare == App::CmpOff || app.images.size() < 2) {
                if (app.images.size() < 2 && app.pendingCompare != App::CmpOff)
                    fprintf(stderr, "--compare needs two images\n");
            } else {
                selectImage(0);
                const ImageDoc* a0 = app.images[0].get();
                for (const auto& d : app.images) {
                    // A different STACK when A is in one. "A different source
                    // file" was the old rule and it picks frame_001.npy of A's
                    // OWN stack for a folder-of-frames capture - which is the
                    // self-comparison this loop exists to avoid, and it also
                    // pins compareFollowFrame (it only steps B across stacks).
                    bool other = a0->seqId != 0
                               ? d->seqId != a0->seqId
                               : (d->src->path != a0->src->path ||
                                  d->src->member != a0->src->member);
                    if (other) { setCompareB(d.get()); break; }
                }
                if (!resolveB()) setCompareB(app.images[1].get());   // same file twice
                app.compareMode = app.pendingCompare;
            }
            app.pendingCompare = -1;
        }
        {   // Preferences are tiny: write them the moment they change, so a crash
            // or a kill never costs the user their setup.
            //
            // This used to be a hand-written hash of ELEVEN App fields, which is
            // the shape settings.inc's own comments call out as the one that rots:
            // twenty-nine keys are readable, so changing the memory budget or the
            // remote policy from the File menu marked nothing dirty and was lost
            // on the way out, and no key outside Preferences and gamma/grid ever
            // warned that the change springs back at the next start. The walk is
            // over SETTING_KEYS now (settingsPollGuiChanges), so a key added to
            // that table is watched, warned about and recorded on the day it is
            // added - and there is no second list to forget.
            //
            // NOT in a scripted run, and that gate is new with the walk. The old
            // hash watched eleven fields and none of them was one a selftest
            // drives, so a mid-run save could not happen; the browse view keys ARE
            // driven (browse-keys pins flat/tree/natural, and now folderClick, so
            // its scripted row indices mean what the script says), and saving
            // those would rewrite the developer's prefs.txt from a test - into
            // VIEWER_TEST_HOME, which every later test then reads. The exit path
            // has refused to save for scripted runs since it was written; this is
            // the same refusal, at the same file, one cadence earlier.
            if (!g_scriptedRun && settingsPollGuiChanges() > 0) savePrefs();
        }
        {   // The window's own geometry, on the same cadence but not in the hash
            // above: a checkbox changes once and is worth a write, whereas a
            // window changes on every frame of a drag and rewriting prefs.txt
            // sixty times a second to record a resize in progress is not saving
            // a preference, it is following a mouse. So the sample is taken
            // every frame and the WRITE is rate-limited to one every two
            // seconds, which bounds what a kill can cost to the last two
            // seconds of dragging. The exit path takes whatever the last change
            // left dirty, so a clean quit always records the final rectangle.
            //
            // Scripted runs and secondary windows never get here at all - the
            // first must not inherit or leave a geometry, the second must not
            // write prefs.txt at all (savePrefs says why).
            static uint64_t lastGeom = 0;
            static double lastGeomWrite = -1e9;
            static bool geomPrimed = false;
            if (win && !g_secondary && !scriptedRun &&
                !glfwGetWindowAttrib(win, GLFW_ICONIFIED)) {
                sampleWindowGeometry(win);
                uint64_t g = (uint64_t)(uint32_t)app.winX * 2654435761ull +
                             (uint64_t)(uint32_t)app.winY * 40503ull +
                             (uint64_t)(uint32_t)app.winW * 2246822519ull +
                             (uint64_t)(uint32_t)app.winH * 3266489917ull +
                             (app.winMax ? 1u : 0u);
                double nowG = nowSec();
                // The first sample is what the restore produced, not a change
                // the user made, so priming it keeps a launch-and-quit from
                // rewriting prefs.txt for nothing. It does NOT make a refused
                // position sticky: once the window settles anywhere the
                // fallback becomes the new saved position, and the geometry
                // from the screen that went away is gone. That is the choice
                // between two imperfect things - the alternative is freezing
                // the position for the whole run, which would also throw away
                // a move the user made deliberately on that same run. This one
                // always converges on where they last put it.
                if (!geomPrimed) { geomPrimed = true; lastGeom = g; lastGeomWrite = nowG; }
                else if (g != lastGeom) { lastGeom = g; g_geomWriteDue = true; app.prefsDirty = true; }
                if (g_geomWriteDue && nowG - lastGeomWrite > 2.0) {
                    g_geomWriteDue = false;
                    lastGeomWrite = nowG;
                    savePrefs();
                }
            }
        }
        {   // Autosave on change, debounced. A hard kill cannot run any handler,
            // so the safety net has to be written while things still work.
            static uint64_t lastState = 0;
            static double dirtySince = -1, lastAutosave = 0;
            uint64_t state = app.imagesRev * 1000003ull + app.annRev * 31ull +
                             (uint64_t)(app.current + 1) + (app.linkRange ? 7ull : 0) +
                             (uint64_t)(app.view.zoom * 1000) + (uint64_t)app.view.center.x +
                             (uint64_t)app.view.center.y +
                             (uint64_t)displayGammaBits(app.dispGamma) * 65537ull +
                             (uint64_t)(app.abStatsLayout * 8192 + (app.histPlane + 1) * 65536) +
                             (uint64_t)(app.showGrid + app.histLog * 2 + app.anaSel * 4 +
                                        app.projMode * 64 + app.projYMode * 256 +
                                        app.roiChannel * 1024 + app.selectedAnn * 4096) +
                             (uint64_t)(app.showFiles + app.showInspector * 2 + app.showRois * 4 +
                                        app.showAnalysis * 8 + app.showHistogram * 16 +
                                        app.showTemporal * 32 + app.showProjection * 64) * 131ull;
            double nowA = nowSec();
            static double lastSnap = -1;
            if (state != lastState) { lastState = state; dirtySince = nowA; }
            // Re-render the crash copy far more often than the autosave debounce
            // (a crash 100 ms after a change should lose nothing) but not every
            // frame: dragging a ROI bumps annRev continuously.
            if (dirtySince >= 0 && nowA - lastSnap > 0.4) {
                lastSnap = nowA;
                refreshCrashSnapshot();
            }
            bool due = dirtySince >= 0 && nowA - dirtySince > 3.0 && nowA - lastAutosave > 5.0;
            if (!benchFrames && g_browseKeys.empty() && due && !app.images.empty()) {
                dirtySince = -1;
                lastAutosave = nowA;
                autosaveSession();
            }
        }
        // through the guard, never g_drawFrame() directly: the frame body pumps
        // Win32 messages while a file dialog is open (pfd's ready() calls
        // PeekMessage/DispatchMessage), which delivers WM_PAINT/WM_SIZE to our
        // own callbacks and would start a second ImGui frame inside this one.
        // IM_ASSERT is compiled out in release, so that corrupts silently.
        // --bench-step: one frame step per benched frame, bouncing off the ends
        // so every step is a real cache miss and never a no-op clamp at the last
        // frame. Stepped BEFORE the draw, so the frame we time is the one that
        // has to recompute (and, with compare on, recompute B as well).
        if (benchStep && !benchWarm && cur() && cur()->seqId != 0) {
            static int benchDir = 1;
            std::vector<int> bf = framesOfSeq(cur()->seqId);
            int bpos = 0;
            for (int i = 0; i < (int)bf.size(); i++) if (bf[i] == app.current) bpos = i;
            if (bpos >= (int)bf.size() - 1) benchDir = -1;
            else if (bpos <= 0) benchDir = 1;
            gotoFrame(benchDir);
        }
        // --browse-keys-selftest: one scripted UI action per 8 frames, replayed
        // into the REAL input queue so the panel cannot tell it from a human.
        if (!g_browseKeys.empty()) {
            static double reproT0 = nowSec();
            static int reproIdle = 0;
            static bool reproReady = false;
            static double reproActT0 = 0;      // the ACTION phase's own clock
            // A wall clock on the action phase, the same shape as the listing
            // phase's 60 s above. It had none: waitdir/waitimg bound each WAIT
            // at 60 s, and nothing bounds the run. Measured on this build, a
            // list with three impossible waits sits for 3m03s (60 s apiece);
            // the stock list carries fifteen waits, so an abnormal run - the
            // shape of A-16 in
            // docs/verification/results/20260803-functional.md, where a stale
            // layout puts every scripted click somewhere
            // else and every wait therefore expires - waits about a quarter of
            // an hour and is then killed by ctest's own 900 s TIMEOUT, which
            // says only "Timeout" and names no action. This is eight times a
            // healthy run (~35 s) and comfortably inside that TIMEOUT, so the
            // test dies by its own hand, names the action it died on, and
            // FAILS. A suite that waits is a suite nobody runs.
            const double reproActBudget = 300.0;
            ImGuiIO& rio = ImGui::GetIO();
            auto reproKey = [](const std::string& a) -> ImGuiKey {
                if (a == "down")  return ImGuiKey_DownArrow;
                if (a == "up")    return ImGuiKey_UpArrow;
                if (a == "left")  return ImGuiKey_LeftArrow;
                if (a == "right") return ImGuiKey_RightArrow;
                if (a == "enter") return ImGuiKey_Enter;
                if (a == "home")  return ImGuiKey_Home;
                if (a == "end")   return ImGuiKey_End;
                if (a == "back")  return ImGuiKey_Backspace;
                if (a == "esc")   return ImGuiKey_Escape;
                if (a == "comma")  return ImGuiKey_Comma;    // preview scrub
                if (a == "period") return ImGuiKey_Period;
                return ImGuiKey_None;
            };
            if (!reproReady) {
                if (rbKeysT().b.connected && !rbKeysT().b.entries.empty()) {
                    reproReady = true;
                    reproActT0 = glfwGetTime();  // the actions start HERE, not
                                                 // at startup: the listing has
                                                 // its own 60 s below
                    rbMain().focusReq = true;    // = clicking the panel
                    fprintf(stderr, "browsekeys: listing ready, %d entr(ies)\n",
                            (int)rbKeysT().b.entries.size());
                } else if (nowSec() - reproT0 > 60.0) {
                    fprintf(stderr, "browsekeys: no listing for %s (%s)\n",
                            g_browseKeys.c_str(), rbKeysT().b.err.c_str());
                    break;
                }
            } else if (keyAct < keyActs.size() &&
                       glfwGetTime() - reproActT0 > reproActBudget) {
                fprintf(stderr, "browsekeys: action phase gave up after %.0f s at "
                                "action %d/%d '%s' (phase %d), dir=%s imgs=%d: FAILED\n",
                        glfwGetTime() - reproActT0, (int)keyAct, (int)keyActs.size(),
                        keyActs[keyAct].c_str(), keyPhase, rbKeysT().b.dir.c_str(),
                        (int)app.images.size());
                fflush(stderr);
                break;                          // keysOk stays false: rc = 1
            } else if (keyAct < keyActs.size()) {
                // the armed never-expanded watch (see g_expNeverPath): probed
                // HERE, once per frame, whatever the current action or phase -
                // this block runs before the frame's draw, so each probe reads
                // exactly the state the previous frame rendered
                if (!g_expNeverPath.empty()) {
                    g_expNeverFrames++;
                    if (rbHas(rbKeysT().expanded, g_expNeverPath)) g_expNeverHits++;
                }
                const std::string& a = keyActs[keyAct];
                // "op:arg" actions (checks, waits); op == a when there is no ':'
                size_t kColon = a.find(':');
                std::string op = a.substr(0, kColon == std::string::npos ? a.size() : kColon);
                int arg = kColon == std::string::npos ? -1 : atoi(a.c_str() + kColon + 1);
                std::string sarg = kColon == std::string::npos ? std::string()
                                                               : a.substr(kColon + 1);
                // what the preview / double-click checks assert against: the
                // live preview doc (if any), the scrub length, and the NAMES of
                // everything open - "2 images appeared" cannot say which one
                // was the stray, the names can
                auto pvDoc = []() -> ImageDoc* {
                    for (const auto& d : app.images)
                        if (d->uid == app.previewUid && d->preview) return d.get();
                    return nullptr;
                };
                auto scrubLen = []() {   // mirrors the scrub bar: files, or frame axis
                    return app.previewFiles.size() >= 2 ? (int)app.previewFiles.size()
                                                        : app.previewFrames;
                };
                auto imgNames = []() {
                    std::string s;
                    for (const auto& d : app.images) {
                        if (!s.empty()) s += ",";
                        s += d->name;
                        if (d->preview) s += "[pv]";
                    }
                    return s;
                };
                // a chk* line prints the state it judged, ok or FAIL - and a
                // FAIL fails the run (keysCheckBad feeds the summary gate)
                auto chk = [&](bool cond, const std::string& extra = std::string()) {
                    fprintf(stderr, "browsekeys: %-18s -> imgs=%d seqs=%d pv=%d scrub=%d "
                                    "idx=%d cur=%s%s%s: %s\n",
                            a.c_str(), (int)app.images.size(), (int)app.seqs.size(),
                            pvDoc() ? 1 : 0, scrubLen(), app.previewIndex,
                            cur() ? cur()->name.c_str() : "-",
                            extra.empty() ? "" : "  ", extra.c_str(),
                            cond ? "ok" : "FAIL");
                    fflush(stderr);
                    if (!cond) keysCheckBad++;
                };
                bool hold = false;                 // waitimg: stay on this action
                static size_t klogged = (size_t)-1;
                static int escProbeAtPress = 0;
                if (keyPhase == 0 && klogged != keyAct) {
                    klogged = keyAct;
                    // one press, one layer: the count is taken BEFORE the key
                    // goes into the queue, and read back at phase 7
                    if (a == "esc") escProbeAtPress = g_escProbeN;
                    // every action names what the panel is showing when it runs,
                    // so a crash log ends on the action that caused it
                    fprintf(stderr, "browsekeys: %2d %-6s dir=%s rows=%d imgs=%d preview=%s\n",
                            (int)keyAct, a.c_str(), rbKeysT().b.dir.c_str(),
                            (int)rbKeysT().b.entries.size(), (int)app.images.size(),
                            app.previewLabel.empty() ? "-" : app.previewLabel.c_str());
                    fflush(stderr);
                }
                if (op == "dbl" || op == "dbloff" || op == "click" || op == "clickoff" ||
                    op == "ctrlclick" ||
                    op == "chevclick" || op == "starclick" || op == "pinclick" ||
                    op == "mback" || op == "mfwd") {
                    // A real gesture into the real queue, aimed at the row the
                    // keyboard cursor is on - a double-click only exists as real
                    // clicks. "click" lands 40 px right of "dbl" (same row: rows
                    // span the table) so a click that follows a double-click can
                    // never chain into a triple. "ctrlclick" holds Ctrl around
                    // the click (multi-select). "chevclick" lands on the cursor
                    // row's CHEVRON (the tree's expand hit zone) and asserts the
                    // toggle landed within two frames of the press - a toggle
                    // deferred past the double-click window would still be
                    // unexpanded here. mback / mfwd press mouse
                    // buttons 4 / 5 (ImGui 3 / 4) over the listing: the history
                    // handler is gated on the panel being hovered or focused.
                    if (keyPhase == 0) {
                        if (op == "chevclick" && rbKeysT().cursorChev.x < 0)
                            chk(false, "cursor row has no chevron");
                        // "starclick" is aimed at the bookmark star at the right
                        // end of the PATH line - not at a row. It is a real
                        // click because the point of the move is that the star
                        // is reachable there, which only a real click can show.
                        if (op == "starclick" && rbKeysT().toolbar.starCentre.x < 0)
                            chk(false, "no bookmark star on the path line");
                        // "pinclick" is aimed at the OUTERMOST row the pinned
                        // band is holding - the folder that has scrolled off
                        // the top. The whole claim being tested is that it is
                        // still a row: the click goes to real pixels, and the
                        // verb that answers is the one that row has always had.
                        if (op == "pinclick" && rbKeysT().toolbar.pinCentre.x < 0)
                            chk(false, "nothing is pinned above the listing");
                        // "dbloff:N" lands N rows BELOW the cursor row - the one
                        // aim the keyboard cannot pre-warm. Every other click
                        // action is aimed at the cursor, and the keyboard put
                        // the cursor there, which on a file row has ALREADY
                        // previewed it: click one of such a double-click finds
                        // its preview live and costs nothing. A human's first
                        // contact with a row is the mouse, and click one then
                        // pays for the whole fetch - see rbActivateRow.
                        float rowH = rbKeysT().cursorRect[1].y - rbKeysT().cursorRect[0].y;
                        g_injMouse = op == "chevclick" ? rbKeysT().cursorChev
                                   : op == "starclick" ? rbKeysT().toolbar.starCentre
                                   : op == "pinclick"  ? rbKeysT().toolbar.pinCentre
                            : ImVec2((rbKeysT().cursorRect[0].x + rbKeysT().cursorRect[1].x) * 0.5f +
                                     (op == "click" ? 40.0f : 0.0f),
                                     (rbKeysT().cursorRect[0].y + rbKeysT().cursorRect[1].y) * 0.5f +
                                     ((op == "dbloff" || op == "clickoff") ? rowH * arg : 0.0f));
                    }
                    else if (keyPhase == 1 && op == "ctrlclick")
                        rio.AddKeyEvent(ImGuiMod_Ctrl, true);
                    else if (keyPhase == 1 && op == "chevclick")
                        g_chevPreExp = (int)rbKeysT().expanded.size();
                    else if (keyPhase == 2)
                        g_injMouseBtn = op == "mback" ? 3 : op == "mfwd" ? 4 : 0;
                    else if (keyPhase == 3) g_injMouseBtn = -1;
                    else if (keyPhase == 4 && (op == "dbl" || op == "dbloff")) g_injMouseBtn = 0;
                    else if (keyPhase == 4 && op == "chevclick")
                        chk((int)rbKeysT().expanded.size() != g_chevPreExp,
                            "expanded " + std::to_string(g_chevPreExp) + " -> " +
                            std::to_string((int)rbKeysT().expanded.size()) +
                            " by two frames after the press");
                    else if (keyPhase == 5 && (op == "dbl" || op == "dbloff")) g_injMouseBtn = -1;
                    else if (keyPhase == 5 && op == "ctrlclick")
                        rio.AddKeyEvent(ImGuiMod_Ctrl, false);
                } else if (op == "ctxclick") {
                    // A real click on ONE ITEM of the row menu that is standing,
                    // picked BY LABEL. rbCtxItem wrote down where each item
                    // landed while the menu was being built, so this aims at the
                    // pixels the user would aim at - the item, not the function
                    // behind it. ("svtemp" fires a menu action directly and says
                    // so; it does that because until this probe existed there
                    // was no way to reach an item, and the ones it stands for
                    // are not what is being asserted here.)
                    if (keyPhase == 0) {
                        int hitIdx = -1, k4 = 0;
                        for (size_t x = 0, y; x < g_rbCtx.items.size(); x = y + 1, k4++) {
                            y = g_rbCtx.items.find(';', x);
                            if (y == std::string::npos) break;
                            if (g_rbCtx.items.compare(x, y - x, sarg) == 0) hitIdx = k4;
                        }
                        if (hitIdx < 0 || hitIdx >= (int)g_rbCtx.centre.size())
                            chk(false, "no such item: [" + g_rbCtx.items + "]");
                        else
                            g_injMouse = g_rbCtx.centre[hitIdx];
                    }
                    else if (keyPhase == 2) g_injMouseBtn = 0;
                    else if (keyPhase == 3) g_injMouseBtn = -1;
                } else if (op == "altleft" || op == "altright") {
                    // the keyboard mirror of mouse back/forward
                    ImGuiKey k2 = op == "altleft" ? ImGuiKey_LeftArrow : ImGuiKey_RightArrow;
                    if (keyPhase == 0) { rio.AddKeyEvent(ImGuiMod_Alt, true);
                                         rio.AddKeyEvent(k2, true); }
                    else if (keyPhase == 1) { rio.AddKeyEvent(k2, false);
                                              rio.AddKeyEvent(ImGuiMod_Alt, false); }
                } else if (keyPhase == 0) {
                    // ("more" - fold the drawer open - is gone with the drawer.)
                    if (a == "flat")       rbKeysT().flat = !rbKeysT().flat;
                    else if (a == "tree")  rbKeysT().tree = !rbKeysT().tree;
                    else if (a == "natorder")
                        rbKeysT().nameNatural = !rbKeysT().nameNatural;
                    else if (a == "viewreset") {
                        // an ABSOLUTE state pin: the toggles above are relative,
                        // and a segment that assumes grouped+list must not
                        // depend on the parity of every toggle before it
                        rbKeysT().flat = false;
                        rbKeysT().tree = false;
                        rbKeysT().nameNatural = true;
                        // Board row 136: the gesture a folder answers is part of
                        // that absolute pin. A segment whose `click` on a folder
                        // is meant to navigate must not depend on the value this
                        // run inherited or on an earlier segment's folderclick.
                        app.folderClick = 0;
                        rbTreeForget(rbKeysT());
                    }
                    // ...and the one op that CHANGES it, so a run can be about
                    // this setting: folderclick:0 = single (enter on a plain
                    // click, the default), folderclick:1 = double (the plain
                    // click selects and the double-click enters). Set on app,
                    // which is where the panel's predicate reads it.
                    else if (op == "folderclick") app.folderClick = arg ? 1 : 0;
                    else if (a == "focus") rbShowInstance(rbKeysT());
                    // ---- Browse INSTANCES (item 17) ------------------------
                    else if (a == "reconnect") {
                        // reconnect the target to the test dir (post-"disc"),
                        // with a clean history - the checks below assert what
                        // the OTHER panel's navigation adds to it (nothing)
                        std::string kd = g_browseKeys;
                        std::replace(kd.begin(), kd.end(), '\\', '/');
                        while (kd.size() > 1 && kd.back() == '/') kd.pop_back();
                        rbKeysT().histBack.clear();
                        rbKeysT().histFwd.clear();
                        startRemote(rbKeysT(), "local://" + kd);
                    }
                    else if (a == "newpanel") {
                        // exactly what "+" / View > New Browse Panel do, then
                        // aim it at a DIFFERENT place than instance 1's
                        std::string kd = g_browseKeys;
                        std::replace(kd.begin(), kd.end(), '\\', '/');
                        while (kd.size() > 1 && kd.back() == '/') kd.pop_back();
                        App::BrowseInstance& NI = rbNewInstance();
                        g_rbKeysTarget = NI.num;
                        startRemote(NI, "local://" + kd + "/scanroot");
                    }
                    else if (op == "target") g_rbKeysTarget = arg;
                    else if (a == "closep") {
                        // the window's X: extras are destroyed by the frame loop
                        if (rbKeysT().num != 1) rbKeysT().open = false;
                        else app.showRemote = false;
                    }
                    else if (a == "hidep") app.showRemote = false;
                    else if (a == "showp") rbShowInstance(rbMain());
                    else if (op == "filt")
                        snprintf(rbKeysT().filter, sizeof rbKeysT().filter,
                                 "%s", sarg.c_str());
                    else if (op == "chkfilt")
                        chk(std::string(rbKeysT().filter) ==
                            (sarg == "-" ? std::string() : sarg),
                            std::string("filter=\"") + rbKeysT().filter + "\"");
                    else if (op == "chkpanels")
                        chk((int)app.browsePanels.size() == arg,
                            "panels=" + std::to_string((int)app.browsePanels.size()));
                    else if (op == "chkshown") {
                        int shown2 = 0;
                        for (auto& bp : app.browsePanels)
                            if (rbInstanceShown(*bp)) shown2++;
                        chk(shown2 == arg, "shown=" + std::to_string(shown2));
                    }
                    else if (op == "chksel") {
                        int nsel = 0;
                        for (char c2 : rbKeysT().sel) if (c2) nsel++;
                        chk(nsel == arg, "sel=" + std::to_string(nsel));
                    }
                    else if (a == "sessrt") {
                        // item 10 round-trip: write the session, tear every
                        // instance down, then replay the rbplace lines through
                        // the SAME helper the session reader uses. The checks
                        // that follow prove both instances reconnect - through
                        // their own workers - to the places they stood at.
                        std::ostringstream ss2;
                        writeSessionTo(ss2);
                        std::vector<std::pair<int, std::string>> places;
                        std::istringstream is2(ss2.str());
                        std::string l2;
                        while (std::getline(is2, l2))
                            if (l2.rfind("rbplace ", 0) == 0) {
                                std::istringstream pl(l2.substr(8));
                                int n2 = 0;
                                pl >> n2;
                                std::string u2;
                                std::getline(pl, u2);
                                while (!u2.empty() && u2.front() == ' ') u2.erase(0, 1);
                                places.emplace_back(n2, u2);
                            }
                        while (app.browsePanels.size() > 1)
                            rbDestroyInstance(app.browsePanels.back()->num);
                        rbMain().b = App::RemoteBrowse{};
                        rbTreeForget(rbMain());
                        fprintf(stderr, "browsekeys: sessrt saved %d rbplace "
                                        "line(s), all instances torn down\n",
                                (int)places.size());
                        for (auto& pr : places)
                            sessionRestoreBrowsePlace(pr.first, pr.second);
                        g_rbKeysTarget = 1;
                    }
                    // --------------------------------------------------------
                    else if (a == "rawopen") {
                        App::PendingGroup pg;
                        pg.files = { "a.raw", "b.raw" };
                        pg.isRaw = true;
                        app.seqQueue.push_back(pg);
                        rawDlg = RawDialog{};
                        rawDlg.path = "a.raw";
                        rawDlg.fileSize = 1024;
                        rawDlg.open = true;
                        rawDlg.forQueue = true;
                        rawDlg.queueCount = 1;
                    }
                    else if (a == "seqask") {          // the competing root modal
                        app.seqAskImage = 0;
                        app.seqAskFiles = { "a.npy", "b.npy" };
                        app.seqAskPattern = "?.npy";
                    }
                    else if (a == "popupcheck") {
                        if (g_popupChecks < 2)
                            g_popupCheck[g_popupChecks++] = g_rawPopupAlive ? 1 : 0;
                    }
                    else if (a == "disc") { rbKeysT().b = App::RemoteBrowse{}; rbTreeForget(rbKeysT()); }
                    else if (a == "fmenu") {
                        // A real click on the menu bar's "File". The move, the
                        // press and the release get a phase each: ImGui trickles
                        // a queued burst over several frames, and a click whose
                        // hover is still settling opens nothing.
                        if (ImGuiWindow* mb = ImGui::FindWindowByName("##MainMenuBar")) {
                            const ImGuiStyle& mst = ImGui::GetStyle();
                            g_injMouse = ImVec2(mb->Pos.x + mst.WindowPadding.x +
                                                mst.ItemSpacing.x +
                                                ImGui::CalcTextSize("File").x * 0.5f,
                                                mb->Pos.y + mb->Size.y * 0.5f);
                        }
                    } else if (a == "rctx" && rbKeysT().toolbar.rowY > 0) {
                        // ...and the other half of the defect: a right-click
                        // context popup on a listing row.
                        g_injMouse = ImVec2(rbKeysT().toolbar.rowX, rbKeysT().toolbar.rowY);
                    }
                    else if (a == "rctxcur" && rbKeysT().cursorRect[1].y > 0) {
                        // The same gesture aimed at the CURSOR's row instead of
                        // the first one. "rctx" asks whether a popup opens at
                        // all, which one fixed row answers; asking what a menu
                        // CONTAINS needs to reach a folder row, a group row and
                        // a file row, and the keyboard is what walks between
                        // them.
                        g_injMouse = ImVec2((rbKeysT().cursorRect[0].x +
                                             rbKeysT().cursorRect[1].x) * 0.5f,
                                            (rbKeysT().cursorRect[0].y +
                                             rbKeysT().cursorRect[1].y) * 0.5f);
                    }
                    else if (a == "rdrshut") {
                        // the Reader panel, put back to "never opened" - so the
                        // check after a menu click is about THAT click and not
                        // about a panel some earlier action left standing
                        app.readerPanelOpen = false;
                        app.readerPickPath.clear();
                    }
                    else if (a == "blur")  { g_browseKeysBlur = true;
                                             g_navKeyAtBlur = g_navKeyGlobal;
                                             g_navKeyYieldAtBlur = g_navKeyYielded; }
                    else if (a == "img0")  selectImage(0);
                    else if (a == "svtemp") {
                        // what the group row's "Temporal stats (server) for
                        // stack ..." context item does - fired directly because
                        // a menu item cannot be scripted, the focus consequences
                        // are identical. ONE stack's files, which is now the
                        // only shape this call has (#107).
                        if (!app.previewFiles.empty())
                            requestBrowseTemporal(app.previewHost, app.previewFiles,
                                                  "svtemp", app.previewPort);
                    }
                    else if (a == "scanhere") {
                        // what a folder row's "Open folder (all stacks below)"
                        // does, aimed at the browsed directory
                        remoteScanFolder(rbKeysT(), rbKeysT().b.dir);
                    }
                    else if (a == "pickok") {
                        // the folder picker's "Load" button, pressed - the same
                        // call --bench makes (see pickerAccept above)
                        fprintf(stderr, "browsekeys: pickok - open=%d remote=%d groups=%d\n",
                                app.folderPickOpen ? 1 : 0, app.folderPickRemote ? 1 : 0,
                                (int)app.folderPick.size());
                        if (app.folderPickOpen) pickerAccept();
                    }
                    else if (a == "stopload") {
                        // The Files panel's "Stop", pressed. It is the button's
                        // OWN code (stopLocalStackLoad / stopRemoteStackFetch,
                        // core/app/sequence.inc) and not a copy, and it presses
                        // whichever of the two is on screen - which loader is
                        // running is what decides which button the user sees.
                        fprintf(stderr, "browsekeys: stopload - seqRunning=%d rfPending=%d "
                                        "backlog=%d, %d image(s)\n",
                                app.seqRunning ? 1 : 0, app.rfPending.load(),
                                (int)seqReadyCount(), (int)app.images.size());
                        if (app.seqRunning || !app.seqQueue.empty()) stopLocalStackLoad();
                        if (app.rfPending > 0) stopRemoteStackFetch();
                        g_rbImgMark = (int)app.images.size();   // "since the Stop"
                    }
                    else if (a == "chkloadidle") {
                        // The loader is back AT REST - every part of it. Not
                        // "the frames stopped arriving": a Stop that leaves the
                        // cancel flag raised, a queue behind it or a backlog of
                        // decoded frames has not finished stopping, and each of
                        // those is a way the next load starts from a state
                        // nobody chose (#237).
                        bool idle = !app.seqRunning && !seqReadyPending() &&
                                    app.seqQueue.empty() && !app.seqCancel &&
                                    app.rbOpenQueue.empty() && app.rfPending <= 0;
                        chk(idle, "running=" + std::to_string(app.seqRunning ? 1 : 0) +
                                  " backlog=" + std::to_string((int)seqReadyCount()) +
                                  " queued=" + std::to_string((int)app.seqQueue.size()) +
                                  " cancelling=" + std::to_string(app.seqCancel ? 1 : 0) +
                                  " openq=" + std::to_string((int)app.rbOpenQueue.size()) +
                                  " rfPending=" + std::to_string(app.rfPending.load()));
                    }
                    else if (op == "chkfocus") {   // the TARGET instance owns the keys
                        ImGuiWindow* nw = ImGui::GetCurrentContext()->NavWindow;
                        bool f2 = nw && rbKeysT().wtitle == nw->Name;
                        chk(f2 == (arg != 0), nw ? nw->Name : "(no nav window)");
                    }
                    else if (op == "waitdir") {    // navigation lands async
                        static double waitD0 = 0;
                        std::string d3 = rbKeysT().b.dir;
                        size_t sl3 = d3.find_last_of('/');
                        bool at = (sl3 == std::string::npos ? d3 : d3.substr(sl3 + 1)) == sarg;
                        if (at) { chk(true, "dir=" + d3); waitD0 = 0; }
                        else if (waitD0 == 0) { waitD0 = nowSec(); hold = true; }
                        else if (nowSec() - waitD0 < 60.0) hold = true;
                        else { chk(false, "dir=" + d3); waitD0 = 0; }
                    }
                    else if (op == "idle") {       // burn N frames: a delay knob
                        static int idleLeft = -1;
                        if (idleLeft < 0) idleLeft = arg;
                        if (idleLeft > 0) { idleLeft--; hold = true; }
                        else idleLeft = -1;
                    }
                    else if (op == "waitload") {
                        // Hold until the Files panel is OFFERING a Stop, which
                        // is the only moment the button can be pressed - and
                        // the predicate is that panel's, verbatim
                        // (core/ui/file_list.inc): a decoder thread running, a
                        // queue behind it, or a remote fetch in flight.
                        //
                        // "app.seqRunning alone" was the first form and it is a
                        // race on a fast disk: on the ubuntu runner the 1200
                        // frames were DECODED inside the ~70 ms between this
                        // action and the one before it, so the thread was gone
                        // while 1170 of them were still queued for the UI - and
                        // this waited out its whole 60 s watching frames
                        // arrive. The queue is what stays true across that,
                        // which is also why the fixture has a stack behind the
                        // big one.
                        static double waitL0 = 0;
                        bool live = app.seqRunning || !app.seqQueue.empty() ||
                                    app.rfPending > 0;
                        std::string how = "seqRunning=" + std::to_string(app.seqRunning ? 1 : 0) +
                                          " queued=" + std::to_string((int)app.seqQueue.size()) +
                                          " rfPending=" + std::to_string(app.rfPending.load()) +
                                          " backlog=" + std::to_string((int)seqReadyCount());
                        if (live) { chk(true, how); waitL0 = 0; }
                        else if (waitL0 == 0) { waitL0 = nowSec(); hold = true; }
                        else if (nowSec() - waitL0 < 60.0) hold = true;
                        else { chk(false, "no load ever started: " + how); waitL0 = 0; }
                    }
                    else if (op == "waitpick") {
                        // Hold until the stack picker is UP. With --async-scan
                        // the scan is on a worker, so `scanhere` returns before
                        // there is anything to press - `pickok` on the next
                        // action would find no picker and quietly do nothing,
                        // which is a test that passes by not testing. This is
                        // the wait a person performs, and its timeout is a
                        // FAILURE: "the picker never appeared" is precisely the
                        // shape a broken worker handoff has.
                        static double waitP0 = 0;
                        std::string how = "scanning=" +
                                std::to_string(app.folderScan.running.load() ? 1 : 0) +
                                " seen=" + std::to_string(app.folderScan.seen.load()) +
                                " picker=" + std::to_string(app.folderPickOpen ? 1 : 0) +
                                " groups=" + std::to_string((int)app.folderPick.size());
                        if (app.folderPickOpen) { chk(true, how); waitP0 = 0; }
                        else if (waitP0 == 0) { waitP0 = nowSec(); hold = true; }
                        else if (nowSec() - waitP0 < 60.0) hold = true;
                        else { chk(false, "no picker ever appeared: " + how); waitP0 = 0; }
                    }
                    else if (op == "waitimg") {    // fetches land between frames
                        static double waitT0 = 0;
                        if ((int)app.images.size() >= arg) { chk(true); waitT0 = 0; }
                        else if (waitT0 == 0) { waitT0 = nowSec(); hold = true; }
                        else if (nowSec() - waitT0 < 60.0) hold = true;
                        else { chk(false, imgNames()); waitT0 = 0; }   // timed out
                    }
                    else if (op == "chkimg")  chk((int)app.images.size() == arg, imgNames());
                    else if (op == "chkpv")                  // a live preview, LOOKED AT
                        chk(pvDoc() && cur() == pvDoc() && scrubLen() == arg);
                    else if (op == "chkidx") {               // the scrub sits at K...
                        ImageDoc* pv = pvDoc();
                        bool at = pv && app.previewIndex == arg && arg < scrubLen();
                        // ...and the slot really holds frame K, not just the label
                        if (at && app.previewFiles.size() >= 2)
                            at = pv->src->remoteUrl ==
                                 makeRemoteUrl(app.previewHost,
                                               app.previewFiles[arg], app.previewPort);
                        else if (at) at = pv->src->remoteFrame == arg;   // frame axis
                        chk(at, pv ? pv->src->remoteUrl : "-");
                    } else if (op == "chkopen") {            // registered, nothing else
                        bool okc = !pvDoc() && app.previewUid == 0 &&
                                   (int)app.seqs.size() == arg && app.previewFiles.empty();
                        for (const auto& d : app.images)     // no stray poster frame
                            if (d->preview) okc = false;
                        chk(okc, imgNames());
                    }
                    else if (op == "chkcur")  chk(pvDoc() && cur() == pvDoc());
                    else if (op == "chkcurn") chk(cur() && cur()->name == sarg);
                    else if (op == "chknames") {
                        // spec: pat[*N](+pat[*N])...; '#' matches one digit; a
                        // doc that is still a preview wears a [pv] suffix. The
                        // open images must match the multiset EXACTLY - the
                        // point is to NAME the surplus image, not to count it.
                        auto patMatch = [](const std::string& p, const std::string& s) {
                            if (p.size() != s.size()) return false;
                            for (size_t x = 0; x < p.size(); x++)
                                if (p[x] == '#' ? !isdigit((unsigned char)s[x])
                                                : p[x] != s[x]) return false;
                            return true;
                        };
                        std::vector<std::string> have;
                        for (const auto& d : app.images)
                            have.push_back(d->name + (d->preview ? "[pv]" : ""));
                        std::string missing;
                        for (size_t x = 0, y; x <= sarg.size(); x = y + 1) {
                            y = sarg.find('+', x);
                            if (y == std::string::npos) y = sarg.size();
                            if (y == x) { if (y == sarg.size()) break; continue; }
                            std::string item = sarg.substr(x, y - x);
                            int n = 1;
                            size_t st = item.rfind('*');
                            if (st != std::string::npos && st + 1 < item.size() &&
                                isdigit((unsigned char)item[st + 1])) {
                                n = atoi(item.c_str() + st + 1);
                                item.erase(st);
                            }
                            for (int q = 0; q < n; q++) {
                                bool found = false;
                                for (size_t h = 0; h < have.size(); h++)
                                    if (patMatch(item, have[h])) {
                                        have.erase(have.begin() + h);
                                        found = true;
                                        break;
                                    }
                                if (!found)
                                    missing += (missing.empty() ? "" : ",") + item;
                            }
                            if (y == sarg.size()) break;
                        }
                        std::string extra;
                        for (const auto& h : have)
                            extra += (extra.empty() ? "" : ",") + h;
                        chk(missing.empty() && extra.empty(),
                            "missing=[" + missing + "] surplus=[" + extra + "]");
                    }
                    else if (op == "chkdir") {     // the leaf of the browsed dir
                        std::string d3 = rbKeysT().b.dir;
                        size_t sl3 = d3.find_last_of('/');
                        chk((sl3 == std::string::npos ? d3 : d3.substr(sl3 + 1)) == sarg,
                            "dir=" + d3);
                    }
                    else if (op == "chkcursor") chk(rbKeysT().cursor == arg,
                                                    "cursor=" + std::to_string(rbKeysT().cursor));
                    else if (op == "chkatrow") chk(rbKeysT().cursorName == sarg,
                                                   "cursor row=" + rbKeysT().cursorName);
                    else if (op == "chkback") chk((int)rbKeysT().histBack.size() == arg,
                                                  "back=" + std::to_string((int)rbKeysT().histBack.size()) +
                                                  " fwd=" + std::to_string((int)rbKeysT().histFwd.size()));
                    else if (op == "chkfwd")  chk((int)rbKeysT().histFwd.size() == arg,
                                                  "back=" + std::to_string((int)rbKeysT().histBack.size()) +
                                                  " fwd=" + std::to_string((int)rbKeysT().histFwd.size()));
                    else if (op == "chkexp")  chk((int)rbKeysT().expanded.size() == arg);
                    // The band, read as text: every level the listing has
                    // scrolled past, outermost first, ";"-terminated - "-" for
                    // "nothing is pinned". This is the whole feature stated the
                    // way a human would read it off the screen, and it is a
                    // FRAME check rather than an arithmetic one on purpose: the
                    // rows have to have been laid out for the string to fill in.
                    else if (op == "chkpin")
                        chk(rbKeysT().toolbar.pinnedNames == (sarg == "-" ? std::string() : sarg),
                            "pinned=\"" + rbKeysT().toolbar.pinnedNames + "\"");
                    // ...and the one chkexp cannot say: is the row the cursor is
                    // ON expanded? chkexp counts the whole panel, so "this row
                    // toggled" was only expressible when nothing else in the
                    // panel was open - and the keyboard section far above leaves
                    // one open with Right, so it was not expressible at all.
                    // cursorFull is the exact key `expanded` is written in, at
                    // any depth, so this asks the question directly.
                    else if (op == "chkrowexp")
                        chk(rbHas(rbKeysT().expanded, rbKeysT().cursorFull) == (arg != 0),
                            "row \"" + rbKeysT().cursorFull + "\" expanded=" +
                            std::to_string(rbHas(rbKeysT().expanded, rbKeysT().cursorFull) ? 1 : 0) +
                            " of " + std::to_string((int)rbKeysT().expanded.size()) +
                            " expanded in the panel");
                    else if (a == "imgmark") g_rbImgMark = (int)app.images.size();
                    else if (a == "chkimgmark")
                        chk((int)app.images.size() == g_rbImgMark,
                            "opened " + std::to_string((int)app.images.size() - g_rbImgMark) +
                            " document(s) since the mark (" +
                            std::to_string(g_rbImgMark) + ")");
                    else if (a == "exparm") {
                        // arm the per-frame watch on the CURSOR row's path -
                        // the row the next gesture will be aimed at
                        g_expNeverPath = rbKeysT().cursorFull;
                        g_expNeverHits = g_expNeverFrames = 0;
                    }
                    else if (op == "chkexpn") {
                        chk(g_expNeverHits == arg && g_expNeverFrames > 0,
                            g_expNeverPath + " expanded on " +
                            std::to_string(g_expNeverHits) + "/" +
                            std::to_string(g_expNeverFrames) + " watched frame(s)");
                        g_expNeverPath.clear();
                    }
                    // ---- the "more" drawer is gone, and each thing it held is
                    // asserted in its NEW home (docs/features/browse/browse-topbar-design.md
                    // 10.3). These are the only checks that can tell "moved"
                    // from "deleted".
                    else if (a == "chktitle") {
                        // The panel is named after the machine it stands on -
                        // the fact that used to be invisible until you unfolded
                        // the drawer, so that two panels were pixel-identical.
                        // BOTH directions, because the wrong one is a lie: a
                        // local panel must not claim ssh, and a remote one must
                        // not keep the plain name. And the ### id is untouched
                        // either way, or saved layouts stop docking the panel.
                        const App::BrowseInstance& T = rbKeysT();
                        bool ok = rbPanelTitle(1, "") == "Browse###Remote" &&
                                  rbPanelTitle(1, "trc2") == "Browse [ssh: trc2]###Remote" &&
                                  rbPanelTitle(2, "") == "Browse 2###Browse2" &&
                                  rbPanelTitle(2, "trc2") == "Browse 2 [ssh: trc2]###Browse2" &&
                                  // ...and the LIVE title of a local panel says
                                  // nothing about ssh (local:// is not remote)
                                  T.b.connected && T.b.host.empty() &&
                                  T.wtitle == rbPanelTitle(T.num, "") &&
                                  T.wtitle.find("[ssh:") == std::string::npos;
                        chk(ok, "live=\"" + T.wtitle + "\" ssh form=\"" +
                                rbPanelTitle(1, "trc2") + "\"");
                    }
                    else if (op == "chkstat") {
                        // The bottom status line, which is where every fact the
                        // drawer and the two orange bands used to carry now
                        // lives. Counts BOTH directions: the numbers it prints
                        // are the numbers the panel holds, and the "selected"
                        // clause is present exactly when a selection exists.
                        const RbToolbarGeom& g = rbKeysT().toolbar;
                        int realSel = 0;
                        for (char c : rbKeysT().sel) if (c) realSel++;
                        char want[64], wantSel[64];
                        if (g.statusShown != g.statusTotal)
                            snprintf(want, sizeof want, "%d of %d items",
                                     g.statusShown, g.statusTotal);
                        else
                            snprintf(want, sizeof want, "%d item%s", g.statusTotal,
                                     g.statusTotal == 1 ? "" : "s");
                        snprintf(wantSel, sizeof wantSel, "%d of %d selected",
                                 g.statusSel, g.statusTotal);
                        bool says = g.statusFull.find(" selected") != std::string::npos;
                        bool ok = g.statusSel == arg && realSel == arg &&
                                  g.statusTotal > 0 &&
                                  g.statusFull.find(want) != std::string::npos &&
                                  says == (arg > 0) &&
                                  (arg == 0 ||
                                   g.statusFull.find(wantSel) != std::string::npos) &&
                                  // The host is NOT on this line: the panel
                                  // title names the machine, and the bottom row
                                  // says only what nothing else on screen says.
                                  // Kept as an assert pointing the other way
                                  // rather than deleted with the text it used
                                  // to check, or nothing would notice the host
                                  // coming back.
                                  g.statusFull.find(peerTag(rbKeysT().b.host)) ==
                                      std::string::npos &&
                                  // it is one line
                                  g.statusText.find('\n') == std::string::npos;
                        chk(ok, "\"" + g.statusFull + "\"");
                    }
                    else if (op == "chkframes") {
                        // What the selected ROWS stand for. One grouped row is
                        // one row and N frames, and the row count alone is the
                        // wrong answer to "am I about to open 24 files or 480".
                        // Both directions: the clause is absent when the two
                        // numbers are equal, or every ordinary selection would
                        // carry a redundant second count.
                        const RbToolbarGeom& g = rbKeysT().toolbar;
                        char want[48];
                        snprintf(want, sizeof want, "%d frames", arg);
                        bool says = g.statusFull.find(" frames") != std::string::npos;
                        chk(arg == 0 ? !says
                                     : (says && g.statusFull.find(want) != std::string::npos),
                            "\"" + g.statusFull + "\"");
                    }
                    else if (a == "starmark") g_rbStar0 = rbKeysT().toolbar.starLit;
                    else if (op == "chkstar") {
                        // The star is a STATE before it is a verb: lit means
                        // this place is in the bookmark list. Asserted as a flip
                        // from the mark, because a scripted run inherits the
                        // user's real bookmarks and must not assume the test
                        // folder is absent from them.
                        const App::BrowseInstance& T = rbKeysT();
                        std::string u = placeUrl(T.b.host, T.b.port, T.b.dir);
                        bool listed = std::find(app.rbBookmarks.begin(),
                                                app.rbBookmarks.end(), u) !=
                                      app.rbBookmarks.end();
                        int wantLit = arg ? !g_rbStar0 : g_rbStar0;
                        bool ok = g_rbStar0 >= 0 &&
                                  T.toolbar.starLit == wantLit &&
                                  (T.toolbar.starLit != 0) == listed &&
                                  T.toolbar.starCentre.x > 0;   // and it is ON the path line
                        chk(ok, "star lit=" + std::to_string(T.toolbar.starLit) +
                                " bookmarked=" + std::to_string(listed ? 1 : 0) +
                                " " + u);
                    }
                    else if (a == "marklist") g_rbListTopY0 = rbKeysT().toolbar.listTopY;
                    else if (a == "seterr")
                        rbKeysT().b.err = "listing failed: no such file or directory";
                    else if (a == "clrerr") rbKeysT().b.err.clear();
                    else if (op == "chkerr") {
                        // A failure speaks on the status line and NOWHERE else.
                        // The old shape was a wrapped orange band above the
                        // listing: it said the failure in the one place the
                        // failure did not happen, and it pushed every file row
                        // down by one to three lines on its way in and out.
                        // listTopY is the proof - the listing does not move.
                        const RbToolbarGeom& g = rbKeysT().toolbar;
                        bool inLine = g.statusFull.find("failed: ") != std::string::npos;
                        float moved = g.listTopY - g_rbListTopY0;
                        if (moved < 0) moved = -moved;
                        chk(inLine == (arg != 0) && moved <= 1.0f,
                            "list top " + std::to_string((int)g_rbListTopY0) + " -> " +
                            std::to_string((int)g.listTopY) + "  line=\"" +
                            g.statusFull + "\"");
                    }
                    else if (op == "setpv") {
                        if (g_rbPeerV0 < 0) g_rbPeerV0 = rbKeysT().b.peerVersion;
                        rbKeysT().b.peerVersion = arg;
                    }
                    else if (a == "pvback") {
                        if (g_rbPeerV0 >= 0) rbKeysT().b.peerVersion = g_rbPeerV0;
                        g_rbPeerV0 = -1;
                    }
                    else if (op == "chkproto") {
                        // The protocol-mismatch notice was the OTHER orange row
                        // above the listing. Same two claims as chkerr: it is on
                        // the status line, and it does not take a row from the
                        // files. The sentence names BOTH versions - a warning
                        // that says only the peer's leaves the reader guessing
                        // what it is being compared against.
                        const RbToolbarGeom& g = rbKeysT().toolbar;
                        char peer[32], mine[32];
                        snprintf(peer, sizeof peer, "protocol %d", rbKeysT().b.peerVersion);
                        snprintf(mine, sizeof mine, "speaks %d", (int)rp::VERSION);
                        bool said = g.statusFull.find("protocol") != std::string::npos;
                        bool both = g.statusFull.find(peer) != std::string::npos &&
                                    g.statusFull.find(mine) != std::string::npos;
                        float moved = g.listTopY - g_rbListTopY0;
                        if (moved < 0) moved = -moved;
                        chk(said == (arg != 0) && (arg == 0 || both) && moved <= 1.0f &&
                            // ...and the agreeing case is SILENT, which is the
                            // rule the whole redesign rests on
                            rbProtocolNote((int)rp::VERSION).empty(),
                            "peer v" + std::to_string(rbKeysT().b.peerVersion) +
                            " list top " + std::to_string((int)g.listTopY) +
                            "  line=\"" + g.statusFull + "\"");
                    }
                    else if (op == "chkctx") {
                        // What the row menu that is up OFFERS, read back as the
                        // text a human reads off it. Three spellings, because
                        // three different things go wrong: "N" is the count (an
                        // item that quietly disappeared when a new one was added
                        // is the regression nobody notices), "+label" that a verb
                        // is on this row, "-label" that it is NOT - a folder has
                        // no business offering a one-file door.
                        //
                        // Judged only when the recording is from the frame just
                        // drawn. A right-click that opened nothing leaves the
                        // PREVIOUS row's menu standing in the probe, and every
                        // "-label" would then pass by reading a menu that was
                        // never on screen.
                        const bool fresh = g_rbCtx.frame >= ImGui::GetFrameCount() - 2;
                        int nit = 0;
                        for (char c : g_rbCtx.items) if (c == ';') nit++;
                        const bool byName = !sarg.empty() &&
                                            (sarg[0] == '+' || sarg[0] == '-');
                        const std::string want = byName ? sarg.substr(1) : std::string();
                        bool has = false;
                        for (size_t x = 0, y; x < g_rbCtx.items.size(); x = y + 1) {
                            y = g_rbCtx.items.find(';', x);
                            if (y == std::string::npos) break;
                            if (g_rbCtx.items.compare(x, y - x, want) == 0) has = true;
                        }
                        chk(fresh && (!byName ? nit == arg
                                              : sarg[0] == '+' ? has : !has),
                            (fresh ? "" : "STALE ") + std::to_string(nit) +
                            " item(s): [" + g_rbCtx.items + "]");
                    }
                    else if (op == "chkrdr") {
                        // ...and where the door led. §4.13.0's panel, standing
                        // on the path that was right-clicked - the whole claim
                        // the menu item makes.
                        chk(app.readerPanelOpen &&
                            app.readerPickPath.find(sarg) != std::string::npos,
                            std::string(app.readerPanelOpen ? "reader panel open on \""
                                                            : "reader panel CLOSED, path \"") +
                            app.readerPickPath + "\"");
                    }
                    else if (a[0] == 'w')  g_rbForceW = (float)atof(a.c_str() + 1);
                    // "h<px>" - a digit is required, or "home" and "hidep" would
                    // both be read as a height. It only bites while w<px> is on,
                    // which is where every check that uses it lives.
                    else if (a[0] == 'h' && a.size() > 1 && a[1] >= '0' && a[1] <= '9')
                        g_rbForceH = (float)atof(a.c_str() + 1);
                    else if (reproKey(a) != ImGuiKey_None) rio.AddKeyEvent(reproKey(a), true);
                } else if (keyPhase == 1) {
                    if (reproKey(a) != ImGuiKey_None) rio.AddKeyEvent(reproKey(a), false);
                } else if (keyPhase == 2) {
                    if (a == "fmenu") g_injMouseBtn = 0;
                    if (a == "rctx" || a == "rctxcur") g_injMouseBtn = 1;
                } else if (keyPhase == 4) {
                    g_injMouseBtn = -1;
                } else if (keyPhase == 7 && (a == "fmenu" || a == "rctx" ||
                                             a == "rctxcur" || a == "esc")) {
                    // Escape must close a menu. ImGui only does that with
                    // keyboard nav on, which this app cannot have, so the File
                    // menu stayed up - and an open menu owns the keyboard, which
                    // is how a Ctrl+W underneath it went nowhere. "fmenu" and
                    // "rctx" assert the click landed (without that, "esc"
                    // proves nothing); "esc" asserts the popup is gone.
                    bool up = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId |
                                                          ImGuiPopupFlags_AnyPopupLevel);
                    bool want = (a != "esc");
                    if (up != want) keysCheckBad++;
                    fprintf(stderr, "browsekeys: after %-5s a popup is %s "
                                    "(cursor %.0f,%.0f): %s\n",
                            a.c_str(), up ? "open" : "closed",
                            rio.MousePos.x, rio.MousePos.y,
                            up == want ? "ok" : "FAIL");
                    fflush(stderr);
                    if (a == "esc") {
                        // ...and it was the POPUP layer that took it, and only
                        // that layer. "the popup went away" is compatible with
                        // the same press also reaching escapePressed() and
                        // dropping an ROI or leaving a comparison underneath -
                        // the exact failure the one-step-outward rule forbids,
                        // and the one thing this test could not see before
                        // g_escProbe existed (E7 in
                        // docs/verification/results/20260803-ui.md; the
                        // standing contract is docs/verification/ui.md §3).
                        int took = g_escProbeN - escProbeAtPress;
                        std::string chain = g_escProbe.size() > 60
                            ? g_escProbe.substr(g_escProbe.size() - 60) : g_escProbe;
                        bool escOk = took == 1 &&
                                     g_escProbe.size() >= 6 &&
                                     g_escProbe.compare(g_escProbe.size() - 6, 6, "popup;") == 0;
                        if (!escOk) keysCheckBad++;
                        fprintf(stderr, "browsekeys: esc consumed by %d layer(s), "
                                        "chain ...'%s': %s\n",
                                took, chain.c_str(), escOk ? "ok" : "FAIL");
                        fflush(stderr);
                    }
                } else if (keyPhase == 7 && a == "disc") {
                    // View > Panels > Browse lands here with nothing open, and
                    // it must not be a remote-only dead end: the panel browses
                    // this disk too, so it has to say so without the File menu.
                    bool hasLocal = rbKeysT().toolbar.emptyLocalBtn != 0;
                    if (!hasLocal) keysCheckBad++;
                    fprintf(stderr, "browsekeys: empty state offers a local browse: %s\n",
                            hasLocal ? "ok" : "FAIL");
                    fflush(stderr);
                } else if (keyPhase == 7 && g_rbForceW > 0) {
                    // The toolbar's contract at ANY width: the filter box and
                    // the item that ENDS the row are inside the panel, and the
                    // filter is wide enough to hold a glob. Both used to be
                    // submitted past the right edge at the default docked width.
                    //
                    // SPEC CHANGE (drawer removal): the row's last item was the
                    // "more" fold button (g.moreR); it is the "..." panel menu
                    // now (g.menuR). The button being asserted changed because
                    // the button changed - the contract, "whatever ends the
                    // toolbar row is reachable at every width", did not, and it
                    // is still checked at the same seven widths below.
                    const RbToolbarGeom& g = rbKeysT().toolbar;
                    float slack = 1.0f;             // one pixel of rounding
                    bool inside = g.filterR <= g.x1 + slack && g.filterL >= g.x0 - slack &&
                                  g.menuR <= g.x1 + slack;
                    bool usable = g.filterR - g.filterL >= ImGui::GetFontSize() * 3.5f;
                    // ...and the bottom status line, at the same widths: it
                    // elides middle-out into the room left beside the one verb
                    // it carries, and it NEVER takes a second row (a status line
                    // that wraps is one more thing moving the listing).
                    bool statusOk = g.statusTextW <= g.statusAvailW + slack &&
                                    g.statusAvailW > 0;
                    // ...and the "modified" column: shown means it FITS. It is
                    // allowed to be absent (a panel too narrow to afford it) and
                    // it is allowed to be short - it is not allowed to print
                    // three characters of a sixteen-character stamp.
                    bool dateOk = g.dateTextW <= 0 || g.dateTextW <= g.dateCellW + slack;
                    if (!inside || !usable || !dateOk || !statusOk) keysCheckBad++;
                    fprintf(stderr, "browsekeys: panel w=%.0f content=[%.0f,%.0f] "
                                    "filter=[%.0f,%.0f] menu_r=%.0f date=%.0f/%.0f "
                                    "status=%.0f/%.0f: %s\n",
                            g_rbForceW, g.x0, g.x1, g.filterL, g.filterR, g.menuR,
                            g.dateTextW, g.dateCellW, g.statusTextW, g.statusAvailW,
                            (inside && usable && dateOk && statusOk) ? "ok" : "FAIL");
                    fflush(stderr);
                }
                if (!hold && ++keyPhase >= 8) { keyPhase = 0; keyAct++; }
            } else if (++reproIdle > 20) {
                // KEY ROUTING. The Browse panel binds Down/Up/Left/Right/Home/
                // End for its rows and the main loop's shortcut table binds the
                // same six for stack and frame navigation. Neither claims key
                // ownership, so before the focus gate one Down BOTH stepped the
                // browse cursor and ran gotoStack(1) on the main view - an
                // image the user never navigated to (whose stored black/white
                // the old per-frame range mode then rewrote, before #321).
                // Both of the summary claims below rest on evidence one named
                // action collects ("blur", "popupcheck"). A --browse-keys list
                // that does not contain that action is not making the claim, so
                // it must not be JUDGED on it - without this, every overridden
                // list failed on two assertions about actions it never ran, and
                // the override was useful only for reading logs. Asked for by
                // the list rather than inferred from the counters: dropping
                // "blur" from the canned list then drops the claim visibly,
                // instead of turning it green by leaving no evidence.
                auto listHas = [&](const char* op) {
                    for (const auto& s2 : keyActs) if (s2 == op) return true;
                    return false;
                };
                int afterBlur = g_navKeyAtBlur < 0 ? -1 : g_navKeyGlobal - g_navKeyAtBlur;
                bool routeAsked = listHas("blur");
                bool routeOk = !routeAsked ||
                               (g_navKeyAtBlur == 0 && g_navKeyYieldAtBlur >= 6 &&
                                afterBlur >= 4);
                fprintf(stderr, "browsekeys: key routing: with the panel focused the "
                                "main view ran %d nav key(s) and stood down for %d; "
                                "after blur it ran %d more: %s\n",
                        g_navKeyAtBlur, g_navKeyYieldAtBlur, afterBlur,
                        !routeAsked ? "not asked for" : routeOk ? "ok" : "FAIL");
                // POPUP COLLISION. ImGui's OpenPopupEx closes whatever sits at
                // the current stack LEVEL when a different id opens there. The
                // RAW dialog used to be one-shot (its flag consumed the frame it
                // opened), so any competing root-level OpenPopup destroyed it for
                // good - and with rawDlg.forQueue set, the only code that clears
                // that flag lives inside the now-unreachable modal, so every
                // later Open Folder sat at "queued" until restart.
                bool popAsked = listHas("popupcheck");
                bool popOk = !popAsked ||
                             (g_popupCheck[0] == 1 && g_popupCheck[1] == 1 &&
                              (!rawDlg.forQueue || rawDlg.open));
                fprintf(stderr, "browsekeys: root popup collision: RAW dialog open "
                                "before the competing modal=%d, after=%d; forQueue "
                                "implies a live dialog=%d: %s\n",
                        g_popupCheck[0], g_popupCheck[1],
                        (!rawDlg.forQueue || rawDlg.open) ? 1 : 0,
                        !popAsked ? "not asked for" : popOk ? "ok" : "FAIL");
                // Nothing polled under this run. The suppression is asserted,
                // not assumed: it was silently cleared by the frame loop once
                // already, and a suppression that stops working looks exactly
                // like an intermittent chkproto failure on one CI runner.
                // rbMain() is the instance the keyboard run drives; a scripted
                // run opens no others.
                int polls = rbMain().pollsIssued;
                bool watchOff = app.watchPaused && polls == 0;
                fprintf(stderr, "browsekeys: watch suppressed for this run: "
                                "paused=%d polls=%d: %s\n",
                        app.watchPaused ? 1 : 0, polls, watchOff ? "ok" : "FAIL");
                keysOk = routeOk && popOk && watchOff && keysCheckBad == 0;
                fprintf(stderr, "browsekeys: %d action(s) through real frames, "
                                "no crash, %d panel check(s) failed: %s\n",
                        (int)keyActs.size(), keysCheckBad,
                        keysOk ? "ok" : "FAILED");
                fflush(stderr);
                break;
            }
        }
        // Exactly the frames whose time is kept below are the frames whose
        // panel coverage is counted: one flag, set either side of the one draw
        // this iteration makes, so the two can never come to describe different
        // sets of frames.
        g_benchMeasuring = benchFrames && !benchWarm;
        redrawNow();
        g_benchMeasuring = false;
        if (benchFrames && !benchWarm) {
            glFinish();               // include GPU work in the measurement
            benchMs.push_back((nowSec() - frameT0) * 1000.0);
            if (--benchLeft <= 0) break;
        }
    }
    if (benchFrames && !benchMs.empty()) {
        std::vector<double> s(benchMs.begin() + std::min<size_t>(5, benchMs.size() - 1), benchMs.end());
        std::sort(s.begin(), s.end());
        double sum = 0;
        for (double v : s) sum += v;
        fprintf(stderr,
                "bench: frames=%zu mean=%.2fms median=%.2fms p95=%.2fms max=%.2fms (%.0f fps median)\n",
                s.size(), sum / s.size(), s[s.size() / 2], s[(size_t)(s.size() * 0.95)],
                s.back(), 1000.0 / std::max(s[s.size() / 2], 1e-6));
    }
    // ---- and WHAT the frames above contain ---------------------------------
    // Printed for every bench run, right under the timings, because a frame
    // time is meaningless without the list of panels that frame drew - and
    // because the scope has to travel with the number wherever it is quoted.
    // The failure is hard: a panel the run OPENED but that never drew means the
    // number above is smaller than the thing it claims to measure, and a
    // benchmark that is quietly wrong is worse than one that is missing.
    int benchCovBad = 0;
    if (benchFrames) {
        std::string drew, missing;
        int nPanels = 0;
        for (const std::string& n : g_benchCovOrder) {
            const BenchPanelCov& c = g_benchCov[n];
            nPanels++;
            if (c.drew == c.open && c.drew > 0) {
                drew += (drew.empty() ? "" : ", ") + n;
            } else {
                char frac[48];
                snprintf(frac, sizeof frac, " (drew in %d of %d)", c.drew, c.open);
                missing += (missing.empty() ? "" : ", ") + n + frac;
                benchCovBad++;
            }
        }
        fprintf(stderr, "bench: panels measured over %zu benched frame(s): %s\n",
                benchMs.size(), drew.empty() ? "(none)" : drew.c_str());
        // A run that measured NOTHING must not report PASS. Without this, a
        // bench that never got past its warm-up - a fixture that would not
        // load, a picker that never accepted - prints a coverage line with an
        // empty list, finds no panel that failed to draw, and says PASS. "It
        // measured everything it opened" is true of a run that opened nothing,
        // and that is the exact shape of green-and-measuring-nothing this
        // assert exists to refuse.
        if (benchMs.empty() || nPanels == 0) {
            fprintf(stderr, "bench: NOTHING WAS MEASURED - %zu benched frame(s), "
                            "%d panel(s). The run never reached its measured "
                            "frames (fixture, picker or warm-up), so there is no "
                            "frame time here and no coverage to report.\n",
                    benchMs.size(), nPanels);
            benchCovBad++;
        }
        if (benchCovBad && nPanels) {
            fprintf(stderr, "bench: OPEN BUT NEVER DRAWN: %s\n", missing.c_str());
            fprintf(stderr,
                    "bench: the frame times above cover %d of the %d panel(s) this run "
                    "opened - ImGui::Begin returns false for a panel that is not "
                    "visible (an unselected dock TAB is the usual cause), so their "
                    "cost is not in the number.\n",
                    nPanels - benchCovBad, nPanels);
        }
        fprintf(stderr, "benchcov: %-64s %s\n",
                "every panel the bench opened drew in every benched frame",
                benchCovBad ? "FAIL" : "PASS");
        fflush(stderr);
    }
    if (benchTiles) {
        fprintf(stderr, "benchtiles: drawCanvas tiled %d pane(s) on the last frame "
                        "(canvas %.0f px; -1 = not tiled, 0 = refused as too narrow)\n",
                g_tilePanesDrawn, g_tileCanvasW);
        for (int i = 0; i < g_tilePanesDrawn && i < 16; i++)
            fprintf(stderr, "benchtiles: pane %d x0=%.2f w=%.2f\n",
                    i, g_tilePaneX0[i], g_tilePaneW[i]);
    }

    // it captures main's locals by reference, and teardown can still fire callbacks
    g_drawFrame = nullptr;
    // a selftest must not leave its scripted clicks in the user's session or
    // their preferences (the frameless ones return before ever getting here)
    if (g_browseKeys.empty()) {
        autosaveSession();            // also covers a normal quit
        // Only what the user changed in this run: a one-off --stack flag or
        // the gamma inside a --session must not quietly become the default.
        if (app.prefsDirty) savePrefs();
    }
    stopSequenceLoader();             // join the workers before tearing anything down
    stopFolderScan();                 // ...including the one walking a folder tree
    stopRemoteFetcher();
    stopMeasureWorker();
    stopRbWorker();
    stopWatchWorker();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(win);
    glfwTerminate();
    plugin_host::unloadAll();
    if (!g_browseKeys.empty() && !keysOk) {
        fprintf(stderr, "browsekeys: FAILED (the action list did not finish)\n");
        return 1;
    }
    // A bench that measured less than it opened exits non-zero: that is what
    // makes the coverage line an ASSERT rather than a remark nobody reads, and
    // it is what selftest.benchcov in CMakeLists.txt asks of it.
    return benchCovBad ? 1 : 0;
}
