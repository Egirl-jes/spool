#include "engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

using nlohmann::json;
using Args = std::vector<std::string>;
using Lock = std::unique_lock<std::recursive_mutex>;

// =================================================================== links

std::vector<std::string> extractLinks(const std::string& text) {
    static const char* hosts[] = {"youtube.com", "youtu.be", "youtube-nocookie.com", "soundcloud.com", "snd.sc"};
    std::vector<std::string> out;
    // A one-line text box drops line breaks when pasting, so links can arrive glued together.
    std::string spaced = text;
    for (std::string h : {"https://", "http://"})
        for (size_t p = spaced.find(h, 1); p != std::string::npos; p = spaced.find(h, p + h.size() + 1)) spaced.insert(p, " ");
    std::stringstream ss(spaced);
    std::string w;
    while (ss >> w) {
        while (!w.empty() && std::string("<>()[]\"',;").find(w.front()) != std::string::npos) w.erase(0, 1);
        while (!w.empty() && std::string("<>()[]\"',;").find(w.back()) != std::string::npos) w.pop_back();
        std::string l = lower(w);
        size_t at = 0;
        if (l.rfind("https://", 0) == 0) at = 8;
        else if (l.rfind("http://", 0) == 0) at = 7;
        std::string host = l.substr(at, l.find_first_of("/?#", at) - at);
        if (host.find('@') != std::string::npos || host.find(':') != std::string::npos) continue;
        for (std::string h : hosts) {
            bool match = host == h || (host.size() > h.size() && host.compare(host.size() - h.size() - 1, std::string::npos, "." + h) == 0);
            if (!match || l.size() <= at + host.size() + 1) continue;
            std::string url = "https://" + w.substr(at);
            if (std::find(out.begin(), out.end(), url) == out.end()) out.push_back(url);
            break;
        }
    }
    return out;
}

bool soundOnlySite(const std::string& url) {
    std::string h = lower(url).substr(0, 40);
    return h.find("soundcloud.com") != std::string::npos || h.find("//snd.sc") != std::string::npos;
}
Format LinkCard::fit(Format f) const {
    if (maxHeight >= 0) f.maxHeight = maxHeight;
    if (cutFrom > 0 || cutTo > 0) { // times picked by ear are meant exactly
        char b[32];
        f.start = f.end = "";
        if (cutFrom > 0) { snprintf(b, sizeof b, "%.2f", cutFrom); f.start = b; }
        if (cutTo > 0) { snprintf(b, sizeof b, "%.2f", cutTo); f.end = b; }
        f.exactCut = true;
    }
    if ((!local && soundOnlySite(url)) || (state == Ready && !isList && qualities.empty())) f.audioOnly = true;
    return f;
}

// ================================================================== yt-dlp

// Vorbis is asked for by quality step (0-10) and Opus is capped, because both refuse high bitrates on mono sound.
static int vorbisStep(int kbps) { return kbps >= 320 ? 9 : kbps >= 256 ? 8 : kbps >= 192 ? 6 : kbps >= 160 ? 5 : kbps >= 128 ? 4 : kbps >= 96 ? 2 : 0; }
static int opusRate(int kbps) { return std::min(kbps, 256); }

static bool audioFiltersOn(const Format& f) {
    return f.gainDb != 0 || f.normalize || f.sampleRate || f.channels || f.fadeIn > 0 || f.fadeOut > 0 ||
           (f.audioOnly && f.speed != 1.f);
}
static bool trimOn(const Format& f) { double d; return parseTime(f.start, d) || parseTime(f.end, d); }

// yt-dlp can finish simple jobs by itself. Anything it can't express goes through our own ffmpeg step.
bool needsOwnPass(const Format& f) {
    if (audioFiltersOn(f) || trimOn(f) || !trim(f.extraFfmpeg).empty()) return true;
    if (f.audioOnly) return f.audioFormat == "flac" || (f.audioFormat == "wav" && f.bitDepth == 24);
    return f.compatOn() || f.reencode != "none" || f.container == "mov" || f.container == "avi";
}

static Args baseArgs(const Settings& s, const Tools& t) {
    Args a{S(t.ytdlp), "--ignore-config", "--color", "never", "--encoding", "utf-8", "--ffmpeg-location", S(t.ffmpeg.parent_path())};
    if (!t.deno.empty()) { a.push_back("--js-runtimes"); a.push_back("deno:" + S(t.deno)); }
    if (!trim(s.proxy).empty()) { a.push_back("--proxy"); a.push_back(trim(s.proxy)); }
    return a;
}

static std::string formatSelector(const Format& f) {
    if (f.audioOnly) return "ba/b";
    std::vector<std::string> tries;
    bool sdr = !f.allowHdr || f.reencode == "h264" || f.compatOn();
    std::string dr = sdr ? "[dynamic_range=SDR]" : "";
    if (f.container == "webm" && f.reencode == "none") {
        if (sdr) tries.push_back("bv*[ext=webm]" + dr + "+ba[ext=webm]");
        tries.push_back("bv*[ext=webm]+ba[ext=webm]");
    }
    if (sdr) tries.push_back("bv*" + dr + "+ba");
    tries.push_back("bv*+ba/b");
    std::string s;
    for (auto& x : tries) s += (s.empty() ? "" : "/") + x;
    return s;
}

static std::string formatSort(const Format& f) {
    std::string s;
    auto add = [&](const std::string& x) { s += (s.empty() ? "" : ",") + x; };
    if (f.audioOnly) return "";
    add(f.heightLimit() ? "res:" + std::to_string(f.heightLimit()) : "res");
    if (f.maxFps) add("fps:" + std::to_string(f.maxFps));
    if (f.preferCodec == "h264" || (f.compatOn() && f.preferCodec == "any")) add("vcodec:h264");
    if (f.preferCodec == "vp9") add("vcodec:vp9");
    if (f.preferCodec == "av1") add("vcodec:av01");
    if (f.container == "mp4" || f.container == "mov") add("acodec:aac"); // plays everywhere, Opus in MP4 does not
    return s;
}

Args ytdlpArgs(const Format& f, const Settings& s, const Tools& t, const std::string& workDir, const std::string& url) {
    Args a = baseArgs(s, t);
    auto add = [&](std::initializer_list<std::string> x) { a.insert(a.end(), x); };
    bool own = needsOwnPass(f);
    add({"--newline", "--progress", "--no-playlist", "--windows-filenames", "--trim-filenames", "140", "--retries", "10",
         "-N", std::to_string(s.fragments),
         "--progress-template",
         "download:@@D|%(progress.downloaded_bytes)s|%(progress.total_bytes)s|%(progress.total_bytes_estimate)s|%(progress.speed)s|%(progress.eta)s|%(info.vcodec)s|%(info.acodec)s",
         "--progress-template", "postprocess:@@P|%(progress.postprocessor)s|%(progress.status)s",
         "-P", workDir, "-o", f.fileName + ".%(ext)s", "-f", formatSelector(f)});
    if (auto so = formatSort(f); !so.empty()) add({"-S", so});
    if (!trim(s.speedLimit).empty()) add({"-r", trim(s.speedLimit)});

    std::string outExt;
    if (f.audioOnly) {
        add({"-x"});
        if (own) add({"--audio-format", f.audioFormat == "original" ? "best" : "flac"}); // lossless hand-over to our step
        else {
            outExt = f.audioFormat;
            add({"--audio-format", f.audioFormat == "original" ? "best" : f.audioFormat == "ogg" ? "vorbis" : f.audioFormat});
            if (f.audioFormat != "original" && f.audioFormat != "wav")
                add({"--audio-quality", f.vbr && f.audioFormat == "mp3" ? std::to_string(f.vbrQuality)
                     : f.audioFormat == "ogg" ? std::to_string(10 - vorbisStep(f.bitrate))
                     : std::to_string(f.audioFormat == "opus" ? opusRate(f.bitrate) : f.bitrate) + "K"});
        }
    } else if (own) add({"--merge-output-format", "mkv"});
    else {
        outExt = f.container;
        if (f.container == "webm") add({"--merge-output-format", "webm/mkv", "--recode-video", "webm"});
        else add({"--merge-output-format", f.container, "--remux-video", f.container});
    }
    if (f.embedTags) add({"--embed-metadata"});
    if (!f.audioOnly) add({f.embedChapters ? "--embed-chapters" : "--no-embed-chapters"});
    bool canEmbed = outExt != "wav" && outExt != "webm";
    if (own) { if (f.embedCover || f.saveCover) add({"--write-thumbnail", "--convert-thumbnails", "jpg"}); }
    else {
        if (f.embedCover && canEmbed) add({"--embed-thumbnail", "--convert-thumbnails", "jpg"});
        if (f.saveCover) add({"--write-thumbnail", "--convert-thumbnails", "jpg"});
    }
    if (!f.audioOnly && f.subtitles) {
        std::string langs = trim(f.subLangs).empty() ? "en" : trim(f.subLangs);
        add({"--embed-subs", "--sub-langs", langs + ",-live_chat"});
        if (f.autoSubtitles) add({"--write-auto-subs"});
        if (f.saveSubtitles) add({"--write-subs", "--convert-subs", "srt"});
    }
    for (auto& x : splitArgs(f.extraYtdlp)) a.push_back(x);
    add({"--", url});
    return a;
}

// ================================================================== ffmpeg

MediaInfo parseProbe(const std::string& text) {
    MediaInfo m;
    json j = json::parse(text, nullptr, false);
    if (!j.is_object() || !j.contains("streams")) return m;
    m.ok = true;
    auto str = [](const json& o, const char* k) { return o.contains(k) && o[k].is_string() ? o[k].get<std::string>() : std::string(); };
    auto num = [](const json& o, const char* k) { return o.contains(k) && o[k].is_number() ? o[k].get<int>() : 0; };
    auto readTags = [&](const json& o) {
        if (o.contains("tags") && o["tags"].is_object())
            for (auto& [k, v] : o["tags"].items()) if (v.is_string()) m.tags.emplace(lower(k), v.get<std::string>());
    };
    if (j.contains("format")) { m.duration = atof(str(j["format"], "duration").c_str()); readTags(j["format"]); }
    for (auto& s : j["streams"]) {
        int idx = num(s, "index");
        std::string type = str(s, "codec_type"), codec = str(s, "codec_name");
        if (type == "video") {
            if (s.contains("disposition") && num(s["disposition"], "attached_pic")) { if (m.cover < 0) { m.cover = idx; m.coverCodec = codec; m.coverW = num(s, "width"); m.coverH = num(s, "height"); } continue; }
            if (m.video >= 0) continue;
            m.video = idx;
            m.videoCodec = codec;
            m.pixFmt = str(s, "pix_fmt");
            m.width = num(s, "width");
            m.height = num(s, "height");
            m.shortSide = std::min(m.width, m.height);
            int a = 0, b = 0;
            if (sscanf(str(s, "avg_frame_rate").c_str(), "%d/%d", &a, &b) == 2 && b) m.fps = double(a) / b;
        } else if (type == "audio" && m.audio < 0) {
            m.audio = idx;
            m.audioCodec = codec;
            readTags(s); // Opus and OGG keep them on the stream
            m.sampleRate = atoi(str(s, "sample_rate").c_str());
        } else if (type == "subtitle") {
            static const std::set<std::string> ok{"subrip", "ass", "ssa", "webvtt", "mov_text", "text"};
            if (ok.count(codec)) m.textSubs.push_back(idx);
        }
    }
    return m;
}

