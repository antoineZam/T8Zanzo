// Checks the black mist's arithmetic (M2): ghost_texture's items (names and patterns kept, what could leave the .asi's
// folder refused), patterns matched as Windows matches file names (case ignored, * and ?), a flipbook's frames found in
// a listing of the folder in the order of their names, images only, each once, at most kMaxTextures; "*" and "all"
// among ghost_texture_params; a PNG's size from its header (anything else refused); the flipbook image shown at each
// frame (each for frameTicks frames, in a loop); the scroll offset (wrapped into [0, 1), either way, exact on a long
// session). No Windows: runs on Linux too.
#include <cmath>
#include <string>
#include <vector>

#include "../src/mist.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

int Run() {
    std::vector<std::string> refused;
    const std::vector<std::string> items = mist::Items(
        " Zanzo_mist.png , Zanzo_mist_flip_*.png,, ..\\x.png, C:\\x.png, /x.png, a/b.png, .., x.png. ,"
        " sub:x.png, \"q\".png",
        refused);
    Check(items == std::vector<std::string>{"Zanzo_mist.png", "Zanzo_mist_flip_*.png"} &&
              refused == std::vector<std::string>{"..\\x.png", "C:\\x.png", "/x.png", "a/b.png", "..", "x.png.",
                                                  "sub:x.png", "\"q\".png"},
          "items: a name and a pattern kept, trimmed, empty ones left out; a path, '..', a drive, a quote refused");
    Check(mist::Items("", refused).empty() && refused.empty(), "an empty list: no file, nothing refused");
    Check(mist::IsPattern("a*.png") && mist::IsPattern("a?.png") && !mist::IsPattern("a.png"), "patterns: * and ?");

    Check(mist::Matches("Zanzo_mist_flip_07.png", "zanzo_MIST_flip_*.PNG") && mist::Matches("a.png", "*") &&
              mist::Matches("a.png", "a.png") && mist::Matches("ab.png", "a?.png") &&
              !mist::Matches("a.png", "a?.png") && mist::Matches("abcabd.png", "*abd.png") &&
              mist::Matches("x", "**x*") && !mist::Matches("a.pn", "*.png") && !mist::Matches("b.png", "a*") &&
              mist::Matches("", "*") && !mist::Matches("", "?"),
          "matching: case ignored, * any run (backtracking), ? one character");

    const std::vector<std::string> folder = {"Zanzo.asi",
                                             "Zanzo.ini",
                                             "Zanzo_mist_flip_10.png",
                                             "Zanzo_mist_flip_02.png",
                                             "zanzo_mist_flip_01.PNG",
                                             "Zanzo_mist.png",
                                             "Zanzo_mist_flip_notes.txt",
                                             "Zanzo_test_checker.png"};
    std::vector<std::string> unmatched;
    std::vector<std::string> files = mist::Expand({"Zanzo_mist_flip_*"}, folder, unmatched);
    Check(files == std::vector<std::string>{"zanzo_mist_flip_01.PNG", "Zanzo_mist_flip_02.png",
                                            "Zanzo_mist_flip_10.png"} &&
              unmatched.empty(),
          "a flipbook's frames in the order of their names (case ignored), images only (no .txt)");
    files = mist::Expand({"Zanzo_mist.png", "*", "zanzo_MIST.png", "Missing.png", "Nothing_*.png"}, folder, unmatched);
    Check(
        files == std::vector<std::string>{"Zanzo_mist.png", "zanzo_mist_flip_01.PNG", "Zanzo_mist_flip_02.png",
                                          "Zanzo_mist_flip_10.png", "Zanzo_test_checker.png", "Missing.png"} &&
            unmatched == std::vector<std::string>{"Nothing_*.png"},
        "each file once (case ignored), * takes no .asi nor .ini, a name kept even if missing, an empty pattern said");
    std::vector<std::string> many;
    many.reserve(100);
    for (int i = 0; i < 100; ++i) many.push_back("f" + std::to_string(1000 + i) + ".png");
    Check(mist::Expand({"f*.png"}, many, unmatched).size() == mist::kMaxTextures, "at most kMaxTextures files");

    Check(mist::AllParams({"BaseTex", "*"}) && mist::AllParams({"ALL"}) && !mist::AllParams({"BaseTex", "Tall"}) &&
              !mist::AllParams({}),
          "ghost_texture_params: * or all (any case) names every texture parameter");

    // The first bytes of a 512 x 256 PNG: signature, IHDR length, "IHDR", width, height.
    const unsigned char png[24] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0, 0, 0, 13,
                                   'I',  'H', 'D', 'R', 0,    0,    2,    0,    0, 0, 1, 0};
    uint32_t w = 0, h = 0;
    Check(mist::PngSize(png, sizeof png, w, h) && w == 512 && h == 256, "a PNG's size from its header: 512 x 256");
    unsigned char jpeg[24] = {0xFF, 0xD8, 0xFF};
    Check(!mist::PngSize(jpeg, sizeof jpeg, w, h) && !mist::PngSize(png, 20, w, h) && !mist::PngSize(nullptr, 24, w, h),
          "no PNG, or too few bytes: no size");

    // The flipbook: 16 images, 3 frames each, in a loop.
    bool loop = true;
    for (uint64_t t = 0; t < 200; ++t) loop = loop && mist::FlipFrame(t, 3, 16) == (t / 3) % 16;
    Check(loop && mist::FlipFrame(47, 3, 16) == 15 && mist::FlipFrame(48, 3, 16) == 0,
          "flipbook: each image 3 frames, 15 then 0 again (a loop)");
    Check(mist::FlipFrame(5, 0, 4) == 1 && mist::FlipFrame(5, -2, 4) == 1 && mist::FlipFrame(99, 3, 1) == 0 &&
              mist::FlipFrame(99, 3, 0) == 0,
          "flipbook: under 1 frame an image is 1; one image or none: always the first");
    Check(mist::FlipFrame(uint64_t{1} << 40, 4, 16) == ((uint64_t{1} << 38) % 16), "flipbook: a long session");

    // The scroll: the fractional part of tick * speed, wrapped either way.
    Check(mist::Scroll(0, 0.01F) == 0 && std::fabs(mist::Scroll(25, 0.01F) - 0.25F) < 1e-6F &&
              std::fabs(mist::Scroll(150, 0.01F) - 0.5F) < 1e-6F,
          "scroll: 0.01 a frame, 0.25 at frame 25, 0.5 at frame 150 (wrapped)");
    Check(std::fabs(mist::Scroll(25, -0.01F) - 0.75F) < 1e-6F && mist::Scroll(7, 0) == 0,
          "scroll: a negative speed from 1 down, none at speed 0");
    bool inside = true;
    for (uint64_t t = 0; t < 5000; t += 7) {
        const float o = mist::Scroll(t, -0.0037F), p = mist::Scroll(t, 0.0123F);
        inside = inside && o >= 0 && o < 1 && p >= 0 && p < 1;
    }
    const uint64_t hours = uint64_t{60} * 60 * 60 * 10;  // 10 hours of frames
    Check(inside && std::fabs(mist::Scroll(hours + 25, 0.01F) - mist::Scroll(25, 0.01F)) < 1e-3F,
          "scroll: always in [0, 1), still exact after 10 hours");
    return testing::Verdict();
}

}  // namespace

#ifdef _WIN32
int wmain() { return Run(); }
#else
int main() { return Run(); }
#endif
