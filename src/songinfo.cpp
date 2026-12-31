#include "songinfo.h"
#include "library.h"
#include "util.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

using nlohmann::json;

static std::string str(const json& o, const char* k) { auto i = o.find(k); return i != o.end() && i->is_string() ? i->get<std::string>() : ""; }
static double num(const json& o, const char* k) { auto i = o.find(k); return i != o.end() && i->is_number() ? i->get<double>() : 0; }
static const json& list(const json& o, const char* k) { static const json none = json::array(); auto i = o.find(k); return i != o.end() && i->is_array() ? *i : none; }

std::string urlEncode(const std::string& s) {
    std::string o;
    char b[4];
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
        else { snprintf(b, sizeof b, "%%%02X", c); o += b; }
    }
    return o;
}

std::string withoutGuests(const std::string& t) {
    std::string l = lower(t);
    size_t cut = std::string::npos;
    for (const char* k : {"(feat", "[feat", "(ft", "[ft", "(with ", "[with ", "(prod", "[prod", " feat. ", " feat ", " ft. ", " ft ", " prod. ", " prod by "}) {
        size_t p = l.find(k);
        if (p != std::string::npos && p > 0) cut = std::min(cut, p);
    }
    if (cut == std::string::npos) return trim(t);
    // Keep what comes after a bracketed credit: "Song (feat. X) [Remix]"
    std::string rest;
    if (l[cut] == '(' || l[cut] == '[') { size_t e = t.find(t[cut] == '(' ? ')' : ']', cut); if (e != std::string::npos) rest = t.substr(e + 1); }
    return trim(trim(t.substr(0, cut)) + " " + trim(rest));
}

// "bleood x someone" -> "bleood"
static std::string firstArtist(const std::string& a) {
    std::string l = lower(a);
    size_t cut = std::string::npos;
    for (const char* k : {" x ", " & ", ", ", " feat", " ft", " and ", " / ", " + ", " vs"}) { size_t p = l.find(k); if (p != std::string::npos && p > 0) cut = std::min(cut, p); }
    return trim(a.substr(0, cut));
}

static std::string credit(const json& o) {
    std::string s;
    for (auto& c : list(o, "artist-credit")) s += (str(c, "name").empty() && c.contains("artist") ? str(c["artist"], "name") : str(c, "name")) + str(c, "joinphrase");
    return s;
}

static bool artistFits(const json& rec, const std::string& want) {
    std::string w = plainName(want), f = plainName(firstArtist(want));
    if (w.empty() || plainName(credit(rec)) == w) return !w.empty();
    for (auto& c : list(rec, "artist-credit")) {
        std::vector<std::string> names{str(c, "name")};
        if (c.contains("artist")) { names.push_back(str(c["artist"], "name")); for (auto& al : list(c["artist"], "aliases")) names.push_back(str(al, "name")); }
        for (auto& n : names) if (std::string p = plainName(n); !p.empty() && (p == w || p == f)) return true;
    }
    return false;
}

static int releaseScore(const json& r, const std::string& artist) {
    int s = 0;
    std::string st = lower(str(r, "status"));
    s += st == "official" ? 6 : st == "bootleg" || st == "pseudo-release" ? -20 : 0;
    json g = r.value("release-group", json::object());
    std::string t = lower(str(g, "primary-type"));
    s += t == "album" ? 5 : t == "ep" ? 4 : t == "single" ? 3 : 0;
    if (!list(g, "secondary-types").empty()) s -= 12; // compilations, live albums, DJ mixes
    std::string by = credit(r); // only given when it differs from the song's artist
    if (!by.empty() && !artistFits(r, artist)) s -= 12;
    if (str(r, "date").empty()) s -= 1;
    return s;
}

SongInfo pickSong(const json& answer, const std::string& artist, const std::string& title, double duration) {
    SongInfo out;
    std::string want = plainName(withoutGuests(title));
    if (!answer.is_object() || want.empty()) return out;
    double best = -1e9;
    for (auto& rec : list(answer, "recordings")) {
        if (!rec.is_object() || plainName(withoutGuests(str(rec, "title"))) != want || !artistFits(rec, artist)) continue;
        std::string note = " " + lower(str(rec, "disambiguation")) + " ", mine = lower(title);
        bool other = false; // a live take or remix that only says so in its note
        for (const char* k : {"live", "remix", "acoustic", "instrumental", "demo", "karaoke", "slowed", "sped up", "a cappella", "acapella"})
            other |= note.find(k) != std::string::npos && mine.find(k) == std::string::npos;
        if (other) continue;
        double len = num(rec, "length") / 1000, off = duration > 0 && len > 0 ? std::fabs(len - duration) : -1;
        if (off > 10) continue; // a different version; videos may have a few extra seconds
        double base = off < 0 ? -4 : off <= 3 ? 4 : 4 - off * 0.6;
        const json* rel = nullptr;
        int rs = -1000;
        for (auto& r : list(rec, "releases")) {
            int x = releaseScore(r, artist);
            // Same kind of release: the older one is the original
            if (x > rs || (x == rs && !str(r, "date").empty() && (str(*rel, "date").empty() || str(r, "date") < str(*rel, "date")))) { rs = x; rel = &r; }
        }
        if (!rel) rs = -8;
        double total = base + rs;
        std::string date = str(rec, "first-release-date");
        if (total < best || (total == best && !(date < out.date && !date.empty()))) continue;
        best = total;
        out = SongInfo{};
        out.found = true;
        out.title = str(rec, "title");
        out.artist = credit(rec);
        out.date = date;
        if (auto& c = list(rec, "artist-credit"); !c.empty() && c[0].contains("artist")) out.artistId = str(c[0]["artist"], "id");
        if (rel && rs > -6) { // otherwise it's only on compilations, which would be the wrong album
            out.album = str(*rel, "title");
            out.albumArtist = credit(*rel).empty() ? out.artist : credit(*rel);
            out.releaseId = str(*rel, "id");
            if (rel->contains("release-group")) out.groupId = str((*rel)["release-group"], "id");
            if (out.date.empty()) out.date = str(*rel, "date");
            if (auto& md = list(*rel, "media"); !md.empty()) {
                int total2 = (int)num(md[0], "track-count"), at = (int)num(md[0], "track-offset") + 1;
                if (md[0].contains("track-offset") && at > 0) out.track = std::to_string(at) + (total2 >= at ? "/" + std::to_string(total2) : "");
                if (num(*rel, "track-count") > total2 && num(md[0], "position") > 0) out.disc = std::to_string((int)num(md[0], "position"));
            }
        }
    }
    return out;
}

