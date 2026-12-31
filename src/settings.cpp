#include "settings.h"
#include "util.h"

#include <algorithm>
#include <initializer_list>

using nlohmann::json;

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Color, r, g, b)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Theme, name, style, bg, panel, control, field, line, text, muted, accent, onAccent, good, bad,
    rounding, roundControls, roundBars, roundPictures, border, controlBorder, raised, scrollbar, spacing, fontSize, opacity, font, bgImage, bgDim, progressStyle)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Format, name, audioOnly, container, maxHeight, maxFps, preferCodec, allowHdr,
    reencode, encoder, compat, quality, encodeSpeed, audioFormat, bitrate, vbr, vbrQuality, bitDepth, sampleRate, channels, gainDb,
    normalize, lufs, fadeIn, fadeOut, speed, keepPitch, start, end, exactCut, embedCover, embedTags, embedChapters, saveCover,
    subtitles, autoSubtitles, saveSubtitles, subLangs, fileName, extraYtdlp, extraFfmpeg)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings, version, format, presets, theme, otherTheme, themes, appTitle, menuPosition, showThumbs,
    compactQueue, spinLogo, formatOnLeft, audioDir, videoDir, parallelJobs, fragments, speedLimit, proxy, ifExists, startNow, skipLookup,
    watchClipboard, soundWhenDone, cleanTitles, findTags, dropArtist, warnOwned, followHours, updateApp, updateTools, winW, winH)

static Color hex(unsigned v) { return {(v >> 16 & 255) / 255.f, (v >> 8 & 255) / 255.f, (v & 255) / 255.f}; }

static Theme mk(const char* n, unsigned bg, unsigned panel, unsigned control, unsigned text, unsigned muted, unsigned accent,
                unsigned onAccent, unsigned good, unsigned bad, float rounding, int progress) {
    Theme t;
    t.name = n;
    t.bg = hex(bg); t.panel = hex(panel); t.control = hex(control); t.text = hex(text); t.muted = hex(muted);
    t.accent = hex(accent); t.onAccent = hex(onAccent); t.good = hex(good); t.bad = hex(bad);
    t.rounding = rounding; t.progressStyle = progress;
    sanitize(t);
    return t;
}

// The look of a stock Windows program: grey face, white lists, thin outlines, square corners.
static Theme legacy() {
    Theme t = mk("Legacy", 0xF0F0F0, 0xF0F0F0, 0xE1E1E1, 0x1A1A1A, 0x5F5F5F, 0x0067C0, 0xFFFFFF, 0x0A8A2A, 0xB3261E, 0, 0);
    t.style = 1;
    t.field = hex(0xFFFFFF); t.line = hex(0xADADAD);
    t.border = t.controlBorder = 1;
    t.scrollbar = 15;
    return t;
}
static Theme classic() {
    Theme t = legacy();
    t.name = "Classic grey";
    t.bg = t.panel = t.control = hex(0xC6C3BD);
    t.text = hex(0x000000); t.muted = hex(0x44423E); t.accent = hex(0x0A246A); t.line = hex(0x808080); t.good = hex(0x0A5A1E); t.bad = hex(0x9C1006);
    t.raised = true; t.progressStyle = 1;
    return t;
}

std::vector<Theme> builtInThemes() {
    return {
        mk("Oxide",    0x211B22, 0x2D252E, 0x3D333F, 0xF3EBEE, 0xB3A4B0, 0xF0805A, 0x24120B, 0x8CC9A1, 0xFF8A8F, 8, 0),
        mk("Deep sea", 0x0F2230, 0x173041, 0x234459, 0xE6F1F5, 0x95B2C0, 0x5CC8D7, 0x06222A, 0x8FD9A8, 0xFF9A8C, 12, 0),
        mk("Paper",    0xE9ECEF, 0xFAFBFC, 0xDCE1E6, 0x1D2730, 0x56636F, 0x2457C5, 0xFFFFFF, 0x1C7A45, 0xB3261E, 6, 2),
        mk("Moss",     0x1D241C, 0x283126, 0x384434, 0xEEF2E4, 0xA7B49B, 0xC9D26B, 0x20240A, 0x8FD08F, 0xF29A83, 4, 1),
        mk("Bubblegum",0xF7DCE8, 0xFFF3F8, 0xF2C6DA, 0x3B1530, 0x7D4C6A, 0xB8216F, 0xFFFFFF, 0x1F7A55, 0xB3261E, 18, 0),
        mk("Terminal", 0x000000, 0x0C0F0C, 0x182018, 0xC6F7C6, 0x7FA87F, 0x4AF06A, 0x001A05, 0x4AF06A, 0xFF7B7B, 0, 1),
        legacy(), classic(),
    };
}

