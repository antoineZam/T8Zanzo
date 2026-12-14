#include "settings.h"

#include <windows.h>

#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

namespace zanzo::settings {

namespace {

Key Flag(const char* name, bool Settings::*m, const char* help, const char* section = nullptr) {
    Key k{name, help, section};
    k.flag = m;
    return k;
}

}  // namespace

const std::vector<Key>& Keys() {
    static const std::vector<Key> kKeys = {
        Flag("enabled", &Settings::enabled, "1 = on / 0 = the whole mod off"),
        Flag("log", &Settings::log,
             "1 = write Zanzo.log next to Zanzo.asi: what the mod finds in the game and what it decides, to\n"
             "understand a problem or report it / 0 = no log",
             "LOG"),
        Flag("log_moves", &Settings::logMoves, "with log = 1: every move change of both sides too"),
    };
    return kKeys;
}

namespace {

std::atomic<const Settings*> g_current{nullptr};
std::mutex g_mu;  // Load / ReloadIfChanged
std::wstring g_path;
FILETIME g_lastWrite{};
std::vector<const Settings*> g_all;  // every published copy, kept alive

std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

std::string Num(double x) {
    char b[32];
    snprintf(b, sizeof b, "%g", x);
    return b;
}

std::string ValueText(const Key& k, const Settings& s) {
    if (k.flag) return s.*k.flag ? "1" : "0";
    if (k.whole) return std::to_string(s.*k.whole);
    if (k.real) return Num(s.*k.real);
    return "";
}

// A number: clamped into [lo, hi]; a value that is not a number keeps `keep` (the value in force). What was changed
// or refused goes to `notes`.
double Number(const std::string& key, const std::string& v, double lo, double hi, double keep, bool integer,
              std::string& notes) {
    char* end;
    double x = integer ? static_cast<double>(strtol(v.c_str(), &end, 10)) : strtod(v.c_str(), &end);
    if (end == v.c_str() || !Trim(end).empty()) {
        notes += " " + key + " = " + v + ": not a number, " + Num(keep) + " kept;";
        return keep;
    }
    if (x < lo || x > hi) {
        double c = x < lo ? lo : hi;
        notes += " " + key + " = " + v + ": outside " + Num(lo) + "-" + Num(hi) + ", " + Num(c) + " used;";
        return c;
    }
    return x;
}

void Publish(Settings s) {
    const Settings* p = new Settings(std::move(s));
    g_all.push_back(p);
    g_current = p;
}

bool LastWrite(FILETIME& out) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(g_path.c_str(), GetFileExInfoStandard, &a)) return false;
    out = a.ftLastWriteTime;
    return true;
}

bool ReadText(std::string& text) {
    std::ifstream f(g_path.c_str(), std::ios::binary);
    if (!f) return false;
    std::ostringstream o;
    o << f.rdbuf();
    text = o.str();
    return true;
}

}  // namespace

std::string DefaultText() {
    const Settings d;
    std::ostringstream o;
    o << "; =====================================================================\n"
         ";  Zanzo.ini - settings of Zanzo.asi: an afterimage when an attack whiffs on your sidestep.\n"
         ";  Change a value and save: it applies in game at once (Zanzo.log says so).\n"
         ";  Delete this file to get the defaults back (it is written again at the next start).\n"
         "; =====================================================================\n";
    for (const Key& k : Keys()) {
        o << "\n";
        if (k.section) o << "; ---------------- " << k.section << " ----------------\n";
        std::istringstream help(k.help);
        std::string line;
        while (std::getline(help, line)) o << "; " << line << "\n";
        o << k.name << " = " << ValueText(k, d) << "\n";
    }
    return o.str();
}

Settings Parse(const std::string& text, const Settings& previous, std::string& notes) {
    Settings s;
    std::map<std::string, std::string> kv;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        size_t c = line.find_first_of(";#");
        if (c != std::string::npos) line.resize(c);
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        for (char& ch : k) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
        if (!k.empty()) kv[k] = v;
    }
    for (const auto& [key, value] : kv) {
        const Key* k = nullptr;
        for (const Key& c : Keys())
            if (key == c.name) k = &c;
        if (!k) {
            notes += " " + key + ": unknown key, ignored;";
            continue;
        }
        if (k->flag) s.*k->flag = Number(key, value, 0, 1, previous.*k->flag, true, notes) != 0;
        if (k->whole) s.*k->whole = static_cast<int>(Number(key, value, k->lo, k->hi, previous.*k->whole, true, notes));
        if (k->real) s.*k->real = static_cast<float>(Number(key, value, k->lo, k->hi, previous.*k->real, false, notes));
    }
    return s;
}

std::string Summary(const Settings& s) {
    std::string out = s.enabled ? "on" : "ALL OFF";
    for (const Key& k : Keys())
        if (std::string(k.name) != "enabled") out += "; " + std::string(k.name) + " " + ValueText(k, s);
    return out;
}

const Settings& Current() {
    const Settings* p = g_current.load();
    if (!p) {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!g_current.load()) Publish(Settings{});
        p = g_current.load();
    }
    return *p;
}

void Load(const std::wstring& path, std::string& report) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_path = path;
    std::string text, notes;
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::string def = DefaultText(), crlf;
        for (char c : def) {
            if (c == '\n') crlf += '\r';
            crlf += c;
        }
        std::ofstream f(path.c_str(), std::ios::binary);
        f << crlf;
        report = f ? "written with the defaults; " : "missing and cannot be written: defaults in force; ";
    }
    if (!ReadText(text)) {
        Publish(Settings{});
        report += "cannot be read: defaults in force: " + Summary(*g_current.load());
        return;
    }
    LastWrite(g_lastWrite);
    Publish(Parse(text, Settings{}, notes));
    report += "read: " + Summary(*g_current.load()) + (notes.empty() ? "" : " | NOT AS WRITTEN:" + notes);
}

bool ReloadIfChanged(std::string& report) {
    std::lock_guard<std::mutex> lock(g_mu);
    FILETIME now;
    if (g_path.empty() || !LastWrite(now) || CompareFileTime(&now, &g_lastWrite) == 0) return false;
    std::string text, notes;
    if (!ReadText(text)) return false;  // being written: next time
    g_lastWrite = now;
    Publish(Parse(text, *g_current.load(), notes));
    report = "re-read: " + Summary(*g_current.load()) + (notes.empty() ? "" : " | NOT AS WRITTEN:" + notes);
    return true;
}

}  // namespace zanzo::settings