static bool in(const std::string& v, std::initializer_list<const char*> l) { for (auto* x : l) if (v == x) return true; return false; }
static std::string num(double v) {
    char b[32];
    snprintf(b, sizeof b, "%.3f", v);
    for (char* c = b; *c; c++) if (*c == ',') *c = '.';
    return b;
}

std::string passExtension(const Format& f, const MediaInfo& m) {
    if (!f.audioOnly) return f.container;
    if (f.audioFormat != "original") return f.audioFormat;
    if (m.audioCodec == "mp3") return "mp3";
    if (m.audioCodec == "aac") return "m4a";
    if (m.audioCodec == "opus") return "opus";
    if (m.audioCodec == "vorbis") return "ogg";
    return "flac";
}

// Codec arguments for an audio file type.
static void audioCodec(Args& a, const Format& f, const std::string& ext, int inRate) {
    auto add = [&](std::initializer_list<std::string> x) { a.insert(a.end(), x); };
    std::string br = std::to_string(f.bitrate) + "k";
    int rate = f.sampleRate ? f.sampleRate : (f.normalize ? (inRate ? inRate : 48000) : 0); // loudnorm works at 192 kHz, bring it back down
    int cap = ext == "flac" || ext == "wav" ? 192000 : ext == "m4a" ? 96000 : 48000;
    if (ext == "opus") rate = 48000;
    else if (rate > cap || (!rate && inRate > cap)) rate = cap;
    if (ext == "mp3") { add({"-c:a", "libmp3lame"}); if (f.vbr) add({"-q:a", std::to_string(f.vbrQuality)}); else add({"-b:a", br}); add({"-id3v2_version", "3"}); }
    else if (ext == "m4a") add({"-c:a", "aac", "-b:a", br});
    else if (ext == "opus") add({"-c:a", "libopus", "-b:a", std::to_string(opusRate(f.bitrate)) + "k"});
    else if (ext == "ogg") add({"-c:a", "libvorbis", "-q:a", std::to_string(vorbisStep(f.bitrate))});
    else if (ext == "wav") add({"-c:a", f.bitDepth == 24 ? "pcm_s24le" : "pcm_s16le"});
    else {
        add({"-c:a", "flac", "-sample_fmt", f.bitDepth == 24 ? "s32" : "s16"});
        if (f.bitDepth == 24) add({"-bits_per_raw_sample", "24"});
    }
    if (rate) add({"-ar", std::to_string(rate)});
    if (f.channels) add({"-ac", std::to_string(f.channels)});
}

static std::string audioFilterChain(const Format& f, const MediaInfo& m, double outDur) {
    std::string s;
    auto add = [&](const std::string& x) { s += (s.empty() ? "" : ",") + x; };
    if (f.audioOnly && f.speed != 1.f) {
        if (f.keepPitch) add("atempo=" + num(f.speed));
        else {
            int sr = m.sampleRate ? m.sampleRate : 48000;
            add("asetrate=" + std::to_string((int)std::lround(sr * f.speed)));
            add("aresample=" + std::to_string(sr));
        }
    }
    if (f.gainDb != 0) add("volume=" + num(f.gainDb) + "dB");
    if (f.normalize) add("loudnorm=I=" + num(f.lufs) + ":TP=-1.5:LRA=11");
    if (f.fadeIn > 0) add("afade=t=in:st=0:d=" + num(f.fadeIn));
    if (f.fadeOut > 0 && outDur > 0) add("afade=t=out:st=" + num(std::max(0.0, outDur - f.fadeOut)) + ":d=" + num(f.fadeOut));
    return s;
}

static void videoCodec(Args& a, const Format& f, const std::string& codec) {
    auto add = [&](std::initializer_list<std::string> x) { a.insert(a.end(), x); };
    int sp = std::clamp(f.encodeSpeed, 0, 2);
    std::string q = std::to_string(f.quality);
    if (codec == "vp9") {
        add({"-c:v", "libvpx-vp9", "-crf", std::to_string(std::min(63, f.quality + 11)), "-b:v", "0", "-row-mt", "1", "-cpu-used", sp == 0 ? "5" : sp == 1 ? "3" : "2", "-pix_fmt", "yuv420p"});
        return;
    }
    if (codec == "mpeg4") {
        add({"-c:v", "mpeg4", "-vtag", "xvid", "-q:v", std::to_string(std::clamp(f.quality / 6, 2, 12)), "-pix_fmt", "yuv420p"});
        return;
    }
    if (f.encoder == "nvenc")
        add({"-c:v", codec == "h264" ? "h264_nvenc" : codec == "h265" ? "hevc_nvenc" : "av1_nvenc", "-preset", sp == 0 ? "p2" : sp == 1 ? "p5" : "p7", "-rc", "vbr", "-cq", q, "-b:v", "0"});
    else if (f.encoder == "amf")
        add({"-c:v", codec == "h264" ? "h264_amf" : codec == "h265" ? "hevc_amf" : "av1_amf", "-quality", sp == 0 ? "speed" : sp == 1 ? "balanced" : "quality", "-rc", "cqp", "-qp_i", q, "-qp_p", q});
    else if (f.encoder == "qsv")
        add({"-c:v", codec == "h264" ? "h264_qsv" : codec == "h265" ? "hevc_qsv" : "av1_qsv", "-preset", sp == 0 ? "veryfast" : sp == 1 ? "medium" : "slower", "-global_quality", q});
    else if (codec == "av1") add({"-c:v", "libsvtav1", "-crf", std::to_string(std::min(63, f.quality + 10)), "-preset", sp == 0 ? "10" : sp == 1 ? "7" : "5"});
    else add({"-c:v", codec == "h264" ? "libx264" : "libx265", "-crf", q, "-preset", sp == 0 ? "veryfast" : sp == 1 ? "medium" : "slow"});
    add({"-pix_fmt", f.encoder == "qsv" ? "nv12" : "yuv420p"});
    if (codec == "h265" && in(f.container, {"mp4", "mov"})) add({"-tag:v", "hvc1"});
}

Args ffmpegArgs(const Format& f, const Tools& t, const MediaInfo& m, const std::string& input, const std::string& cover,
                const std::string& output, double& outDur) {
    Args a{S(t.ffmpeg), "-hide_banner", "-nostdin", "-y", "-nostats", "-progress", "pipe:1"};
    auto add = [&](std::initializer_list<std::string> x) { a.insert(a.end(), x); };
    std::string ext = passExtension(f, m);
    double from = 0, to = 0;
    bool hasFrom = parseTime(f.start, from) && from > 0, hasTo = parseTime(f.end, to) && to > from;
    outDur = m.duration;
    if (hasTo) outDur = m.duration > 0 ? std::min(to, m.duration) : to;
    outDur = std::max(0.0, outDur - (hasFrom ? from : 0));
    if (f.audioOnly && f.speed > 0) outDur /= f.speed;
    if (hasFrom) add({"-ss", num(from)});
    if (hasTo) add({"-to", num(to)});
    add({"-i", input});

    auto map = [&](int i) { add({"-map", "0:" + std::to_string(i)}); };
    std::string chain = audioFilterChain(f, m, outDur);
    bool filters = !chain.empty() || f.sampleRate || f.channels;

    if (f.audioOnly) {
        bool coverOk = f.embedCover && in(ext, {"mp3", "m4a", "flac"});
        bool coverFile = coverOk && !cover.empty(), coverInside = coverOk && !coverFile && m.cover >= 0;
        if (coverFile) add({"-i", cover});
        map(m.audio);
        if (coverFile) add({"-map", "1:0"});
        if (coverInside) map(m.cover);
        if (coverFile || coverInside) add({"-c:v", "copy", "-disposition:v:0", "attached_pic"});
        if (!chain.empty()) add({"-af", chain});
        if (f.audioFormat == "original" && !filters && in(m.audioCodec, {"mp3", "aac", "opus", "vorbis", "flac"})) add({"-c:a", "copy"});
        else audioCodec(a, f, ext, m.sampleRate);
    } else {
        // Decide whether the picture can be copied or has to be encoded again.
        std::string enc = f.reencode == "none" ? "" : f.reencode;
        bool shrink = f.maxHeight > 0 && m.shortSide > f.maxHeight && f.maxHeight >= 144;
        if (shrink && m.shortSide < f.maxHeight * 1.02) shrink = false;
        if (enc.empty()) {
            const std::string& v = m.videoCodec;
            bool fits = f.container == "mkv" || (f.container == "mp4" && in(v, {"h264", "hevc", "av1", "vp9", "mpeg4"})) ||
                        (f.container == "mov" && in(v, {"h264", "hevc", "mpeg4", "prores"})) ||
                        (f.container == "webm" && in(v, {"vp8", "vp9", "av1"})) || (f.container == "avi" && in(v, {"mpeg4", "mjpeg"}));
            if (f.compatOn()) fits = v == "h264" && in(m.pixFmt, {"yuv420p", "yuvj420p"});
            if (!fits || shrink || (f.exactCut && (hasFrom || hasTo))) enc = "h264";
        }
        if (f.container == "webm" && !enc.empty() && enc != "av1") enc = "vp9";
        if (f.container == "avi" && !enc.empty()) enc = "mpeg4"; // what old players expect from an AVI

        bool coverFile = f.embedCover && !cover.empty() && f.container == "mp4"; // MOV has no place for one
        if (coverFile) add({"-i", cover});
        map(m.video);
        if (m.audio >= 0) map(m.audio);
        bool subs = f.container != "avi" && !m.textSubs.empty();
        if (subs) for (int i : m.textSubs) map(i);
        if (coverFile) add({"-map", "1:0"});

        if (enc.empty()) add({"-c:v:0", "copy"});
        else {
            Args v;
            videoCodec(v, f, enc);
            for (auto& x : v) { if (x == "-c:v") x = "-c:v:0"; if (x == "-pix_fmt") x = "-pix_fmt:v:0"; if (x == "-tag:v") x = "-tag:v:0"; }
            a.insert(a.end(), v.begin(), v.end());
            std::string vf;
            if (shrink) vf = m.width >= m.height ? "scale=-2:" + std::to_string(f.maxHeight / 2 * 2) : "scale=" + std::to_string(f.maxHeight / 2 * 2) + ":-2";
            else vf = "scale=trunc(iw/2)*2:trunc(ih/2)*2"; // encoders need even sizes
            if (f.maxFps && m.fps > f.maxFps + 0.5) vf += ",fps=" + std::to_string(f.maxFps);
            add({"-filter:v:0", vf});
        }
        if (enc.empty() && f.container == "mp4" && m.videoCodec == "hevc") add({"-tag:v:0", "hvc1"});
        if (coverFile) add({"-c:v:1", "copy", "-disposition:v:1", "attached_pic"});
        if (!cover.empty() && f.embedCover && f.container == "mkv") add({"-attach", cover, "-metadata:s:t", "mimetype=image/jpeg", "-metadata:s:t", "filename=cover.jpg"});

        if (m.audio >= 0) {
            const std::string& c = m.audioCodec;
            bool fits = f.container == "mkv" || (f.container == "mp4" && in(c, {"aac", "mp3", "ac3", "eac3", "opus", "alac"})) ||
                        (f.container == "mov" && in(c, {"aac", "mp3", "ac3", "alac"})) || (f.container == "webm" && in(c, {"opus", "vorbis"})) ||
                        (f.container == "avi" && in(c, {"mp3", "ac3"}));
            if (f.compatOn()) fits = in(c, {"aac", "mp3"});
            if (fits && !filters) add({"-c:a", "copy"});
            else {
                if (!chain.empty()) add({"-af", chain});
                Format af = f;
                af.vbr = false;
                Args c2;
                audioCodec(c2, af, f.container == "webm" ? "opus" : f.container == "avi" ? "mp3" : "m4a", m.sampleRate);
                for (size_t i = 0; i < c2.size(); i++) { if (c2[i] == "-id3v2_version") { i++; continue; } a.push_back(c2[i]); }
            }
        }
        if (subs) add({"-c:s", in(f.container, {"mp4", "mov"}) ? "mov_text" : f.container == "webm" ? "webvtt" : "srt"});
        if (in(f.container, {"mp4", "mov"})) add({"-movflags", "+faststart"});
        if (!f.embedChapters) add({"-map_chapters", "-1"});
    }
    if (!f.embedTags) add({"-map_metadata", "-1"});
    for (auto& x : splitArgs(f.extraFfmpeg)) a.push_back(x);
    a.push_back(output);
    return a;
}

