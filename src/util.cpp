#include "util.h"
#include "miniz.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winhttp.h>
#else
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

std::string userAgent = "Spool";

// ------------------------------------------------------------------ strings

fs::path P(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string S(const fs::path& p) {
    auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c += 32;
    return s;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

std::vector<std::string> splitArgs(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    bool inQuote = false, has = false;
    for (char c : s) {
        if (c == '"') { inQuote = !inQuote; has = true; }
        else if (!inQuote && (c == ' ' || c == '\t' || c == '\n' || c == '\r')) {
            if (has) out.push_back(cur);
            cur.clear(); has = false;
        } else { cur += c; has = true; }
    }
    if (has) out.push_back(cur);
    return out;
}

std::string fmtBytes(double b) {
    const char* u[] = {"B", "KB", "MB", "GB", "TB"};
    int i = 0;
    while (b >= 1024 && i < 4) { b /= 1024; i++; }
    char buf[32];
    snprintf(buf, sizeof buf, i < 2 ? "%.0f %s" : "%.1f %s", b, u[i]);
    return buf;
}

std::string fmtTime(double sec) {
    if (sec < 0 || !std::isfinite(sec)) return "--:--";
    long long t = (long long)(sec + 0.5);
    char buf[32];
    if (t >= 3600) snprintf(buf, sizeof buf, "%lld:%02lld:%02lld", t / 3600, t / 60 % 60, t % 60);
    else snprintf(buf, sizeof buf, "%lld:%02lld", t / 60, t % 60);
    return buf;
}

bool parseTime(const std::string& in, double& out) {
    std::string s = trim(in);
    if (s.empty()) return false;
    double total = 0;
    int parts = 0;
    std::stringstream ss(s);
    std::string part;
    if (s.back() == ':') return false;
    while (std::getline(ss, part, ':')) {
        if (part.empty() || ++parts > 3) return false;
        if (part.find_first_not_of("0123456789.") != std::string::npos) return false;
        if (std::count(part.begin(), part.end(), '.') > 1 || part == ".") return false;
        total = total * 60 + std::strtod(part.c_str(), nullptr);
    }
    out = total;
    return true;
}

// ------------------------------------------------------------------- files

bool readFile(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

bool writeFileAtomic(const fs::path& p, const std::string& data) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    fs::path tmp = p;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f.write(data.data(), (std::streamsize)data.size());
        f.flush();
        if (!f) return false;
    }
    fs::rename(tmp, p, ec);
    return !ec;
}

static FILE* openFile(const fs::path& p, bool write) {
#ifdef _WIN32
    return _wfopen(p.c_str(), write ? L"wb" : L"rb");
#else
    return fopen(p.c_str(), write ? "wb" : "rb");
#endif
}

// Calls target(name in zip) for every file; an empty path skips it. Returns how many files were written, -1 on error.
static int unzipTo(const fs::path& zip, const std::function<fs::path(const std::string&)>& target) {
    FILE* in = openFile(zip, false);
    if (!in) return -1;
    mz_zip_archive z{};
    int count = -1;
    if (mz_zip_reader_init_cfile(&z, in, 0, 0)) {
        count = 0;
        for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&z) && count >= 0; i++) {
            mz_zip_archive_file_stat st;
            if (!mz_zip_reader_file_stat(&z, i, &st)) { count = -1; break; }
            if (st.m_is_directory) continue;
            fs::path to = target(st.m_filename);
            if (to.empty()) continue;
            std::error_code ec;
            fs::create_directories(to.parent_path(), ec);
            FILE* out = openFile(to, true);
            bool ok = out && mz_zip_reader_extract_to_cfile(&z, i, out, 0);
            if (out && fclose(out) != 0) ok = false;
            count = ok ? count + 1 : -1;
        }
        mz_zip_reader_end(&z);
    }
    fclose(in);
    return count;
}

bool unzipNamed(const fs::path& zip, const std::string& fileName, const fs::path& dest) {
    bool done = false;
    int n = unzipTo(zip, [&](const std::string& name) {
        std::string base = name.substr(name.find_last_of("/\\") + 1);
        if (done || lower(base) != lower(fileName)) return fs::path();
        done = true;
        return dest;
    });
    return n == 1;
}

