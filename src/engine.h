// Looks up links, runs the queue, and turns a Format into yt-dlp / ffmpeg command lines.
#pragma once
#include "library.h"
#include "player.h"
#include "settings.h"
#include "songinfo.h"
#include "util.h"

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

struct Quality {
    int height = 0;            // short side of the picture, what the size limit compares against
    int fps = 0;
    bool hdr = false;
    double bytes = 0;          // rough download size including audio, 0 = unknown
    std::string label;         // "2160p60"
};

struct ListEntry { std::string url, title, key; double duration = 0; bool selected = true; };

struct LinkCard {
    int id = 0;
    std::string url;                // link or local path
    bool local = false;
    std::string key;                // identifies the track in the history
    enum State { Looking, Ready, Failed } state = Looking;
    std::string error, title, uploader;
    std::string album, genre, year, trackNo, trackArtist, trackTitle; // tags the site knows about
    double duration = 0;
    std::vector<Quality> qualities; // best first
    std::string audioInfo;          // "opus, 130 kbps"
    bool isList = false;
    std::vector<ListEntry> entries;
    std::string thumbFile;
    int maxHeight = -1;             // this link's own choice; -1 = follow the format panel
    TagEdit tags;
    bool finding = false;           // a tag search is running
    std::string foundNote;          // what came of it
    double cutFrom = 0, cutTo = 0;  // from the trimmer; cutTo 0 = the end
    std::atomic<bool> cancel{false};

    // The user's format, adjusted to what this link can give (its own quality choice, sound only).
    Format fit(Format f) const;
};

struct Job {
    int id = 0;
    std::string uid = newUid();     // names its work folder, so a restart can pick it up
    std::string key, subdir;
    TagEdit tags;
    std::string followUid;
    std::string source;             // link or local path
    bool local = false;
    Format format;
    std::string outDir;
    enum State { Queued, Running, Done, Failed, Cancelled } state = Queued;
    std::string title, step, error, result;
    float progress = 0;             // 0..1, below 0 = unknown
    double speed = 0, eta = -1;
    std::deque<std::string> log;
    std::atomic<bool> cancel{false};
    bool removeWhenStopped = false;
};

struct MediaInfo {
    bool ok = false;
    double duration = 0;
    int video = -1, audio = -1, cover = -1, shortSide = 0, width = 0, height = 0, sampleRate = 0;
    double fps = 0;
    std::string videoCodec, audioCodec, pixFmt, coverCodec;
    int coverW = 0, coverH = 0;
    std::map<std::string, std::string> tags; // lower-case names
    std::vector<int> textSubs;
};

struct Tools { fs::path ytdlp, ffmpeg, ffprobe, deno; bool ready() const { return !ytdlp.empty() && !ffmpeg.empty() && !ffprobe.empty(); } };

// ---- pure helpers, covered by tests/tests.cpp
std::vector<std::string> extractLinks(const std::string& text); // YouTube and SoundCloud only
bool needsOwnPass(const Format& f);
std::vector<std::string> ytdlpArgs(const Format& f, const Settings& s, const Tools& t, const std::string& workDir, const std::string& url);
std::string passExtension(const Format& f, const MediaInfo& in);
std::vector<std::string> ffmpegArgs(const Format& f, const Tools& t, const MediaInfo& in, const std::string& input,
                                    const std::string& cover, const std::string& output, double& outDuration);
// Rewrites tags and cover without touching the sound or picture.
std::vector<std::string> tagArgs(const Tools& t, const MediaInfo& in, const std::string& ext, const std::string& input, const std::string& cover,
                                 const std::map<std::string, std::string>& changes, const std::string& metaFile, const std::string& output);
void parseLookup(const nlohmann::json& j, LinkCard& card);
MediaInfo parseProbe(const std::string& jsonText);
bool soundOnlySite(const std::string& url);                       // SoundCloud has no video
bool newerVersion(const std::string& candidate, const std::string& current); // 1.10.0 beats 1.9.3
bool parseUpdateFile(const std::string& text, std::string& version, std::string& sha256);
std::string friendlyError(const std::string& raw);

// Filled in by the build. Empty in a copy that wasn't built by the GitHub workflow, which turns self-updating off.
extern const char* const kAppVersion;
extern const char* const kUpdateBase;