// ================================================================== lookup

static std::string jstr(const json& j, const char* k) { auto i = j.find(k); return i != j.end() && i->is_string() ? i->get<std::string>() : ""; }
static double jnum(const json& j, const char* k) { auto i = j.find(k); return i != j.end() && i->is_number() ? i->get<double>() : 0; }

void parseLookup(const json& j, LinkCard& c) {
    c.title = jstr(j, "title");
    c.uploader = jstr(j, "uploader");
    if (c.uploader.empty()) c.uploader = jstr(j, "channel");
    c.duration = jnum(j, "duration");
    auto idKey = [](const json& o, const char* site) {
        std::string ie = lower(jstr(o, site)), id = jstr(o, "id");
        if (id.empty()) return std::string();
        return ie == "youtube" ? "yt:" + id : ie == "soundcloud" ? "scid:" + id : std::string();
    };
    c.key = idKey(j, "extractor_key");
    if (c.key.empty()) c.key = linkKey(c.url);
    c.trackTitle = jstr(j, "track"); c.trackArtist = jstr(j, "artist"); c.album = jstr(j, "album"); if (jnum(j, "track_number") > 0) c.trackNo = std::to_string((int)jnum(j, "track_number"));
    c.genre = jstr(j, "genre");
    if (jnum(j, "release_year") > 0) c.year = std::to_string((int)jnum(j, "release_year"));
    else if (jstr(j, "upload_date").size() == 8) c.year = jstr(j, "upload_date").substr(0, 4);
    c.isList = jstr(j, "_type") == "playlist" || j.contains("entries");
    if (c.isList) {
        if (j.contains("entries") && j["entries"].is_array())
            for (auto& e : j["entries"]) {
                if (!e.is_object()) continue;
                ListEntry x;
                x.url = jstr(e, "url");
                if (x.url.empty()) x.url = jstr(e, "webpage_url");
                auto ok = extractLinks(x.url); // only follow links to the two sites
                if (ok.empty()) continue;
                x.url = ok[0];
                x.title = jstr(e, "title");
                if (x.title.empty()) {
                    size_t s = x.url.find_last_of('/');
                    x.title = x.url.substr(s + 1);
                }
                x.duration = jnum(e, "duration");
                x.key = idKey(e, "ie_key");
                if (x.key.empty()) x.key = linkKey(x.url);
                c.entries.push_back(x);
            }
        return;
    }
    struct Best { Quality q; double tbr = 0; };
    std::map<int, Best, std::greater<int>> by;
    double audioBytes = 0, audioBr = 0;
    if (j.contains("formats") && j["formats"].is_array())
        for (auto& f : j["formats"]) {
            std::string v = jstr(f, "vcodec"), a = jstr(f, "acodec");
            double size = jnum(f, "filesize") ? jnum(f, "filesize") : jnum(f, "filesize_approx"), tbr = jnum(f, "tbr");
            int w = (int)jnum(f, "width"), h = (int)jnum(f, "height");
            if (h > 0 && w > 0 && v != "none") {
                Quality q;
                q.height = std::min(w, h);
                q.fps = (int)std::lround(jnum(f, "fps"));
                std::string dr = jstr(f, "dynamic_range");
                q.hdr = !dr.empty() && dr != "SDR";
                std::string note = jstr(f, "format_note");
                int p = 0;
                q.label = (sscanf(note.c_str(), "%dp", &p) == 1 && p >= 100 ? std::to_string(p) : std::to_string(q.height)) + "p";
                if (q.fps > 30) q.label += std::to_string(q.fps);
                q.bytes = size;
                Best& b = by[q.height];
                bool hdr = b.q.hdr || q.hdr;
                if (q.fps > b.q.fps || (q.fps == b.q.fps && tbr >= b.tbr)) { b.q = q; b.tbr = tbr; }
                b.q.hdr = hdr;
            } else if (a != "none" && (v == "none" || h == 0) && jstr(f, "ext") != "mhtml") {
                double br = jnum(f, "abr") ? jnum(f, "abr") : tbr;
                if (br >= audioBr) {
                    audioBr = br;
                    audioBytes = size;
                    std::string codec = a.substr(0, a.find('.'));
                    if (codec.empty()) codec = jstr(f, "ext");
                    if (codec == "mp4a") codec = "AAC";
                    if (codec == "opus") codec = "Opus";
                    if (codec == "mp3") codec = "MP3";
                    c.audioInfo = codec + (br > 0 ? ", " + std::to_string((int)std::lround(br)) + " kbps" : "");
                }
            }
        }
    for (auto& [h, b] : by) {
        if (b.q.bytes > 0) b.q.bytes += audioBytes;
        c.qualities.push_back(b.q);
    }
}

Args tagArgs(const Tools& t, const MediaInfo& m, const std::string& ext, const std::string& input, const std::string& cover,
             const std::map<std::string, std::string>& changes, const std::string& metaFile, const std::string& output) {
    Args a{S(t.ffmpeg), "-hide_banner", "-loglevel", "warning", "-nostdin", "-y", "-i", input};
    auto add = [&](std::initializer_list<std::string> x) { a.insert(a.end(), x); };
    if (ext == "opus" || ext == "ogg") {
        add({"-i", metaFile, "-map", "0:" + std::to_string(m.audio), "-c", "copy", "-map_metadata", "1", "-map_metadata:s:a:0", "1:g", output});
        return a;
    }
    bool mkv = ext == "mkv", pic = !cover.empty() && !mkv;
    if (pic) add({"-i", cover});
    if (m.video >= 0) add({"-map", "0:" + std::to_string(m.video)});
    add({"-map", "0:a?", "-map", "0:s?"});
    if (m.cover >= 0 && cover.empty() && !mkv) add({"-map", "0:" + std::to_string(m.cover)});
    if (pic) add({"-map", "1:0"});
    add({"-c", "copy"});
    int n = m.video >= 0 ? 1 : 0;
    if (pic || (m.cover >= 0 && !mkv)) add({"-disposition:v:" + std::to_string(n), "attached_pic"});
    if (mkv && !cover.empty()) {
        bool png = cover.ends_with(".png");
        add({"-attach", cover, "-metadata:s:t", png ? "mimetype=image/png" : "mimetype=image/jpeg", "-metadata:s:t", png ? "filename=cover.png" : "filename=cover.jpg"});
    }
    for (auto& [k, v] : changes) add({"-metadata", k + "=" + v});
    if (ext == "mp3") add({"-id3v2_version", "3"});
    if (ext == "mp4" || ext == "m4a" || ext == "mov") add({"-movflags", "+faststart"});
    a.push_back(output);
    return a;
}

std::string friendlyError(const std::string& raw) {
    std::string l = lower(raw);
    auto has = [&](const char* s) { return l.find(s) != std::string::npos; };
    std::string msg = raw;
    if (msg.rfind("ERROR: ", 0) == 0) msg = msg.substr(7);
    if (has("sign in to confirm you") && has("bot")) return "YouTube is asking this connection to prove it isn't a bot. Wait a while and try again.";
    if (has("confirm your age") || has("age-restricted")) return "This video is age-restricted, so it needs a signed-in YouTube account.";
    if (has("private video")) return "This video is private.";
    if (has("drm protect")) return "This one is copy-protected (DRM), so it can't be saved.";
    if (has("not available in your country") || has("geo restrict") || has("geo-restrict")) return "This isn't available in your country.";
    if (has("video unavailable") || has("404")) return "This link doesn't exist any more, or was removed.";
    if (has("getaddrinfo") || has("failed to resolve") || has("network is unreachable")) return "No connection to the site. Check your internet, then retry.";
    if (has("403") || has("nsig") || has("requested format is not available")) return "The site refused the download. Update the downloader in Settings, then retry.";
    if (has("no space left") || has("not enough space")) return "The disk is full.";
    return msg.empty() ? "Something went wrong. The log has the details." : msg;
}

#ifndef SPOOL_VERSION
#define SPOOL_VERSION "0.0.0"
#endif
#ifndef SPOOL_UPDATE_BASE
#define SPOOL_UPDATE_BASE ""
#endif
const char* const kAppVersion = SPOOL_VERSION;
const char* const kUpdateBase = SPOOL_UPDATE_BASE;

// =================================================================== engine