bool unzipAll(const fs::path& zip, const fs::path& destDir) {
    bool safe = true;
    int n = unzipTo(zip, [&](const std::string& name) {
        fs::path rel = P(name).lexically_normal();
        // Never write outside the destination, whatever the archive says.
        if (rel.empty() || rel.is_absolute() || rel.has_root_name() || rel.has_root_directory() || *rel.begin() == "..") { safe = false; return fs::path(); }
        return destDir / rel;
    });
    return safe && n > 0;
}

// ------------------------------------------------------------------ sha256

namespace {
struct Sha256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t buf[64];
    size_t n = 0;
    uint64_t total = 0;
    static uint32_t rr(uint32_t x, int c) { return x >> c | x << (32 - c); }
    void block(const uint8_t* p) {
        static const uint32_t k[64] = {
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; i++) w[i] = uint32_t(p[i*4])<<24 | uint32_t(p[i*4+1])<<16 | uint32_t(p[i*4+2])<<8 | p[i*4+3];
        for (int i = 16; i < 64; i++) {
            uint32_t a = rr(w[i-15],7)^rr(w[i-15],18)^(w[i-15]>>3), b = rr(w[i-2],17)^rr(w[i-2],19)^(w[i-2]>>10);
            w[i] = w[i-16] + a + w[i-7] + b;
        }
        uint32_t v[8];
        memcpy(v, h, 32);
        for (int i = 0; i < 64; i++) {
            uint32_t t1 = v[7] + (rr(v[4],6)^rr(v[4],11)^rr(v[4],25)) + ((v[4]&v[5])^(~v[4]&v[6])) + k[i] + w[i];
            uint32_t t2 = (rr(v[0],2)^rr(v[0],13)^rr(v[0],22)) + ((v[0]&v[1])^(v[0]&v[2])^(v[1]&v[2]));
            v[7]=v[6]; v[6]=v[5]; v[5]=v[4]; v[4]=v[3]+t1; v[3]=v[2]; v[2]=v[1]; v[1]=v[0]; v[0]=t1+t2;
        }
        for (int i = 0; i < 8; i++) h[i] += v[i];
    }
    void add(const uint8_t* p, size_t len) {
        total += len;
        while (len) {
            size_t c = std::min(len, 64 - n);
            memcpy(buf + n, p, c);
            n += c; p += c; len -= c;
            if (n == 64) { block(buf); n = 0; }
        }
    }
    std::string done() {
        uint64_t bits = total * 8;
        uint8_t one = 0x80, zero = 0;
        add(&one, 1);
        while (n != 56) add(&zero, 1);
        uint8_t l[8];
        for (int i = 0; i < 8; i++) l[i] = uint8_t(bits >> (56 - 8 * i));
        add(l, 8);
        char out[65];
        for (int i = 0; i < 8; i++) snprintf(out + i * 8, 9, "%08x", h[i]);
        return out;
    }
};
} // namespace

std::string sha256File(const fs::path& file) {
    std::ifstream f(file, std::ios::binary);
    if (!f) return "";
    Sha256 s;
    std::vector<char> b(1 << 20);
    while (f.read(b.data(), (std::streamsize)b.size()) || f.gcount())
        s.add((const uint8_t*)b.data(), (size_t)f.gcount());
    return s.done();
}

// Splits a byte stream into lines. '\r' counts as a line end so progress shows.
namespace {
struct LineSplitter {
    std::string cur;
    template <class F> void feed(const char* d, size_t n, F&& emit) {
        for (size_t i = 0; i < n; i++) {
            if (d[i] == '\n' || d[i] == '\r') { if (!cur.empty()) emit(cur); cur.clear(); }
            else cur += d[i];
        }
    }
    template <class F> void end(F&& emit) { if (!cur.empty()) emit(cur); cur.clear(); }
};
} // namespace

// =================================================================== Windows
#ifdef _WIN32

static std::wstring W(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
static std::string U(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static std::string winError(DWORD e) {
    wchar_t* m = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, e, 0, (LPWSTR)&m, 0, nullptr);
    std::string s = m ? trim(U(m)) : "";
    LocalFree(m);
    return s + " (error " + std::to_string(e) + ")";
}

// Quoting rules used by the Microsoft C runtime when it parses a command line.
static void appendQuoted(std::wstring& cmd, const std::wstring& a) {
    if (!cmd.empty()) cmd += L' ';
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) { cmd += a; return; }
    cmd += L'"';
    for (size_t i = 0;; i++) {
        size_t bs = 0;
        while (i < a.size() && a[i] == L'\\') { i++; bs++; }
        if (i == a.size()) { cmd.append(bs * 2, L'\\'); break; }
        if (a[i] == L'"') { cmd.append(bs * 2 + 1, L'\\'); cmd += L'"'; }
        else { cmd.append(bs, L'\\'); cmd += a[i]; }
    }
    cmd += L'"';
}

