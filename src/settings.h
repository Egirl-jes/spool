// Everything the user can change, and how it is saved.
#pragma once
#include "json.hpp"
#include <string>
#include <vector>

// How one download or file should come out.
struct Format {
    std::string name = "Custom";
    bool audioOnly = false;

    // Video
    std::string container = "mp4";      // mp4 mkv webm mov avi
    int maxHeight = 0;                  // 0 = best the video has
    int maxFps = 0;                     // 0 = no limit
    std::string preferCodec = "any";    // any h264 vp9 av1
    bool allowHdr = true;
    std::string reencode = "none";      // none h264 h265 av1
    std::string encoder = "auto";       // auto cpu nvenc amf qsv
    bool compat = true;                 // MP4 and MOV: make sure any player opens it (H.264 + AAC)
    int quality = 20;                   // CRF style: lower is better
    int encodeSpeed = 1;                // 0 fast, 1 balanced, 2 smaller file

    // Audio
    std::string audioFormat = "mp3";    // mp3 m4a opus ogg flac wav original
    int bitrate = 320;
    bool vbr = false;                   // mp3 only
    int vbrQuality = 0;                 // 0 best .. 9
    int bitDepth = 16;                  // flac, wav
    int sampleRate = 0;                 // 0 = keep
    int channels = 0;                   // 0 = keep
    float gainDb = 0;
    bool normalize = false;
    float lufs = -14;
    float fadeIn = 0, fadeOut = 0;
    float speed = 1;                    // audio only
    bool keepPitch = true;

    // Cut
    std::string start, end;
    bool exactCut = false;

    // Extras
    bool embedCover = true, embedTags = true, embedChapters = true;
    bool saveCover = false;
    bool subtitles = false, autoSubtitles = false, saveSubtitles = false;
    std::string subLangs = "en";

    std::string fileName = "%(title)s";
    std::string extraYtdlp, extraFfmpeg;

    bool compatOn() const { return compat && !audioOnly && (container == "mp4" || container == "mov") && reencode == "none"; }
    int heightLimit() const { return maxHeight ? maxHeight : compatOn() ? 2160 : 0; } // H.264 stops at 4K in practice
    std::string ext() const { return audioOnly ? audioFormat : container; }
};

struct Color { float r = 0, g = 0, b = 0; };

struct Theme {
    std::string name = "Oxide";
    int style = 0;                      // 0 modern, 1 legacy (toolbar, drop-downs, group boxes, status bar)
    Color bg, panel, control, text, muted, accent, onAccent, good, bad;
    Color field{-1, -1, -1};            // text boxes and lists; below 0 = same as control
    Color line{-1, -1, -1};             // outlines; below 0 = worked out from control and text
    float rounding = 8;                 // panels; the three below follow it when below 0
    float roundControls = -1, roundBars = -1, roundPictures = -1;
    float border = 0, controlBorder = 0; // outline thickness
    bool raised = false;                // 3D buttons
    float scrollbar = 10;
    float spacing = 1, fontSize = 16, opacity = 1;
    std::string font;                   // path; empty = system default
    std::string bgImage;
    float bgDim = 0.6f;                 // how strongly the background colour covers the image
    int progressStyle = 0;              // 0 solid, 1 blocks, 2 thin line
};

struct Settings {
    int version = 2;
    Format format;
    std::vector<Format> presets;
    Theme theme;
    Theme otherTheme;                   // what the Modern / Legacy switch goes back to
    std::vector<Theme> themes;          // the user's saved themes

    std::string appTitle = "Spool";
    int menuPosition = 2;               // 0 left, 1 right, 2 top
    bool showThumbs = true;
    bool compactQueue = false;
    bool spinLogo = true;
    bool formatOnLeft = false;

    std::string audioDir, videoDir;
    int parallelJobs = 2;
    int fragments = 4;
    std::string speedLimit;             // e.g. 5M
    std::string proxy;
    int ifExists = 0;                   // 0 keep both, 1 replace, 2 skip
    bool startNow = true;
    bool skipLookup = false;
    bool watchClipboard = false;
    bool soundWhenDone = true;
    bool cleanTitles = true;            // sound downloads: drop "(Official Video)", split "Artist - Song"
    bool findTags = true;               // sound downloads: album, track number, date and genre from MusicBrainz
    bool dropArtist = false;            // sound downloads: "Artist - Song" is saved as just "Song"
    bool warnOwned = true;              // point out tracks that are already in the history
    int followHours = 6;
    bool updateApp = true, updateTools = true;
    int winW = 960, winH = 600;
};

std::vector<Theme> builtInThemes();
std::vector<Format> builtInPresets();

Settings loadSettings();
std::string settingsText(const Settings& s);
bool saveSettings(const Settings& s);
nlohmann::json formatToJson(const Format& f);
Format formatFromJson(const nlohmann::json& j);
bool sameFormat(const Format& a, const Format& b);
void sanitize(Format& f);
void sanitize(Theme& t);

std::string themeToText(const Theme& t);
bool themeFromText(const std::string& s, Theme& out);