Engine::Engine(const Settings& s) : cfg(s) {
    userAgent = std::string("Spool/") + kAppVersion + " ( https://github.com/Egirl-jes/spool )"; // MusicBrainz asks for a name and a contact
    songs.fetch = [this](const std::string& url, const fs::path& to, const std::atomic<bool>* c) {
        std::string proxy;
        { Lock l(mutex); proxy = trim(cfg.proxy); }
        return httpDownload(url, to, proxy, nullptr, c ? c : &stopAll);
    };
    { std::error_code ec; fs::remove_all(dataDir() / "preview", ec); }
    history = loadHistory();
    for (size_t i = 0; i < history.size(); i++) indexHistory(i);
    Session old = loadSession();
    for (auto& x : old.jobs) {
        auto j = std::make_shared<Job>();
        j->id = nextId++;
        j->uid = x.uid; j->key = x.key; j->source = x.source; j->outDir = x.outDir; j->subdir = x.subdir; j->title = x.title;
        j->error = x.error; j->result = x.result; j->local = x.local; j->format = x.format; j->tags = x.tags;
        j->state = x.state == Job::Done ? Job::Done : x.state == Job::Failed ? Job::Failed : x.state == Job::Cancelled ? Job::Cancelled : Job::Queued;
        resumed += j->state == Job::Queued;
        jobs.push_back(j);
    }
    if (resumed && !cfg.startNow) go = false;
    for (auto& x : old.follows) follows.push_back(std::make_shared<Follow>(x));
    for (auto& x : old.cards) {
        auto c = std::make_shared<LinkCard>();
        c->id = nextId++;
        c->url = x.url; c->local = x.local; c->maxHeight = x.maxHeight; c->cutFrom = x.cutFrom; c->cutTo = x.cutTo; c->tags = x.tags;
        cards.push_back(c);
        lookups.push_back(c);
    }
    {   // Album covers nobody uses any more
        std::set<std::string> used;
        for (auto& j : jobs) used.insert(j->tags.cover);
        for (auto& c : cards) used.insert(c->tags.cover);
        std::error_code ec;
        std::vector<fs::path> drop;
        for (auto& x : fs::directory_iterator(dataDir() / "covers", ec)) if (!used.count(S(x.path()))) drop.push_back(x.path());
        for (auto& p : drop) fs::remove(p, ec);
    }
    findTools();
    for (int i = 0; i < 8; i++) workers.emplace_back([this] { jobLoop(); });
    for (int i = 0; i < 3; i++) workers.emplace_back([this] { lookupLoop(); });
    workers.emplace_back([this] { updateLoop(); });
    workers.emplace_back([this] { followLoop(); });
}

Engine::~Engine() {
    {
        Lock l(mutex);
        quit = true;
        stopAll = true;
        for (auto& j : jobs) j->cancel = true;
        for (auto& c : cards) c->cancel = true;
        if (preview) preview->cancel = true;
    }
    wake.notify_all();
    for (auto& w : workers) w.join();
    while (background) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    save(true);
}

void Engine::updateSettings(const Settings& s) { Lock l(mutex); cfg = s; if (s.startNow) go = true; wake.notify_all(); }

void Engine::findTools() {
    fs::path bin = dataDir() / "bin";
    auto find = [&](const char* n) {
#ifdef _WIN32
        fs::path p = bin / (std::string(n) + ".exe");
        if (std::string(n) == "yt-dlp") p = bin / "yt-dlp" / "yt-dlp.exe"; // the folder build starts faster than the single file
#else
        fs::path p = bin / n;
#endif
        std::error_code ec;
        return fs::exists(p, ec) ? p : findOnPath(n);
    };
    Lock l(mutex);
    tools = {find("yt-dlp"), find("ffmpeg"), find("ffprobe"), find("deno")};
    if (tools.ytdlp.empty()) return;
    background++;
    std::thread([this, y = S(tools.ytdlp), ff = S(tools.ffmpeg)] {
        std::string v;
        runProcess({y, "--ignore-config", "--version"}, [&](const std::string& s, bool e) { if (!e) v = trim(s); }, &stopAll);
        { Lock l(mutex); toolVersion = v; }
        // Which graphics card encoder works here? Encode a few black frames with each.
        std::string gpu = "cpu";
        for (auto* x : {"nvenc", "amf", "qsv"}) {
            if (ff.empty() || stopAll) break;
            auto r = runProcess({ff, "-hide_banner", "-loglevel", "error", "-nostdin", "-f", "lavfi", "-i", "color=black:s=640x360:r=30:d=0.3", "-c:v", std::string("h264_") + x, "-pix_fmt", x == std::string("qsv") ? "nv12" : "yuv420p", "-f", "null", "-"}, nullptr, &stopAll);
            if (r.started && r.exitCode == 0) { gpu = x; break; }
        }
        { Lock l(mutex); gpuEncoder = gpu; }
        wake.notify_all();
        background--;
    }).detach();
}

bool Engine::busy() {
    Lock l(mutex);
    if (installing || active) return true;
    for (auto& c : cards) if (c->state == LinkCard::Looking) return true;
    return false;
}

int Engine::addLinks(const std::string& text) {
    auto links = extractLinks(text);
    Lock l(mutex);
    for (auto& u : links) {
        bool dup = false;
        for (auto& c : cards) dup |= c->url == u;
        if (dup) continue;
        auto c = std::make_shared<LinkCard>();
        c->id = nextId++;
        c->url = u;
        cards.insert(cards.begin(), c);
        lookups.push_back(c);
    }
    touch();
    wake.notify_all();
    return (int)links.size();
}

void Engine::removeCard(int id) {
    Lock l(mutex);
    std::erase_if(cards, [&](auto& c) { if (c->id != id) return false; c->cancel = true; return true; });
    if (preview && preview->cardId == id) closePreview();
    touch();
}

void Engine::retryCard(int id) {
    Lock l(mutex);
    for (auto& c : cards)
        if (c->id == id && c->state == LinkCard::Failed) { c->state = LinkCard::Looking; c->error.clear(); lookups.push_back(c); }
    wake.notify_all();
}

static std::string outDirFor(const Settings& s, const Format& f) { return f.audioOnly ? s.audioDir : s.videoDir; }

void Engine::addJob(std::shared_ptr<Job> j) {
    Lock l(mutex);
    j->id = nextId++;
    j->outDir = outDirFor(cfg, j->format);
    if (!active && !cfg.startNow) {
        bool waiting = false;
        for (auto& x : jobs) waiting |= x->state == Job::Queued;
        if (!waiting) go = false;
    }
    jobs.push_back(j);
    touch();
    wake.notify_all();
}

void Engine::queueUrl(const std::string& url, const std::string& title, const Format& f, const std::string& key) {
    auto j = std::make_shared<Job>();
    j->source = url;
    j->key = key.empty() ? linkKey(url) : key;
    j->title = title.empty() ? url : title;
    j->format = f;
    if (soundOnlySite(url)) j->format.audioOnly = true;
    addJob(j);
}

void Engine::queueFile(const std::string& path, const Format& f) {
    auto j = std::make_shared<Job>();
    j->source = path;
    j->local = true;
    j->title = S(P(path).filename());
    j->format = f;
    addJob(j);
}

void Engine::queueCard(int id, const Format& base) {
    Lock l(mutex);
    for (auto& c : cards) {
        if (c->id != id || c->state != LinkCard::Ready) continue;
        Format f = c->fit(base);
        if (c->isList) { for (auto& e : c->entries) if (e.selected) queueUrl(e.url, e.title, f, e.key); }
        else {
            if (c->local) queueFile(c->url, f); else queueUrl(c->url, c->title, f, c->key);
            if (c->tags.on) { jobs.back()->tags = c->tags; if (!c->tags.fileName.empty()) jobs.back()->title = c->tags.fileName; }
        }
        removeCard(id);
        return;
    }
}

std::shared_ptr<Job> Engine::findJob(int id) { for (auto& j : jobs) if (j->id == id) return j; return nullptr; }

void Engine::start() { Lock l(mutex); go = true; wake.notify_all(); }

// Half-finished files live in a hidden folder next to the output until the job is done or given up.
static fs::path workFolder(const Job& j) { return P(j.outDir) / (".spool-" + j.uid); }
static void dropWork(const Job& j) { std::error_code ec; fs::remove_all(workFolder(j), ec); }

void Engine::cancel(int id) {
    Lock l(mutex);
    if (auto j = findJob(id)) {
        j->cancel = true;
        if (j->state == Job::Queued) { j->state = Job::Cancelled; dropWork(*j); }
        touch();
    }
}
void Engine::retry(int id) {
    Lock l(mutex);
    if (auto j = findJob(id); j && (j->state == Job::Failed || j->state == Job::Cancelled)) {
        j->state = Job::Queued;
        j->cancel = false;
        j->error.clear(); j->step.clear(); j->progress = 0;
        go = true;
        wake.notify_all();
    }
}
void Engine::removeJob(int id) {
    Lock l(mutex);
    auto j = findJob(id);
    if (!j) return;
    if (j->state == Job::Running) { j->cancel = true; j->removeWhenStopped = true; return; }
    dropWork(*j);
    std::erase(jobs, j);
    touch();
}
void Engine::clearFinished() {
    Lock l(mutex);
    touch();
    for (auto& j : jobs) if (j->state == Job::Failed) dropWork(*j);
    std::erase_if(jobs, [](auto& j) { return j->state != Job::Queued && j->state != Job::Running; }); }

void Engine::lookupLoop() {
    Lock l(mutex);
    while (!quit) {
        if (lookups.empty() || holdStarts || !tools.ready()) { wake.wait(l); continue; }
        auto c = lookups.front();
        lookups.pop_front();
        if (c->cancel) continue;
        looking++;
        l.unlock();
        lookup(c);
        l.lock();
        looking--;
        wake.notify_all();
    }
}