RunResult runProcess(const std::vector<std::string>& argv, const std::function<void(const std::string&, bool)>& onLine,
                     const std::atomic<bool>* cancel) {
    RunResult r;
    std::wstring cmd;
    for (auto& a : argv) appendQuoted(cmd, W(a));

    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE outR{}, outW{}, errR{}, errW{};
    if (!CreatePipe(&outR, &outW, &sa, 0) || !CreatePipe(&errR, &errW, &sa, 0)) { r.error = winError(GetLastError()); return r; }
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errR, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

    // Only these handles are inherited, so parallel jobs never hold each other's pipes open.
    HANDLE inherit[3] = {outW, errW, nul};
    SIZE_T sz = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &sz);
    std::vector<char> attr(sz);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = nul;
    si.StartupInfo.hStdOutput = outW;
    si.StartupInfo.hStdError = errW;
    si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)attr.data();
    InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &sz);
    UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, nullptr, nullptr);

    PROCESS_INFORMATION pi{};
    std::wstring app = W(argv[0]);
    BOOL ok = CreateProcessW(app.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                             &si.StartupInfo, &pi);
    DWORD err = GetLastError();
    DeleteProcThreadAttributeList(si.lpAttributeList);
    CloseHandle(outW);
    CloseHandle(errW);
    CloseHandle(nul);
    if (!ok) { CloseHandle(outR); CloseHandle(errR); r.error = winError(err); return r; }
    r.started = true;

    // A job object takes child processes (yt-dlp starts ffmpeg) down with the parent.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jl{};
    jl.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jl, sizeof jl);
    AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);

    std::mutex m;
    auto pump = [&](HANDLE h, bool isErr) {
        LineSplitter ls;
        char b[8192];
        DWORD n;
        auto emit = [&](const std::string& l) { std::lock_guard g(m); if (onLine) onLine(l, isErr); };
        while (ReadFile(h, b, sizeof b, &n, nullptr) && n) ls.feed(b, n, emit);
        ls.end(emit);
    };
    std::thread t1(pump, outR, false), t2(pump, errR, true);
    while (WaitForSingleObject(pi.hProcess, 50) == WAIT_TIMEOUT)
        if (cancel && *cancel) { r.cancelled = true; TerminateJobObject(job, 1); }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    r.exitCode = (int)code;
    TerminateJobObject(job, 1);
    t1.join();
    t2.join();
    CloseHandle(job);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(outR);
    CloseHandle(errR);
    return r;
}