static long long nowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

json SongFinder::ask(const std::string& path, const std::filesystem::path& scratch, const std::atomic<bool>* cancel, std::string& problem) {
    std::lock_guard g(line);
    for (int tries = 0; tries < 4; tries++) {
        long long wait = lastMs + pauseMs * (tries ? 1 + tries * 2 : 1) - nowMs();
        for (; lastMs && wait > 0; wait -= 50) { if (cancel && *cancel) return {}; std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
        if (cancel && *cancel) return {};
        std::filesystem::path file = scratch / ("song-" + newUid() + ".json");
        problem = fetch(path, file, cancel);
        lastMs = nowMs();
        std::string text;
        std::error_code ec;
        bool ok = problem.empty() && readFile(file, text);
        std::filesystem::remove(file, ec);
        if (ok) return json::parse(text, nullptr, false);
        if (problem.find("503") == std::string::npos && problem.find("429") == std::string::npos) return {}; // only "busy" is worth another try
    }
    return {};
}

std::string SongFinder::genreOf(const std::string& kind, const std::string& id, const std::filesystem::path& scratch, const std::atomic<bool>* cancel) {
    if (id.empty()) return "";
    { std::lock_guard g(line); if (auto i = genres.find(id); i != genres.end()) return i->second; }
    std::string problem;
    json j = ask("https://musicbrainz.org/ws/2/" + kind + "/" + urlEncode(id) + "?inc=genres&fmt=json", scratch, cancel, problem);
    if (!j.is_object()) return "";
    std::string best;
    double votes = 0;
    for (auto& g : list(j, "genres")) if (num(g, "count") > votes) { votes = num(g, "count"); best = str(g, "name"); }
    bool start = true;
    for (char& c : best) { if (start && c >= 'a' && c <= 'z') c -= 32; start = c == ' ' || c == '-' || c == '/'; }
    std::lock_guard g(line);
    return genres[id] = best;
}

SongInfo SongFinder::find(const std::string& artist, const std::string& title, double duration, const std::filesystem::path& scratch,
                          const std::atomic<bool>* cancel, std::string& problem) {
    SongInfo s;
    std::string t = withoutGuests(title), first = firstArtist(artist);
    if (plainName(artist).empty() || plainName(t).empty()) return s;
    auto quote = [](const std::string& x) { std::string o = "\""; for (char c : x) { if (c == '"' || c == '\\') o += '\\'; o += c; } return o + "\""; };
    std::vector<std::string> who{artist};
    if (plainName(first) != plainName(artist)) who.push_back(first);
    for (auto& w : who) {
        json j = ask("https://musicbrainz.org/ws/2/recording?query=" + urlEncode("recording:" + quote(t) + " AND artist:" + quote(w)) + "&limit=50&fmt=json", scratch, cancel, problem);
        if (cancel && *cancel) return {};
        s = pickSong(j, artist, title, duration);
        if (s.found || !problem.empty()) break;
    }
    if (!s.found) return s;
    s.genre = genreOf("release-group", s.groupId, scratch, cancel);
    if (s.genre.empty()) s.genre = genreOf("artist", s.artistId, scratch, cancel);
    return s;
}

bool SongFinder::cover(const SongInfo& s, const std::filesystem::path& to, const std::atomic<bool>* cancel) {
    std::vector<std::string> from;
    if (!s.groupId.empty()) from.push_back("release-group/" + urlEncode(s.groupId));
    if (!s.releaseId.empty()) from.push_back("release/" + urlEncode(s.releaseId));
    std::error_code ec;
    for (auto& x : from)
        for (const char* size : {"/front-1200", "/front-500"})
            if (!(cancel && *cancel) && fetch("https://coverartarchive.org/" + x + size, to, cancel).empty() && std::filesystem::file_size(to, ec) > 1000) return true;
    std::filesystem::remove(to, ec);
    return false;
}