void Engine::lookup(std::shared_ptr<LinkCard> c) {
    Args a;
    Tools t;
    if (c->local) {
        { Lock l(mutex); t = tools; }
        MediaInfo m = probe(t, c->url, &c->cancel);
        Lock l(mutex);
        if (c->cancel) return;
        if (!m.ok || (m.audio < 0 && m.video < 0)) { c->state = LinkCard::Failed; c->error = "This file isn't audio or video that can be read."; return; }
        auto tag = [&](const char* k) { return m.tags.count(k) ? m.tags[k] : std::string(); };
        c->title = S(P(c->url).filename());
        c->uploader = tag("artist");
        c->trackTitle = tag("title"); c->trackArtist = tag("artist"); c->album = tag("album"); c->genre = tag("genre"); c->year = tag("date").substr(0, 4); c->trackNo = tag("track");
        c->duration = m.duration;
        c->key = "file:" + c->url;
        c->audioInfo = m.audioCodec;
        if (m.video >= 0) {
            for (int h : {m.shortSide, 2160, 1440, 1080, 720, 480, 360})
                if (h == m.shortSide || (h < m.shortSide && h > 0)) { Quality q; q.height = h; q.fps = (int)std::lround(m.fps); q.label = std::to_string(h) + "p"; c->qualities.push_back(q); }
        }
        c->state = LinkCard::Ready;
        l.unlock();
        if (m.cover < 0 && m.video < 0) return;
        std::error_code ec;
        fs::create_directories(dataDir() / "thumbs", ec);
        fs::path file = dataDir() / "thumbs" / (std::to_string(c->id) + ".png");
        Args ta{S(t.ffmpeg), "-hide_banner", "-loglevel", "error", "-nostdin", "-y"};
        if (m.cover < 0) for (auto x : {std::string("-ss"), num(std::min(30.0, m.duration * 0.2))}) ta.push_back(x);
        for (auto x : {std::string("-i"), c->url, std::string("-map"), "0:" + std::to_string(m.cover >= 0 ? m.cover : m.video), std::string("-frames:v"), std::string("1"), std::string("-vf"), std::string("scale=320:320:force_original_aspect_ratio=decrease"), S(file)}) ta.push_back(x);
        auto tr = runProcess(ta, nullptr, &c->cancel);
        if (tr.started && tr.exitCode == 0) { l.lock(); c->thumbFile = S(file); }
        return;
    }
    {
        Lock l(mutex);
        t = tools;
        a = baseArgs(cfg, t);
    }
    for (auto* x : {"-J", "--flat-playlist", "--no-playlist", "--playlist-end", "1000", "--"}) a.push_back(x);
    a.push_back(c->url);
    std::string out, err;
    auto r = runProcess(a, [&](const std::string& s, bool isErr) {
        if (!isErr) out += s;
        else if (s.rfind("ERROR:", 0) == 0) err = s;
    }, &c->cancel);
    json j = json::parse(out, nullptr, false);
    std::string thumb;
    {
        Lock l(mutex);
        if (c->cancel) return;
        if (!r.started || !j.is_object()) {
            c->state = LinkCard::Failed;
            c->error = r.started ? friendlyError(err) : "Couldn't start the downloader: " + r.error;
            return;
        }
        parseLookup(j, *c);
        if (c->title.empty()) c->title = c->url;
        if (cfg.warnOwned) for (auto& x : c->entries) if (owned(x.key, x.url, c->fit(cfg.format).audioOnly)) x.selected = false;
        c->state = LinkCard::Ready;
        thumb = jstr(j, "thumbnail");
        if (thumb.empty() && j.contains("thumbnails") && j["thumbnails"].is_array() && !j["thumbnails"].empty()) thumb = jstr(j["thumbnails"].back(), "url");
    }
    if (thumb.rfind("https://", 0) != 0) return;
    std::error_code ec;
    fs::create_directories(dataDir() / "thumbs", ec);
    fs::path file = dataDir() / "thumbs" / (std::to_string(c->id) + ".png");
    Args ta{S(t.ffmpeg), "-hide_banner", "-loglevel", "error", "-nostdin", "-y"};
    std::string proxy;
    { Lock l(mutex); proxy = trim(cfg.proxy); }
    if (proxy.rfind("http://", 0) == 0) { ta.push_back("-http_proxy"); ta.push_back(proxy); }
    for (auto x : {std::string("-i"), thumb, std::string("-frames:v"), std::string("1"), std::string("-vf"), std::string("scale=320:320:force_original_aspect_ratio=decrease"), S(file)}) ta.push_back(x);
    auto tr = runProcess(ta, nullptr, &c->cancel);
    if (tr.started && tr.exitCode == 0) { Lock l(mutex); c->thumbFile = S(file); }
}

MediaInfo Engine::probe(const Tools& t, const std::string& file, const std::atomic<bool>* cancel) {
    std::string out;
    runProcess({S(t.ffprobe), "-v", "error", "-show_streams", "-show_format", "-of", "json", "-i", file},
               [&](const std::string& s, bool e) { if (!e) out += s + "\n"; }, cancel);
    return parseProbe(out);
}

void Engine::jobLoop() {
    Lock l(mutex);
    while (!quit) {
        std::shared_ptr<Job> next;
        if (go && !holdStarts && active < cfg.parallelJobs && tools.ready())
            for (auto& j : jobs) if (j->state == Job::Queued) { next = j; break; }
        if (!next) { wake.wait(l); continue; }
        next->state = Job::Running;
        next->log.clear();
        next->progress = -1;
        next->step = "Starting";
        active++;
        l.unlock();
        runJob(next);
        l.lock();
        active--;
        finishedCount++;
        next->speed = 0;
        next->eta = -1;
        if (next->removeWhenStopped) std::erase(jobs, next);
        touch();
        wake.notify_all();
    }
}

static fs::path freeName(const fs::path& want) {
    std::error_code ec;
    if (!fs::exists(want, ec)) return want;
    for (int i = 2;; i++) {
        fs::path p = want.parent_path() / P(S(want.stem()) + " (" + std::to_string(i) + ")" + S(want.extension()));
        if (!fs::exists(p, ec)) return p;
    }
}

