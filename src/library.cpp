#include "library.h"
#include "util.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <random>

using nlohmann::json;

static void to_json(json& j, const Format& f) { j = formatToJson(f); }
static void from_json(const json& j, Format& f) { f = formatFromJson(j); }

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(TagEdit, on, title, artist, album, albumArtist, genre, year, track, fileName, cover)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HistoryItem, key, url, title, result, format, audio, local, when)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Follow, uid, url, title, subdir, format, paused, baseline, lastCheck, total, fetched, error, seen)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SavedJob, uid, key, source, outDir, subdir, title, error, result, local, state, format, tags)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SavedCard, url, local, maxHeight, cutFrom, cutTo, tags)

// Reads a list, skipping entries that are damaged instead of losing all of them.
template <class T> static std::vector<T> readList(const json& j) {
    std::vector<T> out;
    if (j.is_array())
        for (auto& x : j) try { out.push_back(x.get<T>()); } catch (const std::exception&) {}
    return out;
}
static json readJson(const char* name) {
    std::string text;
    if (!readFile(dataDir() / name, text)) return json();
    json j = json::parse(text, nullptr, false);
    if (j.is_discarded()) { std::error_code ec; fs::rename(dataDir() / name, dataDir() / (std::string("broken-") + name), ec); return json(); }
    return j;
}
static std::string dump(const json& j) { return j.dump(1, ' ', false, json::error_handler_t::replace); }

Session loadSession() {
    Session s;
    json j = readJson("session.json");
    if (!j.is_object()) return s;
    s.jobs = readList<SavedJob>(j.value("jobs", json()));
    s.cards = readList<SavedCard>(j.value("cards", json()));
    s.follows = readList<Follow>(j.value("follows", json()));
    for (auto& x : s.jobs) sanitize(x.format);
    for (auto& x : s.follows) sanitize(x.format);
    std::erase_if(s.jobs, [](auto& x) { return x.source.empty() || x.uid.empty() || x.uid.find_first_not_of("0123456789abcdef") != std::string::npos; });
    std::erase_if(s.follows, [](auto& x) { return x.url.empty() || x.uid.empty(); });
    return s;
}
std::string sessionText(const Session& s) {
    json j;
    j["jobs"] = s.jobs; j["cards"] = s.cards; j["follows"] = s.follows;
    return dump(j);
}
std::vector<HistoryItem> loadHistory() { return readList<HistoryItem>(readJson("history.json")); }
std::string historyText(const std::vector<HistoryItem>& h) { return dump(json(h)); }
bool saveLibraryFile(const char* name, const std::string& text) { return writeFileAtomic(dataDir() / name, text); }

// ------------------------------------------------------------------- keys

std::string linkKey(const std::string& url) {
    size_t a = url.find("://");
    a = a == std::string::npos ? 0 : a + 3;
    size_t slash = url.find_first_of("/?#", a);
    std::string host = lower(url.substr(a, slash == std::string::npos ? std::string::npos : slash - a));
    std::string rest = slash == std::string::npos ? "" : url.substr(slash);
    std::string path = rest.substr(0, rest.find_first_of("?#"));
    while (!path.empty() && path.back() == '/') path.pop_back();
    if (host.find("youtu") != std::string::npos) {
        std::string id;
        if (host.find("youtu.be") != std::string::npos && path.size() > 1) id = path.substr(1);
        for (const char* p : {"/shorts/", "/live/", "/embed/", "/v/"}) if (path.rfind(p, 0) == 0) id = path.substr(std::string(p).size());
        for (const char* p : {"?v=", "&v="}) {
            size_t v = rest.find(p);
            if (id.empty() && v != std::string::npos) id = rest.substr(v + 3, rest.find_first_of("&#", v + 3) - v - 3);
        }
        id = id.substr(0, id.find('/'));
        if (!id.empty()) return "yt:" + id;
        return "yt" + rest;
    }
    if (host.rfind("www.", 0) == 0) host = host.substr(4);
    if (host == "m.soundcloud.com") host = "soundcloud.com";
    return host + lower(path);
}

std::string newUid() {
    static std::mt19937_64 rng(std::random_device{}() ^ (unsigned long long)std::chrono::steady_clock::now().time_since_epoch().count());
    char b[20];
    snprintf(b, sizeof b, "%012llx", (unsigned long long)(rng() & 0xffffffffffffull));
    return b;
}
long long nowSeconds() { return (long long)std::time(nullptr); }

