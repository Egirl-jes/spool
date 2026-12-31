// Looks songs up on MusicBrainz (open data) and picks the release a tagger would pick.
#pragma once
#include "json.hpp"
#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>

struct SongInfo {
    bool found = false;
    std::string title, artist, album, albumArtist, date, track, disc, genre;
    std::string artistId, groupId, releaseId;
};

// Only accepts a recording whose artist, title and length all fit. duration 0 = unknown.
SongInfo pickSong(const nlohmann::json& answer, const std::string& artist, const std::string& title, double duration);
std::string withoutGuests(const std::string& title); // "Song (feat. X)" -> "Song"
std::string urlEncode(const std::string& s);

class SongFinder {
public:
    // Saves an address to a file, returns "" or the reason it failed.
    std::function<std::string(const std::string& url, const std::filesystem::path& to, const std::atomic<bool>* cancel)> fetch;
    int pauseMs = 1100;                 // MusicBrainz allows one question per second

    SongInfo find(const std::string& artist, const std::string& title, double duration, const std::filesystem::path& scratch,
                  const std::atomic<bool>* cancel, std::string& problem);
    bool cover(const SongInfo& s, const std::filesystem::path& to, const std::atomic<bool>* cancel);

private:
    std::mutex line;                    // one request at a time
    std::map<std::string, std::string> genres; // by MusicBrainz id
    long long lastMs = 0;
    nlohmann::json ask(const std::string& path, const std::filesystem::path& scratch, const std::atomic<bool>* cancel, std::string& problem);
    std::string genreOf(const std::string& kind, const std::string& id, const std::filesystem::path& scratch, const std::atomic<bool>* cancel);
};