void Engine::runJob(std::shared_ptr<Job> j) {
    Settings s;
    Tools t;
    Format f;
    { Lock l(mutex); s = cfg; t = tools; f = j->format; }
    std::error_code ec;
    fs::path outDir = P(j->outDir), work = workFolder(*j);

    std::string lastErr;
    bool keepWork = false; // a failed download can be continued, a failed conversion starts over
    auto log = [&](const std::string& x) { j->log.push_back(x); if (j->log.size() > 600) j->log.pop_front(); };
    auto finish = [&](Job::State st, const std::string& err) {
        std::error_code e2;
        Lock l(mutex);
        if (quit && st != Job::Done) { j->state = Job::Queued; return; } // closing: keep what's there and go on next time
        if (st != Job::Failed || !keepWork) fs::remove_all(work, e2);
        j->state = st;
        if (st == Job::Done) addHistory(*j);
        j->error = err;
        if (st == Job::Done) { j->progress = 1; j->step.clear(); }
    };
    auto logCommand = [&](const Args& a) {
        std::string c = ">";
        for (auto& x : a) c += x.find(' ') == std::string::npos ? " " + x : " \"" + x + "\"";
        Lock l(mutex);
        log(c);
    };

    fs::create_directories(outDir, ec);
    if (ec) return finish(Job::Failed, "Can't create the output folder: " + j->outDir);
    fs::remove_all(work / "out", ec);
    fs::create_directories(work / "in", ec);
    fs::create_directories(work / "out", ec);
    if (!fs::exists(work / "in", ec) || !fs::exists(work / "out", ec))
        return finish(Job::Failed, "Can't write to the output folder: " + j->outDir);
    hideFolder(work);

    fs::path media, cover;
    double fullLength = 0; // before any cutting
    bool own = j->local || needsOwnPass(f);

    // Step 1: download
    if (!j->local) {
        Args a = ytdlpArgs(f, s, t, S(work / "in"), j->source);
        logCommand(a);
        double span = own ? 0.6 : 1.0;
        auto r = runProcess(a, [&](const std::string& line, bool isErr) {
            Lock l(mutex);
            if (line.rfind("@@D|", 0) == 0) {
                std::vector<std::string> p;
                std::stringstream ss(line);
                std::string x;
                while (std::getline(ss, x, '|')) p.push_back(x);
                if (p.size() < 8) return;
                double got = atof(p[1].c_str()), total = atof(p[2].c_str());
                if (total <= 0) total = atof(p[3].c_str());
                bool audioPart = !f.audioOnly && p[6] == "none", videoPart = !f.audioOnly && p[7] == "none";
                double x0 = audioPart ? 0.88 : 0, w = audioPart ? 0.12 : videoPart ? 0.88 : 1;
                j->step = audioPart ? "Downloading sound" : videoPart ? "Downloading picture" : "Downloading";
                j->progress = total > 0 ? float((x0 + w * std::min(1.0, got / total)) * span) : -1;
                j->speed = atof(p[4].c_str());
                j->eta = p[5] == "NA" || p[5] == "None" ? -1 : atof(p[5].c_str());
                return;
            }
            if (line.rfind("@@P|", 0) == 0) {
                std::string n = line.substr(4, line.find('|', 4) - 4);
                j->speed = 0;
                j->eta = -1;
                j->step = n == "Merger" ? "Joining picture and sound" : n == "ExtractAudio" ? "Converting" : n == "EmbedThumbnail" ? "Adding cover"
                        : n == "Metadata" ? "Adding tags" : n == "VideoConvertor" ? "Converting" : "Finishing";
                return;
            }
            log(line);
            if (isErr && line.rfind("ERROR:", 0) == 0) lastErr = line;
        }, &j->cancel);
        if (j->cancel) return finish(Job::Cancelled, "");
        if (!r.started) return finish(Job::Failed, "Couldn't start the downloader: " + r.error);
        if (r.exitCode != 0) { keepWork = true; return finish(Job::Failed, friendlyError(lastErr)); }

        static const std::set<std::string> img{".jpg", ".jpeg", ".png", ".webp"}, side{".srt", ".vtt", ".ass", ".lrc", ".part", ".ytdl", ".json", ".description"};
        uintmax_t best = 0;
        for (auto& e : fs::recursive_directory_iterator(work / "in", ec)) {
            if (!e.is_regular_file()) continue;
            std::string x = lower(S(e.path().extension()));
            if (img.count(x)) { cover = e.path(); continue; }
            if (!side.count(x) && e.file_size() >= best) { best = e.file_size(); media = e.path(); }
        }
        if (media.empty()) return finish(Job::Failed, "The download finished but no media file came out. The log has the details.");
    } else media = P(j->source);

    // Step 2: our own conversion
    fs::path root = work / "in";
    if (own) {
        { Lock l(mutex); j->step = "Converting"; j->speed = 0; j->eta = -1; }
        MediaInfo m = probe(t, S(media), &j->cancel);
        fullLength = m.duration;
        if (j->cancel) return finish(Job::Cancelled, "");
        if (!m.ok || (m.audio < 0 && m.video < 0)) return finish(Job::Failed, "This file isn't audio or video that can be read.");
        if (f.audioOnly && m.audio < 0) return finish(Job::Failed, "There's no sound in this file.");
        if (!f.audioOnly && m.video < 0) return finish(Job::Failed, "There's no picture here, only sound. Pick an audio format instead.");
        double from = 0;
        if (parseTime(f.start, from) && m.duration > 0 && from >= m.duration)
            return finish(Job::Failed, "The cut starts after the end (" + fmtTime(m.duration) + ").");

        fs::path rel = j->local ? media.filename() : fs::relative(media, work / "in", ec);
        fs::path out = work / "out" / rel.parent_path() / P(S(rel.stem()) + "." + passExtension(f, m));
        fs::create_directories(out.parent_path(), ec);
        if (f.encoder == "auto") {
            Lock l(mutex);
            for (int i = 0; i < 100 && gpuEncoder.empty() && !j->cancel; i++) wake.wait_for(l, std::chrono::milliseconds(200));
            f.encoder = gpuEncoder.empty() ? "cpu" : gpuEncoder;
        }
        double dur = 0;
        Args a = ffmpegArgs(f, t, m, S(media), cover.empty() ? "" : S(cover), S(out), dur);
        logCommand(a);
        double base = j->local ? 0 : 0.6, encSpeed = 0;
        auto onLine = [&](const std::string& line, bool isErr) {
            Lock l(mutex);
            if (!isErr) {
                if (line.rfind("speed=", 0) == 0) encSpeed = atof(line.c_str() + 6);
                if (line.rfind("out_time_us=", 0) == 0 && dur > 0) {
                    double done = std::max(0.0, atof(line.c_str() + 12) / 1e6);
                    j->progress = float(base + (1 - base) * std::min(1.0, done / dur));
                    j->eta = encSpeed > 0 ? std::max(0.0, dur - done) / encSpeed : -1;
                }
                return;
            }
            log(line);
            lastErr = line;
        };
        auto usesGpu = [&] { return std::any_of(a.begin(), a.end(), [](auto& x) { return x.ends_with("_nvenc") || x.ends_with("_amf") || x.ends_with("_qsv"); }); };
        { Lock l(mutex); if (std::find(a.begin(), a.end(), "-c:v:0") != a.end() && std::find(a.begin(), a.end(), "-filter:v:0") != a.end()) j->step = "Converting video"; }
        auto r = runProcess(a, onLine, &j->cancel);
        if (!j->cancel && r.started && r.exitCode != 0 && usesGpu()) {
            f.encoder = "cpu"; // the card said no (too old, too many sessions, picture too large)
            { Lock l(mutex); log("The graphics card couldn't encode this. Trying again on the CPU."); }
            a = ffmpegArgs(f, t, m, S(media), cover.empty() ? "" : S(cover), S(out), dur);
            logCommand(a);
            r = runProcess(a, onLine, &j->cancel);
        }
        if (j->cancel) return finish(Job::Cancelled, "");
        if (!r.started) return finish(Job::Failed, "Couldn't start the converter: " + r.error);
        if (r.exitCode != 0) {
            return finish(Job::Failed, "The conversion failed: " + lastErr);
        }
        // Side files the user asked for travel with the result.
        if (!j->local)
            for (auto& e : fs::recursive_directory_iterator(work / "in", ec)) {
                std::string x = lower(S(e.path().extension()));
                bool keep = (x == ".jpg" && f.saveCover) || ((x == ".srt" || x == ".vtt") && f.saveSubtitles);
                if (!keep) continue;
                fs::path to = work / "out" / fs::relative(e.path(), work / "in", ec);
                std::error_code e2;
                fs::rename(e.path(), to, e2);
            }
        media = out;
        root = work / "out";
    }

    // Step 3: tags, cover and name
    {
        TagEdit e = j->tags;
        std::map<std::string, std::string> change;
        std::string ext = lower(S(media.extension())).substr(1), stem = S(media.stem());
        bool vorbis = ext == "opus" || ext == "ogg";
        MediaInfo m = probe(t, S(media), &j->cancel);
        if (e.on) {
            const std::pair<const char*, const std::string*> want[] = {{"title", &e.title}, {"artist", &e.artist}, {"album", &e.album}, {"genre", &e.genre}, {"date", &e.year}};
            for (auto& [k, v] : want) if ((m.tags.count(k) ? m.tags[k] : "") != *v) change[k] = *v;
            if (!e.track.empty()) change["track"] = e.track;
            if (!e.albumArtist.empty()) change["album_artist"] = e.albumArtist;
            if (!safeFileName(e.fileName).empty()) stem = safeFileName(e.fileName);
        } else if ((s.cleanTitles || s.dropArtist) && f.audioOnly && !j->local) {
            std::string raw = m.tags.count("title") ? m.tags["title"] : "", who = m.tags.count("artist") ? m.tags["artist"] : "";
            if (s.cleanTitles) { raw = stripJunk(raw); stem = stripJunk(stem); }
            CleanName n = splitName(raw, who);
            if (f.embedTags && m.tags.count("title")) {
                if (n.title != m.tags["title"]) change["title"] = n.title;
                if (!n.artist.empty() && n.artist != who) change["artist"] = n.artist;
            }
            if (s.dropArtist) {
                std::string last = f.fileName.substr(f.fileName.find_last_of('/') + 1), song, whole = safeFileName(raw);
                size_t at = whole.empty() ? std::string::npos : stem.rfind(whole);
                if (last == "%(title)s") song = safeFileName(splitName(stem, who).title);
                else if (at != std::string::npos) { song = stem; song.replace(at, whole.size(), safeFileName(n.title)); } // the user's own name pattern stays
                if (!song.empty()) stem = song;
            }
        }
        std::string pic;
        if (s.findTags && f.audioOnly && f.embedTags && !j->local && !e.on && m.tags.count("title")) {
            { Lock l(mutex); j->step = "Looking up tags"; j->speed = 0; j->eta = -1; }
            CleanName q = cleanName(m.tags["title"], m.tags.count("artist") ? m.tags["artist"] : "");
            std::string problem;
            SongInfo i = songs.find(q.artist, q.title, fullLength > 0 ? fullLength : m.duration, work, &j->cancel, problem);
            if (j->cancel) return finish(Job::Cancelled, "");
            if (i.found) {
                const std::pair<const char*, const std::string*> want[] = {{"artist", &i.artist}, {"album", &i.album}, {"album_artist", &i.albumArtist}, {"date", &i.date}, {"track", &i.track}, {"disc", &i.disc}, {"genre", &i.genre}};
                for (auto& [k, v] : want) if (!v->empty() && (m.tags.count(k) ? m.tags[k] : "") != *v) change[k] = *v;
                // A square cover from the site is the artist's own. A widescreen video still is not a cover.
                int cw = m.coverW, ch = m.coverH;
                if (m.cover < 0 && !cover.empty()) { MediaInfo p = probe(t, S(cover), &j->cancel); cw = p.width; ch = p.height; }
                bool square = cw > 0 && std::abs(cw - ch) <= cw / 20;
                fs::path art = work / "album.jpg";
                if (f.embedCover && !square && songs.cover(i, art, &j->cancel)) pic = S(art);
            }
            Lock l(mutex);
            log(i.found ? "MusicBrainz: " + i.artist + ", " + (i.album.empty() ? "no album" : i.album) + (i.track.empty() ? "" : ", track " + i.track)
                        : problem.empty() ? "MusicBrainz doesn't know this one, so the site's own tags stay." : "MusicBrainz couldn't be reached (" + problem + "), so the site's own tags stay.");
        }
        if (e.on && !e.cover.empty()) {
            fs::path to = work / "own-cover.jpg";
            auto r = runProcess({S(t.ffmpeg), "-hide_banner", "-loglevel", "error", "-nostdin", "-y", "-i", e.cover, "-frames:v", "1", "-vf", "scale=w='min(1500,iw)':h=-1", "-pix_fmt", "yuvj420p", "-q:v", "2", S(to)}, nullptr, &j->cancel);
            if (r.started && r.exitCode == 0) pic = S(to);
            else { Lock l(mutex); log("The chosen cover picture couldn't be read, so the original one stays."); }
        }
        if ((vorbis || ext == "mkv") && pic.empty() && f.embedCover) { // copying would drop the cover in these, so it's put back by hand
            if (m.cover >= 0) {
                fs::path to = work / (m.coverCodec == "png" ? "old-cover.png" : "old-cover.jpg");
                if (!change.empty() && runProcess({S(t.ffmpeg), "-hide_banner", "-loglevel", "error", "-nostdin", "-y", "-i", S(media), "-map", "0:" + std::to_string(m.cover), "-c", "copy", "-f", "image2", "-update", "1", S(to)}, nullptr, &j->cancel).exitCode == 0) pic = S(to);
            } else if (vorbis && !cover.empty()) pic = S(cover);
        }
        static const std::set<std::string> can{"mp3", "m4a", "flac", "opus", "ogg", "mp4", "mkv"};
        if (!can.count(ext)) pic.clear();
        if (j->cancel) return finish(Job::Cancelled, "");
        if ((!change.empty() || !pic.empty()) && m.ok) {
            { Lock l(mutex); j->step = "Writing tags"; j->eta = -1; }
            fs::path tagged = work / ("tagged." + ext), meta = work / "tags.txt";
            if (vorbis) {
                auto all = m.tags;
                for (auto& [k, v] : change) all[k] = v;
                all.erase("metadata_block_picture"); all.erase("encoder");
                if (!pic.empty()) {
                    std::string img;
                    readFile(P(pic), img);
                    MediaInfo p = probe(t, pic, &j->cancel);
                    all["METADATA_BLOCK_PICTURE"] = pictureBlock(img, pic.ends_with(".png") ? "image/png" : "image/jpeg", p.width, p.height);
                }
                writeFileAtomic(meta, metadataFile(all));
            }
            Args a = tagArgs(t, m, ext, S(media), pic, change, S(meta), S(tagged));
            logCommand(a);
            auto r = runProcess(a, [&](const std::string& line, bool isErr) { if (isErr) { Lock l(mutex); log(line); } }, &j->cancel);
            if (j->cancel) return finish(Job::Cancelled, "");
            if (r.started && r.exitCode == 0) { fs::remove(media, ec); fs::rename(tagged, media, ec); }
            else { Lock l(mutex); log("Writing the tags didn't work, so the file keeps its original ones."); }
        }
        if (stem != S(media.stem())) { // side files such as subtitles take the new name too
            std::string was = S(media.stem());
            std::vector<fs::path> all;
            for (auto& x : fs::directory_iterator(media.parent_path(), ec)) if (x.is_regular_file()) all.push_back(x.path());
            for (auto& p : all) {
                std::string n = S(p.filename());
                if (n.rfind(was, 0) != 0) continue;
                fs::path to = p.parent_path() / P(stem + n.substr(was.size()));
                std::error_code e2;
                fs::rename(p, to, e2);
                if (!e2 && p == media) media = to;
            }
        }
    }

    // Step 4: move everything to its final place
    if (!j->subdir.empty()) outDir /= P(safeFileName(j->subdir));
    std::string result;
    std::vector<fs::path> files;
    for (auto& e : fs::recursive_directory_iterator(root, ec)) if (e.is_regular_file()) files.push_back(e.path());
    for (auto& p : files) {
        fs::path to = outDir / fs::relative(p, root, ec);
        fs::create_directories(to.parent_path(), ec);
        std::error_code same;
        bool isSource = j->local && fs::equivalent(to, P(j->source), same); // never replace the original
        if (fs::exists(to, ec)) {
            if (s.ifExists == 2 && !isSource) { if (p == media) result = S(to); continue; }
            if (s.ifExists == 0 || isSource) to = freeName(to);
            else fs::remove(to, ec);
        }
        std::error_code mv;
        fs::rename(p, to, mv);
        if (mv) return finish(Job::Failed, "Couldn't save " + S(to.filename()) + ". Is it open in another program?");
        if (p == media) result = S(to);
    }
    { Lock l(mutex); j->result = result; if (!j->local) j->title = S(P(result).stem()); }
    finish(Job::Done, "");
}

// ================================================================= helpers

void Engine::installTools(bool onlyYtdlp) {
    Lock l(mutex);
    if (installing) return;
    installing = true;
    installError.clear();
    installStep = "Starting";
    installProgress = 0;
    background++;
    std::thread([this, onlyYtdlp] {
        doInstall(onlyYtdlp);
        findTools();
        { Lock l(mutex); installing = false; installStep.clear(); }
        wake.notify_all();
        background--;
    }).detach();
}