std::vector<Format> builtInPresets() {
    auto audio = [](const char* n, const char* f, int br) { Format x; x.name = n; x.audioOnly = true; x.audioFormat = f; x.bitrate = br; return x; };
    auto video = [](const char* n, const char* c, int h) { Format x; x.name = n; x.container = c; x.maxHeight = h; return x; };
    Format edit = video("MP4 for video editors", "mp4", 0);
    edit.reencode = "h264"; edit.quality = 17;
    Format even = audio("MP3, even loudness", "mp3", 320);
    even.normalize = true;
    return {video("MP4, best quality", "mp4", 0), video("MP4, 1080p", "mp4", 1080), video("MKV, best quality", "mkv", 0), edit,
            audio("MP3 320", "mp3", 320), even, audio("M4A 256", "m4a", 256), audio("Original audio, untouched", "original", 320),
            audio("WAV for production", "wav", 320)};
}

static void oneOf(std::string& v, std::initializer_list<const char*> ok) {
    for (auto* o : ok) if (v == o) return;
    v = *ok.begin();
}
template <class T> static void clampTo(T& v, T lo, T hi) { if (!(v >= lo)) v = lo; if (v > hi) v = hi; }

void sanitize(Format& f) {
    oneOf(f.container, {"mp4", "mkv", "webm", "mov", "avi"});
    oneOf(f.audioFormat, {"mp3", "m4a", "opus", "ogg", "flac", "wav", "original"});
    oneOf(f.preferCodec, {"any", "h264", "vp9", "av1"});
    oneOf(f.reencode, {"none", "h264", "h265", "av1"});
    oneOf(f.encoder, {"auto", "cpu", "nvenc", "amf", "qsv"});
    clampTo(f.maxHeight, 0, 8640); clampTo(f.maxFps, 0, 240); clampTo(f.quality, 0, 51); clampTo(f.encodeSpeed, 0, 2);
    clampTo(f.bitrate, 32, 320); clampTo(f.vbrQuality, 0, 9); clampTo(f.sampleRate, 0, 192000); clampTo(f.channels, 0, 2);
    if (f.bitDepth != 24) f.bitDepth = 16;
    clampTo(f.gainDb, -30.f, 30.f); clampTo(f.lufs, -40.f, -5.f); clampTo(f.fadeIn, 0.f, 60.f); clampTo(f.fadeOut, 0.f, 60.f);
    clampTo(f.speed, 0.5f, 2.f);
    if (trim(f.fileName).empty()) f.fileName = "%(title)s";
}

void sanitize(Theme& t) {
    if (t.field.r < 0) t.field = t.control;
    if (t.line.r < 0) t.line = {t.control.r + (t.text.r - t.control.r) * 0.18f, t.control.g + (t.text.g - t.control.g) * 0.18f, t.control.b + (t.text.b - t.control.b) * 0.18f};
    if (t.roundControls < 0) t.roundControls = t.rounding * 0.75f;
    if (t.roundBars < 0) t.roundBars = t.rounding;
    if (t.roundPictures < 0) t.roundPictures = t.rounding * 0.6f;
    for (float* r : {&t.roundControls, &t.roundBars, &t.roundPictures}) clampTo(*r, 0.f, 24.f);
    clampTo(t.controlBorder, 0.f, 3.f); clampTo(t.scrollbar, 6.f, 22.f); clampTo(t.style, 0, 1);
    for (Color* c : {&t.bg, &t.panel, &t.control, &t.text, &t.muted, &t.accent, &t.onAccent, &t.good, &t.bad, &t.field, &t.line}) {
        clampTo(c->r, 0.f, 1.f); clampTo(c->g, 0.f, 1.f); clampTo(c->b, 0.f, 1.f);
    }
    clampTo(t.rounding, 0.f, 24.f); clampTo(t.border, 0.f, 3.f); clampTo(t.spacing, 0.6f, 1.8f); clampTo(t.fontSize, 12.f, 30.f);
    clampTo(t.opacity, 0.4f, 1.f); clampTo(t.bgDim, 0.f, 1.f); clampTo(t.progressStyle, 0, 2);
}