std::string dateText(long long when) {
    std::time_t t = (std::time_t)when;
    std::tm* m = std::localtime(&t);
    static const char* mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    return m ? std::to_string(m->tm_mday) + " " + mon[m->tm_mon] + " " + std::to_string(m->tm_year + 1900) : "";
}
std::string agoText(long long when) {
    long long s = nowSeconds() - when;
    auto say = [](long long n, const char* u) { return std::to_string(n) + " " + u + (n == 1 ? "" : "s") + " ago"; };
    if (when <= 0) return "never";
    if (s < 90) return "just now";
    if (s < 5400) return say(s / 60, "minute");
    if (s < 129600) return say((s + 1800) / 3600, "hour");
    return say((s + 43200) / 86400, "day");
}

// ------------------------------------------------------------------ names

static std::string tidy(std::string s) { // single spaces, no loose ends
    std::string o;
    for (char c : s) if (!(c == ' ' && (o.empty() || o.back() == ' '))) o += c;
    while (!o.empty() && (o.back() == ' ' || o.back() == '-' || o.back() == '|')) o.pop_back();
    while (!o.empty() && (o[0] == ' ' || o[0] == '|')) o.erase(0, 1);
    return o;
}

static bool isJunk(std::string x) {
    x = " " + lower(x) + " ";
    for (char& c : x) if (c == '/' || c == '.' || c == '-' || c == '_' || c == ',' || c == '!') c = ' ';
    // Parts that change what the recording is are never junk.
    for (const char* k : {" remix ", " mix ", " live ", " feat ", " ft ", " with ", " cover ", " acoustic ", " instrumental ", " edit ", " version ", " vip ", " flip ", " bootleg ", " sped ", " slowed ", " part ", " prod "})
        if (x.find(k) != std::string::npos) return false;
    for (const char* k : {" official ", " lyrics ", " lyric ", " visualizer ", " visualiser ", " music video ", " free download ", " free dl ", " free ", " out now ", " premiere ", " hd ", " hq ", " 4k ", " uhd ", " 1080p ", " 60fps ", " m v ", " mv ", " audio ", " video ", " high quality ", " with lyrics "})
        if (x.find(k) != std::string::npos) return true;
    return false;
}

std::string stripJunk(const std::string& in) {
    std::string s = in;
    // Bracketed notes, in plain brackets or the wide ones yt-dlp and Japanese titles use
    const std::pair<std::string, std::string> br[] = {{"(", ")"}, {"[", "]"}, {"{", "}"}, {"【", "】"}, {"（", "）"}};
    for (auto& [open, close] : br)
        for (size_t p = 0; (p = s.find(open, p)) != std::string::npos;) {
            size_t q = s.find(close, p + open.size());
            if (q == std::string::npos) break;
            if (isJunk(s.substr(p + open.size(), q - p - open.size()))) s.erase(p, q + close.size() - p);
            else p = q;
        }
    // "Song | Official Video"
    for (const std::string bar : {" | ", " ｜ ", " // "})
        for (size_t p; (p = s.rfind(bar)) != std::string::npos && isJunk(s.substr(p + bar.size()));) s.erase(p);
    s = tidy(s);
    return s.empty() ? tidy(in) : s;
}

// Lower-case letters and digits only, accents removed: "Beyoncé" and "BEYONCE" compare equal, so do "Mono Kid" and "monokid".
std::string plainName(const std::string& s) {
    static const char* base = // U+00C0 to U+017F
        "aaaaaaaceeeeiiiidnooooo*ouuuuytsaaaaaaaceeeeiiiidnooooo*ouuuuyty"
        "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllllllln"
        "nnnnnnnnooooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
    std::string o, l = lower(s);
    for (size_t i = 0; i < l.size(); i++) {
        unsigned char c = (unsigned char)l[i], d = i + 1 < l.size() ? (unsigned char)l[i + 1] : 0;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) o += (char)c;
        else if (c == '$') o += 's';
        else if (c >= 0xC3 && c <= 0xC5 && d) { char x = base[(c - 0xC3) * 64 + (d - 0x80)]; if (x != '*') o += x; i++; }
        else if (c == 0xC2 && d) i++;                                  // signs like ©
        else if (c == 0xE2 && d >= 0x80 && d <= 0x81) i += 2;          // curly quotes, dashes, dots
        else if (c >= 0x80) o += (char)c;                              // other alphabets stay as they are
    }
    return o;
}
static bool sameName(const std::string& a, const std::string& b, bool loose) {
    std::string x = plainName(a), y = plainName(b);
    if (x.empty() || y.empty()) return false;
    return x == y || (loose && x.size() >= 3 && y.size() >= 3 && (x.rfind(y, 0) == 0 || y.rfind(x, 0) == 0)); // "bleood" and "bleoodmusic"
}