void Engine::doInstall(bool onlyYtdlp) {
    struct Item { const char *label, *url, *sums, *asset; std::vector<const char*> exes; };
    static const std::string gh = "https://github.com/";
    static const std::vector<Item> items = {
        {"Downloader (yt-dlp)", "yt-dlp/yt-dlp/releases/latest/download/yt-dlp_win.zip", "yt-dlp/yt-dlp/releases/latest/download/SHA2-256SUMS", "yt-dlp_win.zip", {}},
        {"Script engine (Deno)", "denoland/deno/releases/latest/download/deno-x86_64-pc-windows-msvc.zip", "denoland/deno/releases/latest/download/deno-x86_64-pc-windows-msvc.zip.sha256sum", "deno-x86_64-pc-windows-msvc.zip", {"deno.exe"}},
        {"Converter (FFmpeg)", "yt-dlp/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl.zip", "yt-dlp/FFmpeg-Builds/releases/download/latest/checksums.sha256", "ffmpeg-master-latest-win64-gpl.zip", {"ffmpeg.exe", "ffprobe.exe"}},
    };
    fs::path bin = dataDir() / "bin";
    std::error_code ec;
    fs::create_directories(bin, ec);
    std::string proxy;
    { Lock l(mutex); proxy = trim(cfg.proxy); }
    auto fail = [&](const std::string& e) { Lock l(mutex); installError = e; };
    for (auto& it : items) {
        { Lock l(mutex); installStep = it.label; installProgress = 0; }
        fs::path tmp = bin / (std::string(it.asset) + ".download"), sums = bin / "sums.tmp";
        std::string e = httpDownload(gh + it.sums, sums, proxy, nullptr, &stopAll);
        if (e.empty()) e = httpDownload(gh + it.url, tmp, proxy, [&](double p) { Lock l(mutex); installProgress = (float)p; }, &stopAll);
        if (!e.empty()) return fail(std::string(it.label) + " didn't download: " + e);
        // Compare with the checksum the project publishes, so a damaged or swapped file is never run.
        std::string text, want;
        readFile(sums, text);
        fs::remove(sums, ec);
        std::string have = sha256File(tmp);
        std::stringstream ss(lower(text));
        std::string line;
        bool single = std::string(it.sums).ends_with(".sha256sum");
        while (std::getline(ss, line)) {
            std::stringstream ls(line);
            std::string w, last;
            std::string hash;
            while (ls >> w) { if (w.size() == 64 && w.find_first_not_of("0123456789abcdef") == std::string::npos) hash = w; last = w; }
            if (!last.empty() && last[0] == '*') last.erase(0, 1);
            if (!hash.empty() && (single || last == it.asset)) want = hash;
        }
        if (want.empty() || want != have) { fs::remove(tmp, ec); return fail(std::string(it.label) + " failed its safety check. Try again in a minute."); }
        { Lock l(mutex); installStep = std::string(it.label) + ", unpacking"; installProgress = 1; }
        bool ok = true;
        if (it.exes.empty()) {
            // Wait for running downloads to end, and keep new ones back during the swap.
            {
                Lock l(mutex);
                if (active || looking) installStep = std::string(it.label) + ", waiting for downloads to finish";
                holdStarts = true;
                while ((active || looking) && !quit) wake.wait_for(l, std::chrono::milliseconds(300));
                if (quit) return;
            }
            fs::path dir = bin / "yt-dlp", fresh = bin / "yt-dlp.new", old = bin / "yt-dlp.old";
            fs::remove_all(fresh, ec);
            fs::remove_all(old, ec);
            ok = unzipAll(tmp, fresh) && fs::exists(fresh / "yt-dlp.exe", ec);
            if (ok) {
                if (fs::exists(dir, ec)) { fs::rename(dir, old, ec); ok = !ec; }
                if (ok) { fs::rename(fresh, dir, ec); ok = !ec; }
                if (!ok && !fs::exists(dir, ec)) fs::rename(old, dir, ec); // put the working copy back
            }
            fs::remove_all(old, ec);
            fs::remove_all(fresh, ec);
            fs::remove(tmp, ec);
            if (ok) writeFileAtomic(bin / "yt-dlp.sha256", want);
            { Lock l(mutex); holdStarts = false; }
            wake.notify_all();
        } else {
            for (auto* x : it.exes) {
                fs::path part = bin / (std::string(x) + ".new");
                ok = ok && unzipNamed(tmp, x, part);
                if (ok) { fs::remove(bin / x, ec); fs::rename(part, bin / x, ec); ok = !ec; }
            }
            fs::remove(tmp, ec);
        }
        if (!ok) return fail(std::string(it.label) + " couldn't be saved. Stop running downloads and try again.");
        if (onlyYtdlp) return;
    }
}

// ================================================================= updates

bool newerVersion(const std::string& a, const std::string& b) {
    std::stringstream x(a), y(b);
    std::string p, q;
    for (int i = 0; i < 4; i++) {
        int m = std::getline(x, p, '.') ? atoi(p.c_str()) : 0, n = std::getline(y, q, '.') ? atoi(q.c_str()) : 0;
        if (m != n) return m > n;
    }
    return false;
}

// One line: "1.2.34 <sha256 of Spool.exe>"
bool parseUpdateFile(const std::string& text, std::string& version, std::string& sha) {
    std::stringstream ss(text);
    if (!(ss >> version >> sha)) return false;
    sha = lower(sha);
    return version.find_first_not_of("0123456789.") == std::string::npos && version[0] != '.' && sha.size() == 64 && sha.find_first_not_of("0123456789abcdef") == std::string::npos;
}

void Engine::checkAppUpdate() { Lock l(mutex); checkNow = true; wake.notify_all(); }

// Compares the installed downloader with the checksum of the newest one.
bool Engine::ytdlpIsOld() {
    fs::path bin = dataDir() / "bin", sums = bin / "latest.tmp";
    std::error_code ec;
    if (!fs::exists(bin / "yt-dlp" / "yt-dlp.exe", ec)) return false; // not set up yet, or the user's own copy
    std::string proxy, text, mine;
    { Lock l(mutex); proxy = trim(cfg.proxy); }
    std::string err = httpDownload("https://github.com/yt-dlp/yt-dlp/releases/latest/download/SHA2-256SUMS", sums, proxy, nullptr, &stopAll);
    readFile(sums, text);
    fs::remove(sums, ec);
    if (!err.empty()) return false;
    readFile(bin / "yt-dlp.sha256", mine);
    return text.find("yt-dlp_win.zip") != std::string::npos && (trim(mine).empty() || text.find(trim(mine)) == std::string::npos);
}

void Engine::updateLoop() {
    using clock = std::chrono::steady_clock;
    Lock l(mutex);
    wake.wait_for(l, std::chrono::seconds(4), [&] { return quit; });
    std::error_code ec;
    if (!quit && canUpdateApp()) { // the previous version, left behind by the last update
        fs::path old = exePath();
        old += ".old";
        fs::remove(old, ec);
    }
    auto nextApp = clock::now(), nextTools = nextApp;
    while (!quit) {
        bool asked = checkNow;
        checkNow = false;
        if (canUpdateApp() && appUpdate != UpReady && (asked || (cfg.updateApp && clock::now() >= nextApp))) {
            nextApp = clock::now() + std::chrono::hours(3);
            l.unlock();
            updateApp();
            l.lock();
            continue;
        }
        if (cfg.updateTools && !installing && tools.ready() && clock::now() >= nextTools) {
            nextTools = clock::now() + std::chrono::hours(12);
            l.unlock();
            bool old = ytdlpIsOld();
            if (old) installTools(true);
            l.lock();
            continue;
        }
        wake.wait_for(l, std::chrono::seconds(60), [&] { return quit || checkNow; });
    }
}

// Downloads a newer Spool.exe and puts it where the running one is. Windows lets a running
// program be renamed, so the new version is simply there the next time Spool opens.
void Engine::updateApp() {
    std::string proxy;
    { Lock l(mutex); proxy = trim(cfg.proxy); appUpdate = UpChecking; appUpdateError.clear(); }
    auto done = [&](AppUpdate st, const std::string& err = "") { Lock l(mutex); appUpdate = st; appUpdateError = err; appUpdateChecked = true; };
    std::string base = kUpdateBase, text, version, sha;
    std::error_code ec;
    fs::path info = dataDir() / "update.tmp", exe = exePath(), fresh = exe, old = exe;
    fresh += ".new";
    old += ".old";
    fs::create_directories(dataDir(), ec);
    std::string err = httpDownload(base + "/version.txt", info, proxy, nullptr, &stopAll);
    readFile(info, text);
    fs::remove(info, ec);
    if (!err.empty()) return done(UpFailed, "Couldn't check for a new version: " + err);
    if (!parseUpdateFile(text, version, sha)) return done(UpFailed, "The update information online is damaged.");
    if (!newerVersion(version, kAppVersion)) return done(UpIdle);
    { Lock l(mutex); appUpdate = UpDownloading; appUpdateVersion = version; }
    err = httpDownload(base + "/Spool.exe", fresh, proxy, nullptr, &stopAll);
    if (!err.empty()) { fs::remove(fresh, ec); return done(UpFailed, "Version " + version + " didn't download: " + err); }
    if (sha256File(fresh) != sha) { fs::remove(fresh, ec); return done(UpFailed, "Version " + version + " failed its safety check, so it wasn't installed."); }
    fs::remove(old, ec);
    fs::rename(exe, old, ec);
    if (!ec) {
        fs::rename(fresh, exe, ec);
        if (ec) { std::error_code back; fs::rename(old, exe, back); }
    }
    if (ec) { fs::remove(fresh, ec); return done(UpFailed, "Spool can't replace itself in this folder. Move it somewhere like Documents."); }
    done(UpReady);
}

// ================================================================= history

void Engine::indexHistory(size_t i) {
    const HistoryItem& h = history[i];
    if (h.local) return;
    byKey.emplace(h.key, i);
    std::string k = linkKey(h.url);
    if (k != h.key) byKey.emplace(k, i);
}

void Engine::addHistory(const Job& j) {
    HistoryItem h;
    h.key = j.key; h.url = j.source; h.result = j.result; h.title = S(P(j.result).stem()); h.local = j.local; h.audio = j.format.audioOnly;
    h.format = S(P(j.result).extension()).substr(j.result.empty() ? 0 : 1);
    h.when = nowSeconds();
    if (history.size() >= 50000) { history.erase(history.begin(), history.begin() + 5000); byKey.clear(); for (size_t i = 0; i < history.size(); i++) indexHistory(i); }
    history.push_back(h);
    indexHistory(history.size() - 1);
    onDisk.erase(h.result);
    historyDirty = true;
}

bool Engine::fileThere(const std::string& path) {
    long long now = nowSeconds();
    auto& c = onDisk[path];
    if (c.second < now - 5) { std::error_code ec; c = {fs::exists(P(path), ec), now}; }
    return c.first;
}