// Sound of one card, fetched for the trimmer.
struct Preview {
    int cardId = 0;
    enum State { Loading, Ready, Failed } state = Loading;
    std::string error;
    std::shared_ptr<Pcm> pcm;
    std::atomic<bool> cancel{false};
};

class Engine {
public:
    explicit Engine(const Settings& s);
    ~Engine();

    // Hold this while reading cards, jobs or status fields.
    std::recursive_mutex mutex;
    std::vector<std::shared_ptr<LinkCard>> cards;
    std::vector<std::shared_ptr<Job>> jobs;
    std::vector<HistoryItem> history;   // newest last
    std::vector<std::shared_ptr<Follow>> follows;
    std::shared_ptr<Preview> preview;
    int resumed = 0;                    // unfinished downloads picked up at start
    Tools tools;
    std::string toolVersion;
    std::string gpuEncoder;         // what "auto" uses: nvenc, amf, qsv or cpu; empty until checked
    bool installing = false;
    std::string installStep, installError;
    float installProgress = 0;
    // Updating Spool itself
    enum AppUpdate { UpIdle, UpChecking, UpDownloading, UpReady, UpFailed } appUpdate = UpIdle;
    std::string appUpdateVersion, appUpdateError;
    bool appUpdateChecked = false;  // at least one check finished since the program started
    bool canUpdateApp() const { return kUpdateBase[0] != 0; }
    void checkAppUpdate();          // looks again now
    int finishedCount = 0;          // goes up as jobs finish, the UI beeps on change

    void updateSettings(const Settings& s);
    int addLinks(const std::string& text);      // returns how many links were recognised
    void removeCard(int id);
    void retryCard(int id);
    void queueCard(int id, const Format& f);
    void queueUrl(const std::string& url, const std::string& title, const Format& f, const std::string& key = "");
    void queueFile(const std::string& path, const Format& f);
    void addFiles(const std::vector<std::string>& paths); // as cards, like links
    const HistoryItem* owned(const std::string& key, const std::string& url, bool audio); // already downloaded and still on disk
    bool fileThere(const std::string& path);    // remembers the answer for a few seconds
    void removeHistory(size_t index);
    void clearHistory();
    void follow(int cardId, const Format& f, bool everything, bool ownFolder);
    void checkFollow(const std::string& uid);
    void removeFollow(const std::string& uid);
    void findTagsFor(int cardId);   // fills a card's tag editor
    SongFinder songs;
    void openPreview(int cardId);
    void closePreview();
    void touch() { sessionDirty = true; }       // something worth remembering changed
    void save(bool force = false);
    void start();                               // when startNow is off
    void cancel(int jobId);
    void retry(int jobId);
    void removeJob(int jobId);
    void clearFinished();
    bool running() const { return go; }
    bool busy();
    void installTools(bool onlyYtdlp);
    void findTools();

private:
    Settings cfg;
    std::vector<std::thread> workers;
    std::condition_variable_any wake;
    bool quit = false, go = true;
    bool holdStarts = false;        // nothing new starts while the downloader is being swapped
    bool checkNow = false;
    int looking = 0;
    std::atomic<bool> sessionDirty{false}, historyDirty{false};
    std::multimap<std::string, size_t> byKey;
    std::map<std::string, std::pair<bool, long long>> onDisk; // file checks, remembered for a few seconds
    std::atomic<bool> stopAll{false};
    int nextId = 1, active = 0;
    std::atomic<int> background{0};
    std::deque<std::shared_ptr<LinkCard>> lookups;

    void jobLoop();
    void lookupLoop();
    void runJob(std::shared_ptr<Job> j);
    void lookup(std::shared_ptr<LinkCard> c);
    void doInstall(bool onlyYtdlp);
    void followLoop();
    void loadPreview(std::shared_ptr<Preview> p, std::string source, bool local, double duration);
    void indexHistory(size_t i);
    void addHistory(const Job& j);
    void updateLoop();
    void updateApp();
    bool ytdlpIsOld();
    MediaInfo probe(const Tools& t, const std::string& file, const std::atomic<bool>* cancel);
    std::shared_ptr<Job> findJob(int id);
    void addJob(std::shared_ptr<Job> j);
};
