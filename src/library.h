// What Spool remembers between runs: history, the list on the Home page, and followed playlists.
// Also the small text helpers behind tag editing.
#pragma once
#include "settings.h"
#include <map>
#include <set>

// The user's own tags for one download. Only used when `on` is set.
struct TagEdit {
    bool on = false;
    std::string title, artist, album, albumArtist, genre, year, track;
    std::string fileName;           // without extension; empty = keep
    std::string cover;              // path of a picture to use; empty = keep
};

struct HistoryItem {
    std::string key, url, title, result, format;
    bool audio = true, local = false;
    long long when = 0;             // seconds since 1970
};

struct Follow {
    std::string uid, url, title, subdir;
    Format format;
    bool paused = false;
    bool baseline = false;          // the next check only notes what's there, it downloads nothing
    long long lastCheck = 0;
    int total = 0, fetched = 0;     // tracks in the playlist, tracks Spool has grabbed from it
    std::string error;
    std::set<std::string> seen;     // keys of tracks that were already there or already grabbed
    bool checking = false;          // not saved
};

struct SavedJob {
    std::string uid, key, source, outDir, subdir, title, error, result;
    bool local = false;
    int state = 0;
    Format format;
    TagEdit tags;
};
struct SavedCard { std::string url; bool local = false; int maxHeight = -1; double cutFrom = 0, cutTo = 0; TagEdit tags; };

struct Session { std::vector<SavedJob> jobs; std::vector<SavedCard> cards; std::vector<Follow> follows; };

Session loadSession();
std::string sessionText(const Session& s);
std::vector<HistoryItem> loadHistory();
std::string historyText(const std::vector<HistoryItem>& h);
bool saveLibraryFile(const char* name, const std::string& text); // "session.json", "history.json"

std::string linkKey(const std::string& url);  // the same track always gives the same key, however the link is written
std::string plainName(const std::string& s);  // for comparing names
std::string newUid();
long long nowSeconds();
std::string dateText(long long when);         // "30 Dec 2026"
std::string agoText(long long when);          // "2 hours ago"

struct CleanName { std::string artist, title; };
std::string stripJunk(const std::string& s);                                    // drops "(Official Video)" and the like
CleanName splitName(const std::string& title, const std::string& uploader);     // splits "Artist - Song"
CleanName cleanName(const std::string& title, const std::string& uploader);     // both
std::string safeFileName(std::string s);

// The body of a FLAC-style picture block, base64 encoded, which is how Opus and OGG files carry a cover.
std::string pictureBlock(const std::string& image, const std::string& mime, int w, int h);
std::string metadataFile(const std::map<std::string, std::string>& tags);       // ffmpeg's text format