// Works like Web Scrobbler: the first separator found splits artist from song. Separators that are
// also ordinary punctuation only count when what's before them really is the uploader.
CleanName splitName(const std::string& title, const std::string& uploader) {
    static const std::vector<std::string> sure = {" -- ", "--", " ~ ", " - ", " – ", " — ", " // ", " ⧸⧸ ", " -", " –", " —", "- ", "– ", "— "};
    static const std::vector<std::string> maybe = {":", "：", "|", "｜", "/", "⧸", "~", "-", "–", "—"};
    std::string t = tidy(title), up = tidy(uploader);
    for (const std::string end : {" - Topic", "VEVO"})
        if (up.size() > end.size() && up.compare(up.size() - end.size(), end.size(), end) == 0) up = tidy(up.substr(0, up.size() - end.size()));
    // "03 - Song": a track number is not an artist
    size_t num = t.find_first_not_of("0123456789");
    if (num != std::string::npos && num > 0 && num <= 2 && t.compare(num, 3, " - ") == 0 && plainName(up) != t.substr(0, num)) t = tidy(t.substr(num + 3));
    auto cut = [&](const std::string& sep, CleanName& c) {
        size_t p = t.find(sep);
        if (p == std::string::npos || p == 0) return false;
        c.artist = tidy(t.substr(0, p));
        c.title = tidy(t.substr(p + sep.size()));
        return !plainName(c.artist).empty() && !plainName(c.title).empty();
    };
    CleanName c;
    for (auto& sep : sure)
        if (cut(sep, c)) {
            if (sameName(c.title, up, false) && !sameName(c.artist, up, false)) std::swap(c.artist, c.title); // "Song - Artist"
            return c;
        }
    for (auto& sep : maybe) if (cut(sep, c) && sameName(c.artist, up, true)) return c;
    return {up, t};
}

CleanName cleanName(const std::string& title, const std::string& uploader) { return splitName(stripJunk(title), uploader); }

std::string safeFileName(std::string s) {
    static const std::pair<char, const char*> swap[] = {{'<', "＜"}, {'>', "＞"}, {':', "："}, {'"', "＂"}, {'/', "⧸"}, {'\\', "⧹"}, {'|', "｜"}, {'?', "？"}, {'*', "＊"}};
    std::string o;
    for (char c : s) {
        if ((unsigned char)c < 32) continue;
        const char* r = nullptr;
        for (auto& [k, v] : swap) if (k == c) r = v;
        if (r) o += r; else o += c;
    }
    if (o.size() > 180) { size_t n = 180; while (n && ((unsigned char)o[n] & 0xC0) == 0x80) n--; o.resize(n); }
    while (!o.empty() && (o.back() == ' ' || o.back() == '.')) o.pop_back();
    while (!o.empty() && o[0] == ' ') o.erase(0, 1);
    std::string base = lower(o.substr(0, o.find('.')));
    for (const char* bad : {"con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "lpt1", "lpt2", "lpt3"}) if (base == bad) o = "_" + o;
    return o;
}

// ----------------------------------------------------------------- covers

std::string pictureBlock(const std::string& img, const std::string& mime, int w, int h) {
    std::string b;
    auto u32 = [&](size_t v) { for (int i = 3; i >= 0; i--) b += char(v >> (i * 8) & 255); };
    u32(3); // front cover
    u32(mime.size()); b += mime;
    u32(0);
    u32((size_t)w); u32((size_t)h); u32(24); u32(0);
    u32(img.size()); b += img;
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    o.reserve(b.size() * 4 / 3 + 4);
    for (size_t i = 0; i < b.size(); i += 3) {
        unsigned v = (unsigned char)b[i] << 16 | (i + 1 < b.size() ? (unsigned char)b[i + 1] << 8 : 0) | (i + 2 < b.size() ? (unsigned char)b[i + 2] : 0);
        o += t[v >> 18]; o += t[v >> 12 & 63];
        o += i + 1 < b.size() ? t[v >> 6 & 63] : '=';
        o += i + 2 < b.size() ? t[v & 63] : '=';
    }
    return o;
}

std::string metadataFile(const std::map<std::string, std::string>& tags) {
    std::string o = ";FFMETADATA1\n";
    auto esc = [&](const std::string& s) { for (char c : s) { if (c == '=' || c == ';' || c == '#' || c == '\\' || c == '\n') o += '\\'; if (c != '\r') o += c; } };
    for (auto& [k, v] : tags) { if (v.empty()) continue; esc(k); o += '='; esc(v); o += '\n'; }
    return o;
}
