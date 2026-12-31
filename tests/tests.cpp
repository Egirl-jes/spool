// Runs without a network. Uses real yt-dlp/ffmpeg on local media when SPOOL_MEDIA_URL and SPOOL_MEDIA_FILE are set.
#include "../src/engine.h"
#include "miniz.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>

static int bad = 0, good = 0;
#define CHECK(x) do { if (x) good++; else { bad++; printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
static bool has(const std::vector<std::string>& a, const std::string& k, const std::string& v = "\1") {
    for (size_t i = 0; i < a.size(); i++) if (a[i] == k && (v == "\1" || (i + 1 < a.size() && a[i + 1] == v))) return true;
    return false;
}

static void links() {
    auto l = extractLinks("yo https://youtu.be/abc123?t=5, www.youtube.com/watch?v=xyz\nhttps://soundcloud.com/a/b (https://on.soundcloud.com/q)");
    CHECK(l.size() == 4 && l[0] == "https://youtu.be/abc123?t=5" && l[1] == "https://www.youtube.com/watch?v=xyz");
    CHECK(extractLinks("https://evil.com/youtube.com https://youtube.com.evil.com/x https://notyoutube.com/x https://youtube.com@evil.com/x https://youtube.com").empty());
    CHECK(extractLinks("--exec=calc file:///c:/x").empty());
    CHECK(extractLinks("https://youtu.be/a https://youtu.be/a").size() == 1);
    CHECK(extractLinks("https://youtu.be/ahttps://soundcloud.com/x/yhttps://youtu.be/b").size() == 3);
}
static void times() {
    double t;
    CHECK(parseTime("1:23", t) && t == 83);
    CHECK(parseTime("1:02:03.5", t) && t == 3723.5);
    CHECK(!parseTime("", t) && !parseTime("abc", t) && !parseTime("1:", t) && !parseTime("1:2:3:4", t) && !parseTime("-5", t));
    CHECK(fmtTime(3723) == "1:02:03" && fmtTime(59) == "0:59");
}
static void args() {
    Settings s; Tools t{"y", "/b/ffmpeg", "/b/ffprobe", "/b/deno"};
    Format f; f.maxHeight = 1080; f.maxFps = 60;
    auto a = ytdlpArgs(f, s, t, "/w", "https://youtu.be/x");
    CHECK(has(a, "-S", "res:1080,fps:60,vcodec:h264,acodec:aac") && a[a.size() - 2] == "--" && has(a, "--merge-output-format", "mkv") && has(a, "--js-runtimes", "deno:/b/deno"));
    f.compat = false;
    a = ytdlpArgs(f, s, t, "/w", "https://youtu.be/x");
    CHECK(has(a, "-S", "res:1080,fps:60,acodec:aac") && has(a, "--remux-video", "mp4"));
    f = Format{}; f.audioOnly = true; f.bitrate = 192;
    a = ytdlpArgs(f, s, t, "/w", "u");
    CHECK(has(a, "--audio-format", "mp3") && has(a, "--audio-quality", "192K") && !needsOwnPass(f));
    f.normalize = true;
    a = ytdlpArgs(f, s, t, "/w", "u");
    CHECK(needsOwnPass(f) && has(a, "--audio-format", "flac") && !has(a, "--embed-thumbnail"));
    f = Format{}; f.container = "webm";
    CHECK(!has(ytdlpArgs(f, s, t, "/w", "u"), "--embed-thumbnail"));
}
static void lookup() {
    LinkCard c;
    parseLookup(nlohmann::json::parse(R"({"title":"T","uploader":"U","duration":100,"formats":[
      {"format_note":"storyboard","vcodec":"none","acodec":"none","ext":"mhtml"},
      {"vcodec":"none","acodec":"opus","abr":130,"filesize":1000},
      {"vcodec":"avc1","acodec":"none","width":1920,"height":1080,"fps":30,"tbr":4000,"filesize":5000,"format_note":"1080p"},
      {"vcodec":"vp9","acodec":"none","width":1920,"height":1080,"fps":60,"tbr":3000,"filesize":4000,"format_note":"1080p60"},
      {"vcodec":"vp9.2","acodec":"none","width":3840,"height":1600,"fps":60,"tbr":20000,"filesize":90000,"format_note":"2160p60 HDR","dynamic_range":"HDR10"}]})"), c);
    CHECK(c.qualities.size() == 2 && c.qualities[0].label == "2160p60" && c.qualities[0].hdr && c.qualities[0].bytes == 91000);
    CHECK(c.qualities[1].label == "1080p60" && c.audioInfo == "Opus, 130 kbps");
    LinkCard p;
    parseLookup(nlohmann::json::parse(R"({"_type":"playlist","title":"L","entries":[{"url":"https://www.youtube.com/watch?v=1","title":"a"},{"url":"https://evil.com/x"},{"url":"https://soundcloud.com/a/song-name"},null]})"), p);
    CHECK(p.isList && p.entries.size() == 2 && p.entries[1].title == "song-name");
}
static void updates() {
    CHECK(newerVersion("1.10.0", "1.9.3") && newerVersion("1.2.1", "1.2") && !newerVersion("1.2.0", "1.2") && !newerVersion("1.1.9", "1.2.0"));
    std::string v, h, sha(64, 'a');
    CHECK(parseUpdateFile("1.2.34 " + sha + "\r\n", v, h) && v == "1.2.34" && h == sha);
    CHECK(!parseUpdateFile("", v, h) && !parseUpdateFile("<html> not found", v, h) && !parseUpdateFile("1.2.3 abc", v, h));
}
static void names() {
    auto is = [](const char* raw, const char* up, const char* artist, const char* title) {
        CleanName c = cleanName(raw, up);
        if (c.artist == artist && c.title == title) return true;
        printf("  got '%s' / '%s' from '%s'\n", c.artist.c_str(), c.title.c_str(), raw);
        return false;
    };
    CHECK(is("Mono Kid - Rooftop (Official Video)", "MonoKidVEVO", "Mono Kid", "Rooftop"));
    CHECK(is("Rooftop [Official Music Video] [4K]", "Mono Kid - Topic", "Mono Kid", "Rooftop"));
    CHECK(is("Mono Kid – Rooftop (feat. Ana) (Lyrics)", "x", "Mono Kid", "Rooftop (feat. Ana)"));
    CHECK(is("Rooftop (Night Remix) [FREE DOWNLOAD]", "DJ Z", "DJ Z", "Rooftop (Night Remix)"));
    CHECK(is("Rooftop (Live at Red Rocks)", "Mono Kid", "Mono Kid", "Rooftop (Live at Red Rocks)"));
    CHECK(is("Mono Kid - Rooftop | Official Audio", "x", "Mono Kid", "Rooftop"));
    CHECK(is("A-Side", "B", "B", "A-Side") && is("(Official Video)", "B", "B", "(Official Video)") && is("", "", "", ""));
    CHECK(is("夜の歌【Official Video】", "歌手", "歌手", "夜の歌"));
    CHECK(is("bleood - pperfect", "bleood", "bleood", "pperfect") && is("bleood - pperfect", "someone else", "bleood", "pperfect"));
    CHECK(is("bleood -pperfect", "x", "bleood", "pperfect") && is("bleood -- pperfect", "x", "bleood", "pperfect") && is("bleood ~ pperfect", "x", "bleood", "pperfect") && is("bleood — pperfect", "x", "bleood", "pperfect"));
    CHECK(is("bleood: pperfect", "Bleood Music", "bleood", "pperfect") && is("bleood | pperfect", "bleood", "bleood", "pperfect") && is("bleood-pperfect", "bleood", "bleood", "pperfect"));
    CHECK(is("pperfect - bleood", "bleood", "bleood", "pperfect") && is("bleood - pperfect - slowed", "x", "bleood", "pperfect - slowed"));
    CHECK(is("Interlude: Dawn", "bleood", "bleood", "Interlude: Dawn") && is("Day/Night", "bleood", "bleood", "Day/Night") && is("03 - pperfect", "bleood", "bleood", "pperfect") && is("03 - bleood - pperfect", "x", "bleood", "pperfect"));
    CHECK(is("bleood -", "bleood", "bleood", "bleood") && is("pperfect", "bleood", "bleood", "pperfect") && is("311 - Amber", "x", "311", "Amber"));
    CHECK(safeFileName("AC/DC: Live?.") == "AC⧸DC： Live？" && safeFileName("con") == "_con" && safeFileName("..") == "" && safeFileName("a\nb") == "ab");
    CHECK(linkKey("https://youtu.be/AbC?t=5") == "yt:AbC" && linkKey("https://www.youtube.com/watch?list=x&v=AbC&t=1") == "yt:AbC" && linkKey("https://youtube.com/shorts/AbC") == "yt:AbC");
    CHECK(linkKey("https://m.soundcloud.com/A/b/?utm=1") == linkKey("https://soundcloud.com/a/B") && linkKey("https://www.youtube.com/playlist?list=PL1") != linkKey("https://www.youtube.com/playlist?list=PL2"));
    CHECK(pictureBlock("abc", "image/png", 1, 1).size() % 4 == 0 && metadataFile({{"title", "a=b;c"}}) == ";FFMETADATA1\ntitle=a\\=b\\;c\n");
}
static const char* kLucky = R"j({"recordings":[
 {"id":"r0","title":"Get Lucky","length":%d,"artist-credit":[{"name":"Tribute Band","artist":{"id":"x","name":"Tribute Band"}}],"releases":[{"id":"a","title":"Hits","status":"Official"}]},
 {"id":"r1","title":"Get Lucky","length":%d,"disambiguation":"live","artist-credit":[{"name":"Daft Punk","artist":{"id":"dp","name":"Daft Punk"}}],"releases":[{"id":"b","title":"Live","status":"Official"}]},
 {"id":"r2","title":"Get Lucky (feat. Pharrell Williams)","length":%d,"first-release-date":"2013-04-19","artist-credit":[{"name":"Daft Punk","joinphrase":" feat. ","artist":{"id":"dp","name":"Daft Punk"}},{"name":"Pharrell Williams","artist":{"id":"pw","name":"Pharrell Williams"}}],"releases":[
   {"id":"c","title":"Now 85","status":"Official","date":"2013-04-01","artist-credit":[{"name":"Various Artists","artist":{"id":"va","name":"Various Artists"}}],"release-group":{"id":"g1","primary-type":"Album","secondary-types":["Compilation"]},"media":[{"position":1,"track-count":20,"track-offset":2}]},
   {"id":"d","title":"Get Lucky","status":"Official","date":"2013-04-19","release-group":{"id":"g2","primary-type":"Single"},"media":[{"position":1,"track-count":1,"track-offset":0}]},
   {"id":"e2","title":"Random Access Memories (10th)","status":"Official","date":"2023-05-12","release-group":{"id":"g3","primary-type":"Album"},"track-count":13,"media":[{"position":1,"track-count":13,"track-offset":7}]},
   {"id":"e","title":"Random Access Memories","status":"Official","date":"2013-05-17","artist-credit":[{"name":"Daft Punk","artist":{"id":"dp","name":"Daft Punk"}}],"release-group":{"id":"g3","primary-type":"Album"},"track-count":13,"media":[{"position":1,"track-count":13,"track-offset":7}]}]}]})j";