// Settings written by the first version: add what is new and move to the tighter layout.
static void migrate(json& j) {
    if (!j.is_object() || j.contains("version")) return;
    auto theme = [](json& t) {
        if (!t.is_object()) return;
        for (auto* k : {"field", "line"}) t[k] = {{"r", -1}, {"g", -1}, {"b", -1}};
        for (auto* k : {"roundControls", "roundBars", "roundPictures"}) t[k] = -1;
        if (t.contains("fontSize") && t["fontSize"] == 17) t["fontSize"] = 16;
    };
    auto format = [](json& f) { if (f.is_object() && f.contains("encoder") && f["encoder"] == "cpu") f["encoder"] = "auto"; };
    if (j.contains("theme")) theme(j["theme"]);
    if (j.contains("format")) format(j["format"]);
    if (j.contains("themes") && j["themes"].is_array()) for (auto& t : j["themes"]) theme(t);
    if (j.contains("presets") && j["presets"].is_array()) for (auto& f : j["presets"]) format(f);
    for (auto* k : {"menuPosition", "winW", "winH"}) j.erase(k);
    j["version"] = 2;
}

static fs::path file() { return dataDir() / "settings.json"; }

Settings loadSettings() {
    Settings s;
    s.theme = builtInThemes()[0];
    for (auto& t : builtInThemes()) if (t.name == "Legacy") s.otherTheme = t;
    s.presets = builtInPresets();
    s.format = s.presets[0];
    std::string text;
    if (readFile(file(), text)) {
        try {
            Settings base = s;
            json j = json(base);
            json saved = json::parse(text);
            migrate(saved);
            j.merge_patch(saved);
            s = j.get<Settings>();
        } catch (const std::exception&) {
            std::error_code ec; // keep the unreadable file so nothing is lost
            fs::rename(file(), dataDir() / "settings.broken.json", ec);
        }
    }
    sanitize(s.format);
    for (auto& f : s.presets) sanitize(f);
    sanitize(s.theme);
    sanitize(s.otherTheme);
    if (s.otherTheme.style == s.theme.style)
        for (auto& t : builtInThemes()) if (t.style != s.theme.style) { s.otherTheme = t; break; }
    for (auto& t : s.themes) sanitize(t);
    clampTo(s.parallelJobs, 1, 8); clampTo(s.fragments, 1, 16); clampTo(s.ifExists, 0, 2); clampTo(s.followHours, 1, 168); clampTo(s.menuPosition, 0, 2);
    clampTo(s.winW, 680, 8000); clampTo(s.winH, 430, 8000);
    if (s.audioDir.empty()) s.audioDir = S(defaultMusicDir());
    if (s.videoDir.empty()) s.videoDir = S(defaultVideoDir());
    if (s.appTitle.empty()) s.appTitle = "Spool";
    return s;
}

json formatToJson(const Format& f) { return f; }
Format formatFromJson(const json& j) { return j.get<Format>(); }
bool sameFormat(const Format& a, const Format& b) { return json(a) == json(b); }

std::string settingsText(const Settings& s) { return json(s).dump(2, ' ', false, json::error_handler_t::replace); }
bool saveSettings(const Settings& s) { return writeFileAtomic(file(), settingsText(s)); }

std::string themeToText(const Theme& t) {
    json j = t;
    j.erase("bgImage"); // a path on this computer means nothing on another one
    j.erase("font");
    return j.dump(2, ' ', false, json::error_handler_t::replace);
}
bool themeFromText(const std::string& s, Theme& out) {
    json j = json::parse(s, nullptr, false);
    if (!j.is_object() || !j.contains("accent") || !j.contains("bg")) return false;
    try {
        json base = out;
        j.erase("bgImage");
        j.erase("font");
        base.merge_patch(j);
        out = base.get<Theme>();
    } catch (const std::exception&) { return false; }
    sanitize(out);
    return true;
}
