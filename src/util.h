// Small platform layer: paths, processes, downloads, hashing, shell helpers.
#pragma once
#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace fs = std::filesystem;

// UTF-8 std::string <-> filesystem path (Windows paths are UTF-16 underneath).
fs::path P(const std::string& utf8);
std::string S(const fs::path& p);

struct RunResult {
    bool started = false;
    bool cancelled = false;
    int exitCode = -1;
    std::string error;
};

// Runs a program without a shell and without a console window.
// onLine(line, isStderr) is called for each line, one call at a time.
// Setting *cancel kills the program and everything it started.
RunResult runProcess(const std::vector<std::string>& argv,
                     const std::function<void(const std::string&, bool)>& onLine,
                     const std::atomic<bool>* cancel = nullptr);

extern std::string userAgent;    // how downloads introduce themselves
// HTTPS download to a file. Returns an empty string on success, else the reason.
std::string httpDownload(const std::string& url, const fs::path& dest, const std::string& proxy,
                         const std::function<void(double)>& onProgress, const std::atomic<bool>* cancel);

std::string sha256File(const fs::path& file); // lowercase hex, empty if unreadable
bool unzipNamed(const fs::path& zip, const std::string& fileName, const fs::path& dest);
bool unzipAll(const fs::path& zip, const fs::path& destDir);

fs::path exePath();          // the running program
bool startProgram(const fs::path& exe);
fs::path dataDir();          // settings and helper programs live here
fs::path defaultMusicDir();
fs::path defaultVideoDir();
fs::path findOnPath(const std::string& exe);
std::vector<std::pair<std::string, std::string>> listFonts(); // name, path

void hideFolder(const fs::path& p);
void openInShell(const fs::path& p);
void revealInShell(const fs::path& p);
std::string pickFolder(const std::string& start);            // empty if cancelled
std::vector<std::string> pickFiles(bool imagesOnly);

bool readFile(const fs::path& p, std::string& out);
bool writeFileAtomic(const fs::path& p, const std::string& data);

std::string lower(std::string s);
std::string trim(const std::string& s);
std::vector<std::string> splitArgs(const std::string& s);    // honours "quotes"
std::string fmtBytes(double b);
std::string fmtTime(double seconds);
bool parseTime(const std::string& s, double& out);           // 83, 1:23, 1:02:03.5