static std::string lucky(int ms) { char b[6000]; snprintf(b, sizeof b, kLucky, ms, ms, ms); return b; }

static void songs() {
    auto j = nlohmann::json::parse(lucky(369000));
    SongInfo s = pickSong(j, "Daft Punk", "Get Lucky", 367);
    CHECK(s.found && s.album == "Random Access Memories" && s.track == "8/13" && s.date == "2013-04-19" && s.artist == "Daft Punk feat. Pharrell Williams" && s.albumArtist == "Daft Punk" && s.disc.empty() && s.groupId == "g3");
    CHECK(pickSong(j, "DAFT PUNK", "get lucky (ft. Pharrell)", 0).found && pickSong(j, "Daft Punk x Someone", "Get Lucky", 369).found);
    CHECK(!pickSong(j, "Daft Punk", "Get Lucky", 248).found);           // another version
    CHECK(!pickSong(j, "Daft Punk", "Get Lucky (slowed)", 369).found && !pickSong(j, "Daft Punk", "Lucky", 369).found && !pickSong(j, "bleood", "Get Lucky", 369).found);
    CHECK(!pickSong(nlohmann::json(), "a", "b", 1).found && !pickSong(nlohmann::json::parse(R"({"recordings":[5,{"title":3}]})"), "a", "b", 1).found);
    CHECK(plainName("Beyoncé") == "beyonce" && plainName("BEYONCÉ") == "beyonce" && plainName("Sigur Rós") == "sigurros" && plainName("A$AP Rocky") == "asaprocky" && plainName("Don’t Stop…") == "dontstop" && plainName("Żabson Łódź") == "zabsonlodz" && plainName("ß") == "s" && plainName("夜") == "夜");
    CHECK(withoutGuests("Song (feat. X) [Night Remix]") == "Song [Night Remix]" && withoutGuests("Song ft. X") == "Song" && withoutGuests("Feat") == "Feat");
    CHECK(urlEncode("a b&\"é") == "a%20b%26%22%C3%A9");
    SongFinder f;
    f.pauseMs = 5;
    int asked = 0;
    std::vector<std::string> urls;
    f.fetch = [&](const std::string& url, const fs::path& to, const std::atomic<bool>*) -> std::string {
        urls.push_back(url);
        if (asked++ == 0) return "server answered 503"; // busy once
        writeFileAtomic(to, url.find("/recording") != std::string::npos ? lucky(369000) : url.find("release-group") != std::string::npos ? R"({"genres":[]})" : R"({"genres":[{"name":"house","count":3},{"name":"nu-disco","count":9}]})");
        return "";
    };
    std::string problem;
    s = f.find("Daft Punk", "Get Lucky", 369, dataDir(), nullptr, problem);
    CHECK(s.found && s.genre == "Nu-Disco" && asked == 4 && urls[0].find("recording%3A%22Get%20Lucky%22%20AND%20artist%3A%22Daft%20Punk%22") != std::string::npos);
    f.find("Daft Punk", "Get Lucky", 369, dataDir(), nullptr, problem);
    CHECK(asked == 5); // genres are remembered
    f.fetch = [](auto&, auto&, auto*) { return std::string("no network"); };
    CHECK(!f.find("Daft Punk", "Get Lucky", 369, dataDir(), nullptr, problem).found && problem == "no network");
}
static void library() {
    Session s;
    SavedJob j; j.uid = "00ff"; j.source = "https://youtu.be/a"; j.format.bitrate = 192; j.tags.on = true; j.tags.title = "Zoë";
    SavedJob evil = j; evil.uid = "../../x";
    Follow f; f.uid = "1"; f.url = "u"; f.seen = {"yt:a", "yt:b"};
    s.jobs = {j, evil}; s.follows = {f}; s.cards = {{"https://youtu.be/c", false, 720, 1.5, 9, {}}};
    CHECK(saveLibraryFile("session.json", sessionText(s)));
    Session r = loadSession();
    CHECK(r.jobs.size() == 1 && r.jobs[0].tags.title == "Zoë" && r.jobs[0].format.bitrate == 192 && r.follows[0].seen.size() == 2 && r.cards[0].cutTo == 9);
    writeFileAtomic(dataDir() / "session.json", R"({"jobs":[{"uid":5},{"uid":"ab","source":"x"}],"cards":"no"})");
    CHECK(loadSession().jobs.size() == 1);
    writeFileAtomic(dataDir() / "session.json", "{oops");
    CHECK(loadSession().jobs.empty() && fs::exists(dataDir() / "broken-session.json"));
    std::error_code ec;
    fs::remove(dataDir() / "session.json", ec); fs::remove(dataDir() / "history.json", ec);
}
static void soundOnly() {
    LinkCard c; c.url = "https://soundcloud.com/a/b"; c.state = LinkCard::Ready;
    Format f;
    CHECK(c.fit(f).audioOnly && soundOnlySite("https://on.soundcloud.com/x") && !soundOnlySite("https://youtu.be/x"));
    c.url = "https://youtu.be/x"; c.qualities.push_back({}); c.maxHeight = 720;
    CHECK(!c.fit(f).audioOnly && c.fit(f).maxHeight == 720);
}
static void settings() {
    Theme t = builtInThemes()[1], u = builtInThemes()[0];
    CHECK(themeFromText(themeToText(t), u) && u.name == t.name && std::fabs(u.accent.g - t.accent.g) < 1e-4);
    CHECK(!themeFromText("hello", u) && !themeFromText("{}", u) && !themeFromText(R"({"bg":3,"accent":"x"})", u));
    Settings s = loadSettings();
    s.appTitle = "Zoë 🎧"; s.format.bitrate = 9999;
    CHECK(saveSettings(s));
    Settings r = loadSettings();
    CHECK(r.appTitle == "Zoë 🎧" && r.format.bitrate == 320 && r.presets.size() == s.presets.size());
    // A file from the first version keeps the user's colours and gains the new fields.
    writeFileAtomic(dataDir() / "settings.json", R"({"appTitle":"Mine","menuPosition":0,"winW":1180,"winH":780,"format":{"encoder":"cpu"},"theme":{"name":"x","rounding":2,"fontSize":17,"control":{"r":0.5,"g":0.25,"b":0}}})");
    r = loadSettings();
    CHECK(r.appTitle == "Mine" && r.menuPosition == 2 && r.winW == 960 && r.format.encoder == "auto" && r.format.compat);
    CHECK(r.theme.field.r == 0.5f && r.theme.roundControls == 1.5f && r.theme.fontSize == 16 && r.otherTheme.style == 1);
    writeFileAtomic(dataDir() / "settings.json", "{broken");
    CHECK(loadSettings().appTitle == "Spool");
}