std::string httpDownload(const std::string& url, const fs::path& dest, const std::string& proxy,
                         const std::function<void(double)>& onProgress, const std::atomic<bool>* cancel) {
    std::wstring wurl = W(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof uc;
    wchar_t host[256], path[2048];
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) return "bad address";
    std::wstring wproxy = W(proxy);
    HINTERNET s = WinHttpOpen(W(userAgent).c_str(), proxy.empty() ? WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY : WINHTTP_ACCESS_TYPE_NAMED_PROXY,
                              proxy.empty() ? WINHTTP_NO_PROXY_NAME : wproxy.c_str(), WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s && proxy.empty()) s = WinHttpOpen(W(userAgent).c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET c = s ? WinHttpConnect(s, host, uc.nPort, 0) : nullptr;
    HINTERNET q = c ? WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    std::string result;
    auto fail = [&] { result = winError(GetLastError()); };
    if (!q || !WinHttpSendRequest(q, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(q, nullptr)) fail();
    else {
        DWORD status = 0, len = sizeof status;
        WinHttpQueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &len, nullptr);
        wchar_t lenBuf[32] = L"";
        len = sizeof lenBuf;
        double total = 0;
        if (WinHttpQueryHeaders(q, WINHTTP_QUERY_CONTENT_LENGTH, nullptr, lenBuf, &len, nullptr)) total = wcstod(lenBuf, nullptr);
        if (status != 200) result = "server answered " + std::to_string(status);
        else {
            std::ofstream f(dest, std::ios::binary | std::ios::trunc);
            std::vector<char> b(1 << 17);
            double got = 0;
            for (;;) {
                if (cancel && *cancel) { result = "cancelled"; break; }
                DWORD n = 0;
                if (!WinHttpReadData(q, b.data(), (DWORD)b.size(), &n)) { fail(); break; }
                if (!n) break;
                f.write(b.data(), n);
                got += n;
                if (onProgress && total > 0) onProgress(got / total);
            }
            f.flush();
            if (result.empty() && !f) result = "could not write to disk";
            if (result.empty() && total > 0 && got < total) result = "download was cut off";
        }
    }
    if (q) WinHttpCloseHandle(q);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    return result;
}

fs::path exePath() {
    std::wstring w(32768, 0);
    w.resize(GetModuleFileNameW(nullptr, w.data(), (DWORD)w.size()));
    return w;
}
bool startProgram(const fs::path& exe) {
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exe.wstring() + L"\"";
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, exe.parent_path().c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

static fs::path knownFolder(REFKNOWNFOLDERID id) {
    PWSTR w = nullptr;
    fs::path p;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &w))) p = w;
    CoTaskMemFree(w);
    return p;
}
fs::path dataDir() {
    if (auto* e = _wgetenv(L"SPOOL_DATA")) return e;
    return knownFolder(FOLDERID_LocalAppData) / "Spool";
}
fs::path defaultMusicDir() { return knownFolder(FOLDERID_Music) / "Spool"; }
fs::path defaultVideoDir() { return knownFolder(FOLDERID_Videos) / "Spool"; }

fs::path findOnPath(const std::string& exe) {
    wchar_t buf[2048];
    DWORD n = SearchPathW(_wgetenv(L"PATH"), W(exe).c_str(), L".exe", 2048, buf, nullptr);
    return n && n < 2048 ? fs::path(buf) : fs::path();
}

std::vector<std::pair<std::string, std::string>> listFonts() {
    std::vector<std::pair<std::string, std::string>> out;
    fs::path dir = knownFolder(FOLDERID_Fonts);
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", 0, KEY_READ, &k)) return out;
    for (DWORD i = 0;; i++) {
        wchar_t name[512], val[1024];
        DWORD nl = 512, vl = sizeof val - 2, type;
        LONG e = RegEnumValueW(k, i, name, &nl, nullptr, &type, (BYTE*)val, &vl);
        if (e == ERROR_NO_MORE_ITEMS) break;
        if (e || type != REG_SZ) continue;
        val[vl / 2] = 0;
        fs::path p = val;
        if (p.is_relative()) p = dir / p;
        std::string ext = lower(S(p.extension()));
        if (ext != ".ttf" && ext != ".otf" && ext != ".ttc") continue;
        std::string n = U(name);
        size_t par = n.rfind(" (");
        if (par != std::string::npos) n = n.substr(0, par);
        out.push_back({n, S(p)});
    }
    RegCloseKey(k);
    std::sort(out.begin(), out.end());
    return out;
}

void hideFolder(const fs::path& p) { SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_HIDDEN); }
void openInShell(const fs::path& p) { ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
void revealInShell(const fs::path& p) {
    if (PIDLIST_ABSOLUTE id = ILCreateFromPathW(p.c_str())) {
        SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
        ILFree(id);
    }
}

static std::vector<std::string> openDialog(DWORD opts, const std::string& start, bool images) {
    std::vector<std::string> out;
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return out;
    DWORD f = 0;
    d->GetOptions(&f);
    d->SetOptions(f | opts | FOS_FORCEFILESYSTEM);
    if (images) {
        COMDLG_FILTERSPEC spec[] = {{L"Images", L"*.png;*.jpg;*.jpeg;*.bmp"}};
        d->SetFileTypes(1, spec);
    }
    IShellItem* si = nullptr;
    if (!start.empty() && SUCCEEDED(SHCreateItemFromParsingName(W(start).c_str(), nullptr, IID_PPV_ARGS(&si)))) { d->SetFolder(si); si->Release(); }
    IShellItemArray* arr = nullptr;
    if (SUCCEEDED(d->Show(GetActiveWindow())) && SUCCEEDED(d->GetResults(&arr))) {
        DWORD n = 0;
        arr->GetCount(&n);
        for (DWORD i = 0; i < n; i++) {
            IShellItem* it = nullptr;
            PWSTR w = nullptr;
            if (SUCCEEDED(arr->GetItemAt(i, &it))) {
                if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &w))) out.push_back(U(w));
                CoTaskMemFree(w);
                it->Release();
            }
        }
        arr->Release();
    }
    d->Release();
    return out;
}
std::string pickFolder(const std::string& start) {
    auto v = openDialog(FOS_PICKFOLDERS, start, false);
    return v.empty() ? "" : v[0];
}
std::vector<std::string> pickFiles(bool imagesOnly) { return openDialog(imagesOnly ? 0 : FOS_ALLOWMULTISELECT, "", imagesOnly); }

