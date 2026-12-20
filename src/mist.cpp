#include "mist.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <sstream>

namespace zanzo::mist {

namespace {

std::string Trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

char Lower(char c) { return static_cast<char>(tolower(static_cast<unsigned char>(c))); }

std::string Lowered(std::string s) {
    for (char& c : s) c = Lower(c);
    return s;
}

// A character a file name of the folder may hold: printable ASCII but what Windows refuses (\ / : * ? " < > |; * and
// ? are a pattern's), and no control character. A file name with others is not one ghost_texture names.
bool NameChar(char c) {
    const auto u = static_cast<unsigned char>(c);
    return u >= 0x20 && u < 0x7F && !strchr("\\/:\"<>|", c);
}

// A file a pattern may name: an image ImportFileAsTexture2D reads (by its extension), not the .asi or its .ini.
bool Image(const std::string& file) {
    const size_t dot = file.find_last_of('.');
    if (dot == std::string::npos) return false;
    const std::string ext = Lowered(file.substr(dot + 1));
    return ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "bmp" || ext == "tga" || ext == "exr" ||
           ext == "hdr";
}

}  // namespace

std::vector<std::string> Items(const std::string& list, std::vector<std::string>& refused) {
    std::vector<std::string> out;
    refused.clear();
    std::istringstream in(list);
    for (std::string item; std::getline(in, item, ',');) {
        item = Trim(item);
        if (item.empty()) continue;
        const bool ok = item.size() <= 200 && std::all_of(item.begin(), item.end(), NameChar) && item != "." &&
                        item != ".." && item.back() != '.' && item.back() != ' ';
        (ok ? out : refused).push_back(item);
    }
    return out;
}

bool IsPattern(const std::string& item) { return item.find_first_of("*?") != std::string::npos; }

bool Matches(const std::string& name, const std::string& pattern) {
    // The classic greedy match with one backtrack point: the last '*' seen, and where in the name it took up to.
    size_t n = 0, p = 0, star = std::string::npos, mark = 0;
    while (n < name.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || Lower(pattern[p]) == Lower(name[n]))) {
            ++n;
            ++p;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = n;
        } else if (star != std::string::npos) {
            p = star + 1;
            n = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

std::vector<std::string> Expand(const std::vector<std::string>& items, const std::vector<std::string>& folder,
                                std::vector<std::string>& unmatched) {
    std::vector<std::string> out;
    unmatched.clear();
    auto add = [&out](const std::string& file) {
        const std::string key = Lowered(file);
        if (out.size() < kMaxTextures &&
            std::none_of(out.begin(), out.end(), [&key](const std::string& f) { return Lowered(f) == key; }))
            out.push_back(file);
    };
    for (const std::string& item : items) {
        if (!IsPattern(item)) {
            add(item);
            continue;
        }
        std::vector<std::string> matched;
        for (const std::string& f : folder)
            if (Image(f) && Matches(f, item)) matched.push_back(f);
        if (matched.empty()) unmatched.push_back(item);
        std::sort(matched.begin(), matched.end(),
                  [](const std::string& a, const std::string& b) { return Lowered(a) < Lowered(b); });
        for (const std::string& f : matched) add(f);
    }
    return out;
}

bool AllParams(const std::vector<std::string>& names) {
    return std::any_of(names.begin(), names.end(),
                       [](const std::string& n) { return n == "*" || Lowered(n) == "all"; });
}

bool PngSize(const unsigned char* head, size_t size, uint32_t& width, uint32_t& height) {
    static const unsigned char kSignature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    if (!head || size < 24 || memcmp(head, kSignature, 8) != 0 || memcmp(head + 12, "IHDR", 4) != 0) return false;
    auto big = [head](size_t at) {
        return (uint32_t{head[at]} << 24) | (uint32_t{head[at + 1]} << 16) | (uint32_t{head[at + 2]} << 8) |
               uint32_t{head[at + 3]};
    };
    width = big(16);
    height = big(20);
    return width > 0 && height > 0;
}

size_t FlipFrame(uint64_t tick, int frameTicks, size_t count) {
    if (count < 2) return 0;
    const uint64_t per = frameTicks > 1 ? static_cast<uint64_t>(frameTicks) : 1;
    return static_cast<size_t>((tick / per) % count);
}

float Scroll(uint64_t tick, float speed) {
    // In double: a float's 24 bits would lose the fraction once tick * speed is large (a long session).
    const double moved = static_cast<double>(tick) * static_cast<double>(speed);
    double offset = moved - std::floor(moved);
    if (!(offset >= 0 && offset < 1)) offset = 0;  // not finite, or 1 by rounding
    const auto f = static_cast<float>(offset);
    return f < 1.0F ? f : 0.0F;
}

}  // namespace zanzo::mist