static MediaInfo probeFile(Engine& e, const std::string& p) {
    std::string out;
    runProcess({S(e.tools.ffprobe), "-v", "error", "-show_streams", "-show_format", "-of", "json", "-i", p}, [&](const std::string& s, bool er) { if (!er) out += s; });
    return parseProbe(out);
}

static void media(const std::string& url, const std::string& file) {
    Settings s = loadSettings();
    fs::path root = dataDir() / "out dir é";
    std::error_code ec;
    fs::remove_all(root, ec);
    s.findTags = false; // no network in the tests
    s.audioDir = S(root / "a"); s.videoDir = S(root / "v"); s.parallelJobs = 4;
    Engine e(s);
    CHECK(e.tools.ready());
    if (!e.tools.ready()) return;
    struct Case { const char* name; int local; // 0 single file, 1 local, 2 page with cover, 3 stream with many qualities
        std::function<void(Format&)> set; const char* ext; std::function<bool(const MediaInfo&)> ok; };
    auto dur = [](const MediaInfo& m, double d, double tol = 0.35) { return std::fabs(m.duration - d) < tol; };
    std::vector<Case> cases = {
        {"dl mp4", false, [](Format&) {}, ".mp4", [&](auto& m) { return m.videoCodec == "h264" && m.shortSide == 720 && dur(m, 12); }},
        {"dl mkv", false, [](Format& f) { f.container = "mkv"; }, ".mkv", [&](auto& m) { return dur(m, 12); }},
        {"dl webm (converts)", false, [](Format& f) { f.container = "webm"; }, ".webm", [&](auto& m) { return dur(m, 12); }},
        {"dl mov", false, [](Format& f) { f.container = "mov"; }, ".mov", [&](auto& m) { return m.videoCodec == "h264"; }},
        {"dl h265 trimmed", false, [](Format& f) { f.reencode = "h265"; f.start = "0:02"; f.end = "0:06"; f.encodeSpeed = 0; }, ".mp4", [&](auto& m) { return m.videoCodec == "hevc" && dur(m, 4); }},
        {"dl mp3 320", false, [](Format& f) { f.audioOnly = true; }, ".mp3", [&](auto& m) { return m.audioCodec == "mp3" && m.video < 0; }},
        {"dl m4a", false, [](Format& f) { f.audioOnly = true; f.audioFormat = "m4a"; }, ".m4a", [&](auto& m) { return m.audioCodec == "aac"; }},
        {"dl ogg", false, [](Format& f) { f.audioOnly = true; f.audioFormat = "ogg"; }, ".ogg", [&](auto& m) { return m.audioCodec == "vorbis"; }},
        {"dl opus", false, [](Format& f) { f.audioOnly = true; f.audioFormat = "opus"; f.bitrate = 128; }, ".opus", [&](auto& m) { return m.audioCodec == "opus"; }},
        {"dl wav", false, [](Format& f) { f.audioOnly = true; f.audioFormat = "wav"; }, ".wav", [&](auto& m) { return m.audioCodec == "pcm_s16le"; }},
        {"dl original", false, [](Format& f) { f.audioOnly = true; f.audioFormat = "original"; }, ".m4a", [&](auto& m) { return m.audioCodec == "aac"; }},
        {"dl mp3 all effects", false, [](Format& f) { f.audioOnly = true; f.normalize = true; f.gainDb = 2; f.fadeIn = 1; f.fadeOut = 1; f.speed = 1.5; f.channels = 1; f.start = "2"; f.end = "8"; }, ".mp3", [&](auto& m) { return dur(m, 4) && m.sampleRate == 48000; }},
        {"dl flac 24", false, [](Format& f) { f.audioOnly = true; f.audioFormat = "flac"; f.bitDepth = 24; }, ".flac", [&](auto& m) { return m.audioCodec == "flac"; }},
        {"page mp3 cover", 2, [](Format& f) { f.audioOnly = true; }, ".mp3", [&](auto& m) { return m.cover >= 0; }},
        {"page opus cover", 2, [](Format& f) { f.audioOnly = true; f.audioFormat = "opus"; }, ".opus", [&](auto& m) { return m.cover >= 0; }},
        {"page mp4 cover", 2, [](Format&) {}, ".mp4", [&](auto& m) { return m.cover >= 0 && m.shortSide == 720; }},
        {"page mp3 loud cover", 2, [](Format& f) { f.audioOnly = true; f.normalize = true; f.saveCover = true; }, ".mp3", [&](auto& m) { return m.cover >= 0; }},
        {"page m4a fade cover", 2, [](Format& f) { f.audioOnly = true; f.audioFormat = "m4a"; f.fadeIn = 1; }, ".m4a", [&](auto& m) { return m.cover >= 0; }},
        {"page flac cover", 2, [](Format& f) { f.audioOnly = true; f.audioFormat = "flac"; }, ".flac", [&](auto& m) { return m.cover >= 0; }},
        {"page mov cover", 2, [](Format& f) { f.container = "mov"; }, ".mov", [&](auto& m) { return m.shortSide == 720; }},
        {"page mp4 cut cover", 2, [](Format& f) { f.start = "2"; f.end = "8"; }, ".mp4", [&](auto& m) { return m.cover >= 0 && dur(m, 6, 0.6); }},
        {"page mkv h264 cover", 2, [](Format& f) { f.container = "mkv"; f.reencode = "h264"; f.encodeSpeed = 0; }, ".mkv", [&](auto& m) { return m.shortSide == 720; }},
        {"stream best (4K)", 3, [](Format&) {}, ".mp4", [&](auto& m) { return m.shortSide == 2160 && m.audioCodec == "aac"; }},
        {"stream max 1080", 3, [](Format& f) { f.maxHeight = 1080; }, ".mp4", [&](auto& m) { return m.shortSide == 1080; }},
        {"stream max 480", 3, [](Format& f) { f.maxHeight = 480; f.container = "mkv"; }, ".mkv", [&](auto& m) { return m.shortSide == 360; }},
        {"vp9 plays anywhere", 4, [](Format&) {}, ".mp4", [&](auto& m) { return m.videoCodec == "h264" && m.pixFmt == "yuv420p" && m.audioCodec == "aac"; }},
        {"vp9 kept", 4, [](Format& f) { f.compat = false; }, ".mp4", [&](auto& m) { return m.videoCodec == "vp9"; }},
        {"broken gpu falls back", 1, [](Format& f) { f.reencode = "h264"; f.encoder = "nvenc"; }, ".mp4", [&](auto& m) { return m.videoCodec == "h264"; }},
        {"stream mp3", 3, [](Format& f) { f.audioOnly = true; }, ".mp3", [&](auto& m) { return m.audioCodec == "mp3"; }},
        {"file mp3 vbr", true, [](Format& f) { f.audioOnly = true; f.vbr = true; f.sampleRate = 44100; }, ".mp3", [&](auto& m) { return m.sampleRate == 44100; }},
        {"file opus", true, [](Format& f) { f.audioOnly = true; f.audioFormat = "opus"; f.speed = 0.8f; f.keepPitch = false; }, ".opus", [&](auto& m) { return dur(m, 15); }},
        {"file wav 24/96", true, [](Format& f) { f.audioOnly = true; f.audioFormat = "wav"; f.bitDepth = 24; f.sampleRate = 96000; }, ".wav", [&](auto& m) { return m.audioCodec == "pcm_s24le" && m.sampleRate == 96000; }},
        {"file shrink 480", true, [](Format& f) { f.maxHeight = 480; }, ".mp4", [&](auto& m) { return m.shortSide == 480; }},
        {"file mkv copy", true, [](Format& f) { f.container = "mkv"; }, ".mkv", [&](auto& m) { return m.videoCodec == "h264" && m.shortSide == 720; }},
        {"file avi", true, [](Format& f) { f.container = "avi"; }, ".avi", [&](auto& m) { return m.audioCodec == "mp3" && m.videoCodec == "mpeg4" && std::fabs(m.fps - 30) < .1; }},
        {"file webm", true, [](Format& f) { f.container = "webm"; f.maxHeight = 240; f.encodeSpeed = 0; }, ".webm", [&](auto& m) { return m.videoCodec == "vp9" && m.audioCodec == "opus"; }},
        {"file av1 15fps", true, [](Format& f) { f.reencode = "av1"; f.maxHeight = 240; f.maxFps = 15; f.encodeSpeed = 0; }, ".mp4", [&](auto& m) { return m.videoCodec == "av1" && std::fabs(m.fps - 15) < .1; }},
        {"file exact cut", true, [](Format& f) { f.start = "3.3"; f.end = "5.8"; f.exactCut = true; }, ".mp4", [&](auto& m) { return dur(m, 2.5, 0.12); }},
    };
    for (auto& c : cases) {
        Format f;
        c.set(f);
        f.fileName = std::string("sub/%(title)s ") + c.name;
        std::replace(f.fileName.begin() + 4, f.fileName.end(), '/', '-');
        if (c.local == 1) e.queueFile(file, f); else e.queueUrl(url + (c.local == 0 ? "clip.mp4" : c.local == 2 ? "page.html" : c.local == 3 ? "dash/m.mpd" : "vp9/m.mpd"), "x", f);
    }
    for (;;) {
        { std::lock_guard l(e.mutex); bool wait = false; for (auto& j : e.jobs) wait |= j->state == Job::Queued || j->state == Job::Running; if (!wait) break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    for (size_t i = 0; i < cases.size(); i++) {
        auto& j = *e.jobs[i];
        MediaInfo m = j.state == Job::Done ? probeFile(e, j.result) : MediaInfo{};
        bool ok = j.state == Job::Done && S(P(j.result).extension()) == cases[i].ext && cases[i].ok(m);
        printf("%s %-20s %s%s v=%s %dp %.1ffps a=%s %d dur=%.2f cover=%d\n", ok ? "ok  " : "FAIL", cases[i].name, S(P(j.result).filename()).c_str(), j.error.c_str(), m.videoCodec.c_str(), m.shortSide, m.fps, m.audioCodec.c_str(), m.sampleRate, m.duration, m.cover);
        if (ok) good++; else { bad++; for (auto& l : j.log) printf("      %s\n", l.c_str()); }
    }
    for (auto& d : {root / "a", root / "v"}) for (auto& x : fs::directory_iterator(d)) CHECK(S(x.path().filename()).rfind(".spool-", 0) != 0);
    CHECK(e.history.size() >= cases.size());
    {   // Own tags and cover, in every kind of file
        fs::path pic = dataDir() / "pic.png";
        runProcess({S(e.tools.ffmpeg), "-v", "error", "-y", "-f", "lavfi", "-i", "color=red:s=300x300:d=1", "-frames:v", "1", S(pic)}, nullptr);
        std::vector<int> ids;
        for (const char* x : {"mp3", "m4a", "opus", "ogg", "flac", "wav", "mp4", "mkv", "mov", "webm"})
            for (int mode = 0; mode < 3; mode++) { // new tags only, new tags and cover, plus sound effects
                Format f;
                bool a = std::string("mp3 m4a opus ogg flac wav").find(x) != std::string::npos;
                f.audioOnly = a; (a ? f.audioFormat : f.container) = x;
                if (!a && std::string(x) == "webm") f.maxHeight = 240;
                if (mode == 2) f.fadeIn = 1;
                TagEdit t; t.on = true; t.title = "Nëw = Title; #1"; t.artist = "Me & You"; t.album = "LP"; t.genre = "Pop"; t.year = "1999";
                t.fileName = std::string("AC/DC ") + x + std::to_string(mode);
                if (mode) t.cover = S(pic);
                std::lock_guard l(e.mutex);
                e.queueUrl(url + "page.html", "x", f);
                e.jobs.back()->tags = t;
                ids.push_back(e.jobs.back()->id);
            }
        {   std::lock_guard l(e.mutex); // effects on Opus used to lose the site's cover
            Format f; f.audioOnly = true; f.audioFormat = "opus"; f.fadeIn = 1;
            e.queueUrl(url + "page.html", "x", f); ids.push_back(e.jobs.back()->id);
        }
        for (;;) { { std::lock_guard l(e.mutex); bool w = false; for (auto& j : e.jobs) w |= j->state == Job::Queued || j->state == Job::Running; if (!w) break; } std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
        for (auto& j : e.jobs) {
            if (std::find(ids.begin(), ids.end(), j->id) == ids.end()) continue;
            MediaInfo m = j->state == Job::Done ? probeFile(e, j->result) : MediaInfo{};
            std::string ext = j->format.ext();
            bool wantCover = ext != "wav" && ext != "webm" && ext != "mov";
            bool ok = j->state == Job::Done && m.ok && (!wantCover || m.cover >= 0) && std::fabs(m.duration - 12) < 0.4;
            if (j->tags.on) ok = ok && m.tags["title"] == j->tags.title && m.tags["artist"] == j->tags.artist && m.tags["genre"] == "Pop" && S(P(j->result).filename()).rfind("AC⧸DC " + ext, 0) == 0;
            if (ok) good++;
            else { bad++; printf("FAIL tags %s %s cover=%d title=%s artist=%s genre=%s dur=%.1f %s\n", ext.c_str(), j->result.c_str(), m.cover, m.tags["title"].c_str(), m.tags["artist"].c_str(), m.tags["genre"].c_str(), m.duration, j->error.c_str()); for (auto& l : j->log) printf("      %s\n", l.c_str()); }
        }
    }
    {   // Tags and cover looked up, in a widescreen-cover MP3 and Opus, and in the editor
        fs::path square = dataDir() / "square.jpg";
        runProcess({S(e.tools.ffmpeg), "-v", "error", "-y", "-f", "lavfi", "-i", "color=blue:s=600x600:d=1", "-frames:v", "1", S(square)}, nullptr);
        auto real = e.songs.fetch;
        e.songs.pauseMs = 5;
        e.songs.fetch = [&](const std::string& u, const fs::path& to, const std::atomic<bool>*) -> std::string {
            std::string img;
            if (u.find("coverartarchive") != std::string::npos) { if (u.find("1200") != std::string::npos) return "server answered 404"; readFile(square, img); writeFileAtomic(to, img); return ""; }
            writeFileAtomic(to, u.find("/recording") != std::string::npos ? lucky(12000) : R"({"genres":[{"name":"disco","count":2}]})");
            return "";
        };
        Settings d = s;
        d.findTags = true;
        e.updateSettings(d);
        size_t first = e.jobs.size();
        for (const char* x : {"mp3", "opus", "m4a", "flac"}) { Format f; f.audioOnly = true; f.audioFormat = x; e.queueUrl(url + "lucky.html", "x", f); }
        for (int k = 0; k < 4; k++) {
            auto j = e.jobs[first++];
            for (int i = 0; i < 600 && j->state != Job::Done && j->state != Job::Failed; i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            MediaInfo m = probeFile(e, j->result);
            std::string track = m.tags.count("track") ? m.tags["track"] : m.tags["tracknumber"];
            bool ok = m.tags["album"] == "Random Access Memories" && track.rfind("8", 0) == 0 && m.tags["genre"] == "Disco" && m.tags["date"] == "2013-04-19" && m.tags["title"] == "Get Lucky" && m.coverW == 600 && m.coverH == 600;
            if (!ok) { printf("  %s album=%s track=%s genre=%s date=%s title=%s cover=%dx%d\n", j->result.c_str(), m.tags["album"].c_str(), track.c_str(), m.tags["genre"].c_str(), m.tags["date"].c_str(), m.tags["title"].c_str(), m.coverW, m.coverH); for (auto& l : j->log) printf("      %s\n", l.c_str()); }
            CHECK(ok);
        }
        e.songs.fetch = real;
        e.updateSettings(s);
    }
    {   // Artist left out of the name, with three name patterns
        Settings d = s;
        d.dropArtist = true;
        e.updateSettings(d);
        size_t first = e.jobs.size();
        const std::pair<const char*, const char*> want[] = {{"%(title)s", "pperfect.mp3"}, {"new/%(title)s", "pperfect.mp3"}, {"%(id)s %(title)s", "artist pperfect.mp3"}};
        for (auto& [pattern, name] : want) { Format f; f.audioOnly = true; f.fileName = pattern; e.queueUrl(url + "artist.html", "x", f); }
        for (auto& [pattern, name] : want) {
            auto j = e.jobs[first++];
            for (int i = 0; i < 600 && j->state != Job::Done && j->state != Job::Failed; i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            MediaInfo m = probeFile(e, j->result);
            bool ok = S(P(j->result).filename()) == name && m.tags["title"] == "pperfect" && m.tags["artist"] == "bleood" && m.cover >= 0;
            if (!ok) printf("  %s -> %s title=%s artist=%s\n", pattern, j->result.c_str(), m.tags["title"].c_str(), m.tags["artist"].c_str());
            CHECK(ok);
        }
        e.updateSettings(s);
    }
    {   // The trimmer's sound
        e.addFiles({file});
        for (int i = 0; i < 100; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); std::lock_guard l(e.mutex); if (e.cards[0]->state != LinkCard::Looking) break; }
        CHECK(e.cards[0]->state == LinkCard::Ready && e.cards[0]->qualities.size() >= 3 && std::fabs(e.cards[0]->duration - 12) < .1);
        e.openPreview(e.cards[0]->id);
        for (int i = 0; i < 200 && e.preview->state == Preview::Loading; i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        CHECK(e.preview->state == Preview::Ready && std::fabs(e.preview->pcm->seconds() - 12) < 0.2 && e.preview->pcm->peak(2, 3) > 0.05f && e.preview->pcm->peak(50, 51) == 0);
        e.closePreview();
        e.cards[0]->cutFrom = 3; e.cards[0]->cutTo = 7.25;
        Format f; f.audioOnly = true;
        e.queueCard(e.cards[0]->id, f);
        auto j = e.jobs.back();
        for (int i = 0; i < 400 && j->state != Job::Done && j->state != Job::Failed; i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        CHECK(j->state == Job::Done && std::fabs(probeFile(e, j->result).duration - 4.25) < 0.1);
    }
    // Cancelling leaves nothing behind.
    Format f; f.reencode = "av1"; f.encodeSpeed = 2; f.quality = 1;
    e.queueFile(file, f);
    auto j = e.jobs.back();
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    e.cancel(j->id);
    for (int i = 0; i < 60 && j->state != Job::Cancelled; i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(j->state == Job::Cancelled && !fs::exists(root / "v" / (".spool-" + j->uid)));
}

static void zips() {
    // A tiny archive with one normal file and one that tries to climb out of the folder.
    fs::path d = dataDir() / "ziptest";
    std::error_code ec;
    fs::remove_all(d, ec); fs::create_directories(d, ec);
    mz_zip_archive z{};
    auto make = [&](const char* second, const char* name) {
        z = {};
        void* mem = nullptr; size_t n = 0;
        mz_zip_writer_init_heap(&z, 0, 0);
        mz_zip_writer_add_mem(&z, "a/ok.txt", "hi", 2, 6);
        mz_zip_writer_add_mem(&z, second, "yo", 2, 6);
        mz_zip_writer_finalize_heap_archive(&z, &mem, &n);
        writeFileAtomic(d / name, std::string((char*)mem, n));
        mz_free(mem); mz_zip_writer_end(&z);
    };
    make("b.txt", "good.zip"); make("../evil.txt", "bad.zip");
    std::string s;
    CHECK(unzipAll(d / "good.zip", d / "g") && readFile(d / "g/a/ok.txt", s) && s == "hi" && fs::exists(d / "g/b.txt"));
    CHECK(!unzipAll(d / "bad.zip", d / "h") && !fs::exists(d / "evil.txt"));
    CHECK(unzipNamed(d / "good.zip", "OK.txt", d / "x.txt") && !unzipNamed(d / "good.zip", "nope", d / "y.txt"));
}

// Closes Spool in the middle of a download and opens it again.
static void resume(const std::string& url) {
    Settings s = loadSettings();
    fs::path root = dataDir() / "resume";
    std::error_code ec;
    fs::remove_all(root, ec); fs::remove(dataDir() / "session.json", ec); fs::remove(dataDir() / "history.json", ec);
    s.audioDir = s.videoDir = S(root); s.speedLimit = "300K"; s.parallelJobs = 1;
    std::string uid;
    {
        Engine e(s);
        e.queueUrl(url + "clip.mp4", "clip", Format{});
        e.queueUrl(url + "page.html", "second", Format{});
        uid = e.jobs[0]->uid;
        for (int i = 0; i < 600; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); std::lock_guard l(e.mutex); if (e.jobs[0]->progress > 0.15f) break; }
    }
    CHECK(fs::exists(root / (".spool-" + uid)));
    s.speedLimit = "";
    Engine e(s);
    CHECK(e.resumed == 2 && e.jobs.size() == 2 && e.jobs[0]->uid == uid);
    for (int i = 0; i < 1200; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); std::lock_guard l(e.mutex); if (e.jobs[1]->state == Job::Done || e.jobs[1]->state == Job::Failed) break; }
    bool cont = false;
    for (auto& l : e.jobs[0]->log) cont |= l.find("Resuming download") != std::string::npos;
    if (!cont) for (auto& l : e.jobs[0]->log) printf("  %s\n", l.c_str());
    CHECK(e.jobs[0]->state == Job::Done && e.jobs[1]->state == Job::Done && cont && !fs::exists(root / (".spool-" + uid)));
    CHECK(e.owned("", url + "clip.mp4", false) && !e.owned("", url + "clip.mp4", true));
    fs::remove(P(e.jobs[0]->result), ec);
    e.removeHistory(1);
    std::this_thread::sleep_for(std::chrono::seconds(7));
    CHECK(!e.owned("", url + "clip.mp4", false));
}

int main() {
    zips();
    links(); times(); args(); lookup(); names(); songs(); library(); soundOnly(); updates(); settings();
    CHECK(splitArgs("-a \"b c\" d").size() == 3);
    const char *u = getenv("SPOOL_MEDIA_URL"), *f = getenv("SPOOL_MEDIA_FILE");
    if (u && f) { media(u, f); resume(u); }
    printf("%d passed, %d failed\n", good, bad);
    return bad != 0;
}
