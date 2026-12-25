#include "boards.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace kaidan::boards {

namespace fs = std::filesystem;
namespace {

constexpr const char* kHead = "KAIDAN-BOARD 1";
constexpr size_t kMaxFile = 32u << 20, kMaxCards = 400, kMaxSteps = 50000;

std::string Hex(const std::vector<uint8_t>& v) {
    static const char* d = "0123456789abcdef";
    if (v.empty()) return "-";
    std::string s; s.reserve(v.size() * 2);
    for (uint8_t b : v) { s.push_back(d[b >> 4]); s.push_back(d[b & 15]); }
    return s;
}
bool Unhex(const std::string& s, std::vector<uint8_t>& out) {
    out.clear();
    if (s == "-") return true;
    if (s.empty() || (s.size() & 1)) return false;
    auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    out.reserve(s.size() / 2);
    for (size_t i = 0; i < s.size(); i += 2) {
        const int a = nib(s[i]), b = nib(s[i + 1]);
        if (a < 0 || b < 0) return false;
        out.push_back((uint8_t)(a * 16 + b));
    }
    return true;
}
void Cards(std::ostream& o, const char* tag, int k, const std::vector<uint32_t>& v) {
    o << tag << ' ' << k;
    for (uint32_t c : v) o << ' ' << c;
    o << '\n';
}
bool Read(const fs::path& p, Board& b, bool steps) {
    std::error_code ec;
    const auto size = fs::file_size(p, ec);
    if (ec || size > kMaxFile) return false;
    std::ifstream f(p, std::ios::binary);
    std::string line;
    if (!f || !std::getline(f, line)) return false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line != kHead) return false;
    b = Board{};
    b.file = p.filename().string();
    b.name = p.stem().string();
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        std::istringstream in(line);
        std::string tag; in >> tag;
        if (tag == "step") {
            if (!steps) break;                                 // the rest is steps
            Step s; std::string ask, ans;
            in >> ask >> ans;
            if (!Unhex(ask, s.ask) || !Unhex(ans, s.ans) || s.ask.empty() || s.ans.empty() || b.steps.size() >= kMaxSteps) return false;
            unsigned con, loc, seq, pos, zone, code;
            if (in >> con >> loc >> seq >> pos >> zone >> code) {
                s.summon = true; s.con = (uint8_t)(con & 1); s.loc = (uint16_t)loc; s.seq = (uint16_t)seq; s.pos = (uint8_t)pos; s.zone = zone; s.code = code;
            }
            b.steps.push_back(std::move(s));
        }
        else if (tag == "date")  { std::string d, t; in >> d >> t; b.date = d + " " + t; }
        else if (tag == "seed")  in >> b.seed;
        else if (tag == "rules") { int none = 0; in >> b.lp >> b.hand >> none; b.no_opponent = none != 0; b.lp = std::clamp(b.lp, 1, 9999999); b.hand = std::clamp(b.hand, 0, 60); }
        else if (tag == "now")   in >> b.turn >> b.life[0] >> b.life[1];
        else if (tag == "end")   { b.digest += line.size() > 4 ? line.substr(4) : ""; b.digest += '\n'; }
        else if (tag == "dealt" || tag == "built" || tag == "shown") {
            int k = -1; in >> k;
            if (k < 0 || k >= (tag == "shown" ? 2 : 4)) return false;
            std::vector<uint32_t>& v = tag == "dealt" ? b.dealt[k] : tag == "built" ? b.built[k] : b.shown[k];
            v.clear();
            for (uint32_t c; in >> c; ) { if (v.size() >= kMaxCards) return false; v.push_back(c); }
        }
    }
    return true;
}

} // namespace

const char* Dir() { return "boards"; }