const HistoryItem* Engine::owned(const std::string& key, const std::string& url, bool audio) {
    const HistoryItem* best = nullptr;
    for (const std::string& k : {key, linkKey(url)}) {
        auto [a, b] = byKey.equal_range(k);
        for (auto i = a; i != b; ++i) {
            const HistoryItem& h = history[i->second];
            if (h.audio != audio || (best && best->when >= h.when)) continue;
            if (fileThere(h.result)) best = &h;
        }
    }
    return best;
}

void Engine::removeHistory(size_t i) {
    Lock l(mutex);
    if (i >= history.size()) return;
    history.erase(history.begin() + (long)i);
    byKey.clear();
    for (size_t k = 0; k < history.size(); k++) indexHistory(k);
    historyDirty = true;
}
void Engine::clearHistory() { Lock l(mutex); history.clear(); byKey.clear(); historyDirty = true; }

void Engine::save(bool force) {
    std::string a, b;
    {
        Lock l(mutex);
        if (historyDirty.exchange(false)) a = historyText(history);
        if (sessionDirty.exchange(false) || force) {
            Session s;
            int done = 0;
            for (auto it = jobs.rbegin(); it != jobs.rend(); ++it) {
                auto& j = **it;
                if (j.state == Job::Done && ++done > 200) continue; // older ones are in the history
                int st = j.state == Job::Running ? (int)Job::Queued : (int)j.state;
                s.jobs.push_back({j.uid, j.key, j.source, j.outDir, j.subdir, j.title, j.error, j.result, j.local, st, j.format, j.tags});
            }
            std::reverse(s.jobs.begin(), s.jobs.end());
            for (auto& c : cards) s.cards.push_back({c->url, c->local, c->maxHeight, c->cutFrom, c->cutTo, c->tags});
            for (auto& f : follows) s.follows.push_back(*f);
            b = sessionText(s);
        }
    }
    if (!a.empty()) saveLibraryFile("history.json", a);
    if (!b.empty()) saveLibraryFile("session.json", b);
}

void Engine::addFiles(const std::vector<std::string>& paths) {
    Lock l(mutex);
    for (auto& p : paths) {
        if (std::any_of(cards.begin(), cards.end(), [&](auto& c) { return c->url == p; })) continue;
        auto c = std::make_shared<LinkCard>();
        c->id = nextId++;
        c->url = p;
        c->local = true;
        cards.insert(cards.begin(), c);
        lookups.push_back(c);
    }
    touch();
    wake.notify_all();
}

// =============================================================== following

void Engine::follow(int cardId, const Format& base, bool everything, bool ownFolder) {
    Lock l(mutex);
    for (auto& c : cards) {
        if (c->id != cardId || !c->isList) continue;
        auto f = std::make_shared<Follow>();
        f->uid = newUid();
        f->url = c->url;
        f->title = c->title;
        f->format = c->fit(base);
        if (ownFolder) f->subdir = safeFileName(c->title);
        f->total = (int)c->entries.size();
        f->lastCheck = nowSeconds();
        f->baseline = c->entries.size() >= 1000; // the lookup stops there, so the rest still has to be noted
        for (auto& e : c->entries) f->seen.insert(e.key);
        if (everything)
            for (auto& e : c->entries) {
                if (cfg.warnOwned && owned(e.key, e.url, f->format.audioOnly)) continue;
                queueUrl(e.url, e.title, f->format, e.key);
                jobs.back()->subdir = f->subdir;
                f->fetched++;
            }
        std::erase_if(follows, [&](auto& x) { return x->url == f->url; });
        follows.push_back(f);
        touch();
        removeCard(cardId);
        return;
    }
}

void Engine::checkFollow(const std::string& uid) {
    Lock l(mutex);
    for (auto& f : follows) if (f->uid == uid || uid.empty()) f->lastCheck = 0;
    wake.notify_all();
}
void Engine::removeFollow(const std::string& uid) { Lock l(mutex); std::erase_if(follows, [&](auto& f) { return f->uid == uid; }); touch(); }

void Engine::followLoop() {
    Lock l(mutex);
    wake.wait_for(l, std::chrono::seconds(6), [&] { return quit; });
    while (!quit) {
        std::shared_ptr<Follow> due;
        if (tools.ready() && !holdStarts)
            for (auto& f : follows) if (!f->paused && nowSeconds() - f->lastCheck >= cfg.followHours * 3600LL) { due = f; break; }
        if (!due) { wake.wait_for(l, std::chrono::seconds(30)); continue; }
        due->checking = true;
        due->lastCheck = nowSeconds();
        looking++;
        Args a = baseArgs(cfg, tools);
        for (auto* x : {"-J", "--flat-playlist", "--no-playlist", "--playlist-end", "20000", "--"}) a.push_back(x);
        a.push_back(due->url);
        l.unlock();
        std::string out, err;
        auto r = runProcess(a, [&](const std::string& s, bool isErr) { if (!isErr) out += s; else if (s.rfind("ERROR:", 0) == 0) err = s; }, &stopAll);
        json j = json::parse(out, nullptr, false);
        LinkCard c;
        c.url = due->url;
        if (j.is_object()) parseLookup(j, c);
        l.lock();
        looking--;
        due->checking = false;
        wake.notify_all();
        if (quit) break;
        bool still = std::find(follows.begin(), follows.end(), due) != follows.end();
        if (!still) continue;
        touch();
        if (!r.started || !j.is_object() || !c.isList) { due->error = r.started ? friendlyError(err) : r.error; continue; }
        due->error.clear();
        due->total = (int)c.entries.size();
        for (auto& e : c.entries) {
            bool fresh = !due->seen.count(e.key) && !due->seen.count(linkKey(e.url));
            due->seen.insert(e.key);
            if (!fresh || due->baseline || (cfg.warnOwned && owned(e.key, e.url, due->format.audioOnly))) continue;
            queueUrl(e.url, e.title, due->format, e.key);
            jobs.back()->subdir = due->subdir;
            due->fetched++;
        }
        due->baseline = false;
    }
}

// ================================================================= preview

void Engine::openPreview(int cardId) {
    Lock l(mutex);
    closePreview();
    for (auto& c : cards) {
        if (c->id != cardId) continue;
        preview = std::make_shared<Preview>();
        preview->cardId = cardId;
        background++;
        std::thread([this, p = preview, src = c->url, local = c->local, d = c->duration] { loadPreview(p, src, local, d); background--; }).detach();
    }
}
void Engine::closePreview() { Lock l(mutex); if (preview) preview->cancel = true; preview.reset(); }

void Engine::loadPreview(std::shared_ptr<Preview> p, std::string source, bool local, double duration) {
    auto fail = [&](const std::string& e) { Lock l(mutex); p->error = e; p->state = Preview::Failed; };
    if (duration > 4 * 3600) return fail("This is too long to load here. Type the times under Cut instead.");
    fs::path dir = dataDir() / "preview" / newUid();
    std::error_code ec;
    fs::create_directories(dir, ec);
    struct Clean { fs::path d; ~Clean() { std::error_code e; fs::remove_all(d, e); } } clean{dir};
    Tools t;
    Args a;
    { Lock l(mutex); t = tools; a = baseArgs(cfg, t); }
    std::string file = source;
    if (!local) {
        // The lightest sound that's still good enough to hear where to cut.
        for (auto* x : {"--no-playlist", "-f", "ba[abr<=100]/wa/ba/b", "-o", "sound.%(ext)s", "-P"}) a.push_back(x);
        for (auto& x : {S(dir), std::string("--"), source}) a.push_back(x);
        std::string err;
        auto r = runProcess(a, [&](const std::string& s, bool e) { if (e && s.rfind("ERROR:", 0) == 0) err = s; }, &p->cancel);
        if (p->cancel) return;
        if (!r.started || r.exitCode != 0) return fail(friendlyError(err));
        file.clear();
        for (auto& x : fs::directory_iterator(dir, ec)) if (x.is_regular_file()) file = S(x.path());
        if (file.empty()) return fail("The sound couldn't be loaded.");
    }
    auto pcm = std::make_shared<Pcm>();
    bool lengthy = duration > 15 * 60; // keep memory use sensible for long mixes
    pcm->rate = lengthy ? 16000 : 32000;
    pcm->channels = lengthy ? 1 : 2;
    fs::path raw = dir / "sound.raw";
    auto r = runProcess({S(t.ffmpeg), "-hide_banner", "-loglevel", "error", "-nostdin", "-y", "-i", file, "-vn", "-f", "s16le", "-ac", std::to_string(pcm->channels), "-ar", std::to_string(pcm->rate), S(raw)}, nullptr, &p->cancel);
    if (p->cancel) return;
    std::string data;
    if (!r.started || r.exitCode != 0 || !readFile(raw, data) || data.size() < 4) return fail("There's no sound in this one that can be played.");
    pcm->samples.resize(data.size() / 2 / pcm->channels * pcm->channels);
    memcpy(pcm->samples.data(), data.data(), pcm->samples.size() * 2);
    pcm->buildPeaks();
    Lock l(mutex);
    p->pcm = pcm;
    p->state = Preview::Ready;
}

// =================================================================== tags

void Engine::findTagsFor(int cardId) {
    Lock l(mutex);
    for (auto& c : cards) {
        if (c->id != cardId || c->finding) continue;
        c->finding = true;
        c->foundNote.clear();
        background++;
        std::thread([this, c, artist = c->tags.artist, title = c->tags.title, d = c->duration, t = tools] {
            fs::path dir = dataDir() / "covers", art;
            std::error_code ec;
            fs::create_directories(dir, ec);
            std::string problem;
            CleanName q = cleanName(title, artist);
            SongInfo i = songs.find(q.artist, q.title, d, dir, &c->cancel, problem);
            std::string thumb;
            { Lock k(mutex); thumb = c->thumbFile; }
            if (i.found) {
                MediaInfo p = thumb.empty() ? MediaInfo{} : probe(t, thumb, &c->cancel);
                bool square = p.width > 0 && std::abs(p.width - p.height) <= p.width / 20;
                art = dir / (newUid() + ".jpg");
                if (square || !songs.cover(i, art, &c->cancel)) art.clear();
            }
            {
                Lock k(mutex);
                c->finding = false;
                if (i.found) {
                    TagEdit& e = c->tags;
                    e.on = true;
                    e.title = q.title; e.artist = i.artist;
                    if (!i.album.empty()) { e.album = i.album; e.albumArtist = i.albumArtist; }
                    if (!i.date.empty()) e.year = i.date.substr(0, 4);
                    if (!i.track.empty()) e.track = i.track;
                    if (!i.genre.empty()) e.genre = i.genre;
                    if (!art.empty()) e.cover = S(art);
                    c->foundNote = "Found it on MusicBrainz.";
                    touch();
                } else c->foundNote = problem.empty() ? "MusicBrainz doesn't know this song. Check the title and artist, or fill it in yourself." : "MusicBrainz couldn't be reached: " + problem;
            }
            background--;
        }).detach();
    }
}