// ===================================================================== Linux
#else

RunResult runProcess(const std::vector<std::string>& argv, const std::function<void(const std::string&, bool)>& onLine,
                     const std::atomic<bool>* cancel) {
    RunResult r;
    int o[2], e[2];
    if (pipe2(o, O_CLOEXEC) || pipe2(e, O_CLOEXEC)) { r.error = strerror(errno); return r; }
    std::vector<char*> av;
    for (auto& a : argv) av.push_back(const_cast<char*>(a.c_str()));
    av.push_back(nullptr);
    pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        int n = open("/dev/null", O_RDONLY);
        dup2(n, 0); dup2(o[1], 1); dup2(e[1], 2);
        execvp(av[0], av.data());
        _exit(127);
    }
    close(o[1]); close(e[1]);
    if (pid < 0) { r.error = strerror(errno); close(o[0]); close(e[0]); return r; }
    r.started = true;
    std::mutex m;
    auto pump = [&](int fd, bool isErr) {
        LineSplitter ls;
        char b[8192];
        ssize_t n;
        auto emit = [&](const std::string& l) { std::lock_guard g(m); if (onLine) onLine(l, isErr); };
        while ((n = read(fd, b, sizeof b)) > 0) ls.feed(b, (size_t)n, emit);
        ls.end(emit);
    };
    std::thread t1(pump, o[0], false), t2(pump, e[0], true);
    int st = 0;
    while (waitpid(pid, &st, WNOHANG) == 0) {
        if (cancel && *cancel) { r.cancelled = true; kill(-pid, SIGKILL); }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    kill(-pid, SIGKILL);
    r.exitCode = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    t1.join(); t2.join();
    close(o[0]); close(e[0]);
    return r;
}

std::string httpDownload(const std::string&, const fs::path&, const std::string&, const std::function<void(double)>&, const std::atomic<bool>*) {
    return "install yt-dlp, ffmpeg and deno with your package manager";
}
fs::path exePath() { std::error_code ec; return fs::read_symlink("/proc/self/exe", ec); }
bool startProgram(const fs::path&) { return false; }
static fs::path home() { const char* h = getenv("HOME"); return h ? h : "/tmp"; }
fs::path dataDir() { if (auto* e = getenv("SPOOL_DATA")) return e; return home() / ".local/share/spool"; }
fs::path defaultMusicDir() { return home() / "Music/Spool"; }
fs::path defaultVideoDir() { return home() / "Videos/Spool"; }
fs::path findOnPath(const std::string& exe) {
    std::stringstream ss(getenv("PATH") ? getenv("PATH") : "");
    std::string d;
    while (std::getline(ss, d, ':')) if (access((d + "/" + exe).c_str(), X_OK) == 0) return d + "/" + exe;
    return {};
}
std::vector<std::pair<std::string, std::string>> listFonts() {
    std::vector<std::pair<std::string, std::string>> out;
    std::error_code ec;
    for (auto& e : fs::recursive_directory_iterator("/usr/share/fonts", ec))
        if (e.path().extension() == ".ttf") out.push_back({S(e.path().stem()), S(e.path())});
    std::sort(out.begin(), out.end());
    return out;
}
void hideFolder(const fs::path&) {}
void openInShell(const fs::path& p) { runProcess({"xdg-open", S(p)}, nullptr); }
void revealInShell(const fs::path& p) { openInShell(p.parent_path()); }
std::string pickFolder(const std::string&) { return ""; }
std::vector<std::string> pickFiles(bool) { return {}; }
#endif