std::string CleanName(const std::string& in) {
    std::string out;
    for (char c : in) {
        const unsigned char u = (unsigned char)c;
        if (u < 0x20 || u == 0x7F || std::string("/\\:*?\"<>|").find(c) != std::string::npos) continue;
        out.push_back(u >= 0x80 ? '_' : c);
    }
    auto trim = [&] {
        while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
        size_t i = 0;
        while (i < out.size() && (out[i] == ' ' || out[i] == '.')) ++i;
        out.erase(0, i);
    };
    trim();
    if (out.size() > 48) { out.resize(48); trim(); }
    std::string up;
    for (char c : out) { if (c == '.') break; up.push_back(c >= 'a' && c <= 'z' ? (char)(c - 32) : c); }
    // Names Windows keeps for itself.
    if (up == "CON" || up == "PRN" || up == "AUX" || up == "NUL" || (up.size() == 4 && (up.compare(0, 3, "COM") == 0 || up.compare(0, 3, "LPT") == 0) && up[3] >= '1' && up[3] <= '9'))
        out = "Board " + out;
    return out;
}

std::vector<Board> List() {
    std::vector<Board> v;
    std::error_code ec;
    for (fs::directory_iterator it(Dir(), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2) || it->path().extension() != ".board") continue;
        Board b;
        if (Read(it->path(), b, false)) v.push_back(std::move(b));
    }
    std::sort(v.begin(), v.end(), [](const Board& a, const Board& b) { return a.date != b.date ? a.date > b.date : a.name < b.name; });
    return v;
}
bool Load(const std::string& file, Board& out) {
    const fs::path p(file);
    return p.extension() == ".board" && Read(fs::path(Dir()) / p.filename(), out, true);
}
bool Exists(const std::string& name) {
    std::error_code ec;
    const std::string n = CleanName(name);
    return !n.empty() && fs::exists(fs::path(Dir()) / (n + ".board"), ec);
}
bool Remove(const std::string& file) {
    const fs::path p(file);
    std::error_code ec;
    return p.extension() == ".board" && fs::remove(fs::path(Dir()) / p.filename(), ec);
}
bool Save(const Board& b, std::string* err) {
    auto fail = [&](const char* why) { if (err) *err = why; return false; };
    const std::string n = CleanName(b.name);
    if (n.empty()) return fail("Type a name for the board.");
    std::error_code ec;
    fs::create_directories(Dir(), ec);
    // Written beside it first, so a board that is there is never left half replaced.
    const fs::path to = fs::path(Dir()) / (n + ".board"), part = fs::path(Dir()) / (n + ".part");
    {
        std::ofstream o(part, std::ios::binary | std::ios::trunc);
        if (!o) return fail("The board could not be saved.");
        o << kHead << "\ndate " << b.date << "\nseed " << b.seed << "\nrules " << b.lp << ' ' << b.hand << ' ' << (b.no_opponent ? 1 : 0)
          << "\nnow " << b.turn << ' ' << b.life[0] << ' ' << b.life[1] << '\n';
        for (int k = 0; k < 2; ++k) Cards(o, "shown", k, b.shown[k]);
        for (int k = 0; k < 4; ++k) Cards(o, "dealt", k, b.dealt[k]);
        for (int k = 0; k < 4; ++k) Cards(o, "built", k, b.built[k]);
        std::istringstream d(b.digest);
        for (std::string line; std::getline(d, line); ) o << "end " << line << '\n';
        for (const Step& s : b.steps) {
            o << "step " << Hex(s.ask) << ' ' << Hex(s.ans);
            if (s.summon) o << ' ' << (int)s.con << ' ' << s.loc << ' ' << s.seq << ' ' << (int)s.pos << ' ' << s.zone << ' ' << s.code;
            o << '\n';
        }
        o.flush();
        if (!o) { o.close(); fs::remove(part, ec); return fail("The board could not be saved."); }
    }
    fs::rename(part, to, ec);
    if (ec) { fs::remove(part, ec); return fail("The board could not be saved."); }
    return true;
}

} // namespace kaidan::boards
