#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Black mist, step M2: the arithmetic of the mist put on the ghost, pure logic (no Windows, no game; its tests run on
// Linux too). Which files of the .asi's folder ghost_texture names (a name, or a pattern such as Zanzo_mist_flip_*.png
// for a flipbook, in the order of their names), how big a PNG is (its header), which flipbook image is shown at a
// frame, and how far a scrolled texture has moved.
namespace zanzo::mist {

// ghost_texture's items, in order: a file name in the .asi's folder, or a pattern of them (* any characters, ? one).
// What could reach out of the folder (a drive, a root, '..', a path separator) or holds a character a file name
// cannot is in `refused`, as written.
std::vector<std::string> Items(const std::string& list, std::vector<std::string>& refused);
// An item with * or ?: it names every file it matches.
bool IsPattern(const std::string& item);
// `name` matches `pattern` (* any run of characters, ? one), case ignored as Windows does for file names.
bool Matches(const std::string& name, const std::string& pattern);
// The files ghost_texture loads, in order: for each item, the file itself, or the names of `folder` (a listing of the
// .asi's folder) a pattern matches, images only (png, jpg, jpeg, bmp, tga, exr, hdr), sorted by name (case ignored);
// each file once, kMaxTextures at most. An item that is no pattern is kept even if the folder does not have it (its
// load says why it failed); a pattern that matches nothing is in `unmatched`.
inline constexpr size_t kMaxTextures = 64;
std::vector<std::string> Expand(const std::vector<std::string>& items, const std::vector<std::string>& folder,
                                std::vector<std::string>& unmatched);
// ghost_texture_params names every texture parameter of the base ("*" or "all" among its items, any case).
bool AllParams(const std::vector<std::string>& names);

// The width and height a PNG's first bytes give (its signature, then the IHDR chunk: 24 bytes are enough); false if
// they are not a PNG's.
bool PngSize(const unsigned char* head, size_t size, uint32_t& width, uint32_t& height);

// The flipbook image shown at frame `tick` of a side (its frames counted since the match began): each image for
// `frameTicks` frames (1 at least), the `count` images in a loop. 0 with no image or one.
size_t FlipFrame(uint64_t tick, int frameTicks, size_t count);
// A scrolled texture's offset at frame `tick`: `speed` (texture widths a frame) times the frames, its fractional part,
// in [0, 1) (a negative speed scrolls the other way, from 1 down). The offset wraps: a tileable texture shows no jump.
float Scroll(uint64_t tick, float speed);

}  // namespace zanzo::mist
