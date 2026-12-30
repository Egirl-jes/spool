// Window, render loop, and the few things that need the operating system directly.
#include "ui.h"
#include "backends/imgui_impl_glfw.h"
#include "backends/imgui_impl_opengl3.h"

#include <GLFW/glfw3.h>
#include <algorithm>
#include <cstdlib>

#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <dwmapi.h>
#include <objbase.h>
#endif

static std::vector<std::string> dropped;

static void showError(const char* text) {
#ifdef _WIN32
    MessageBoxA(nullptr, text, "Spool", MB_OK | MB_ICONERROR);
#else
    fprintf(stderr, "%s\n", text);
#endif
}

static void styleWindow(GLFWwindow* w, const Theme& t) {
    glfwSetWindowOpacity(w, t.opacity);
    static Color last{-1, -1, -1};
    if (last.r != t.accent.r || last.g != t.accent.g || last.b != t.accent.b) { // taskbar and title bar logo follow the accent
        last = t.accent;
        const int sizes[] = {16, 24, 32, 48, 64};
        std::vector<unsigned char> px[5];
        GLFWimage im[5];
        for (int i = 0; i < 5; i++) { px[i] = spoolIcon(sizes[i], t.accent); im[i] = {sizes[i], sizes[i], px[i].data()}; }
        glfwSetWindowIcon(w, 5, im);
    }
#ifdef _WIN32
    HWND h = glfwGetWin32Window(w);
    auto ref = [](const Color& c) { return RGB(BYTE(c.r * 255), BYTE(c.g * 255), BYTE(c.b * 255)); };
    COLORREF cap = ref(t.bg), txt = ref(t.text);
    if (t.style == 1) cap = txt = 0xFFFFFFFF; // legacy keeps whatever title bar Windows uses
    BOOL dark = t.bg.r + t.bg.g + t.bg.b < 1.5f;
    DwmSetWindowAttribute(h, 20, &dark, sizeof dark); // dark title bar, Windows 10 2004 and later
    DwmSetWindowAttribute(h, 35, &cap, sizeof cap);   // title bar colour, Windows 11
    DwmSetWindowAttribute(h, 36, &txt, sizeof txt);
#endif
}

static bool restartWanted = false;

int run() {
    glfwSetErrorCallback([](int, const char*) {});
    if (!glfwInit()) { showError("Couldn't start the window system."); return 1; }
    Settings settings = loadSettings();
    std::string saved = settingsText(settings);

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow* w = glfwCreateWindow(settings.winW, settings.winH, settings.appTitle.c_str(), nullptr, nullptr);
    if (!w) { showError("Spool needs OpenGL 3. Updating your graphics driver usually fixes this."); glfwTerminate(); return 1; }
    glfwMakeContextCurrent(w);
    glfwSwapInterval(1);
#ifdef _WIN32
    SetPropW(glfwGetWin32Window(w), L"SpoolWindow", (HANDLE)1);
#endif
    glfwSetDropCallback(w, [](GLFWwindow*, int n, const char** p) { for (int i = 0; i < n; i++) dropped.push_back(p[i]); });

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().ConfigErrorRecoveryEnableAssert = false;
    ImGui::GetIO().ConfigErrorRecoveryEnableTooltip = false;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui_ImplGlfw_InitForOpenGL(w, true);
    ImGui_ImplOpenGL3_Init("#version 130");

    {
        Engine engine(settings);
        Ui ui(settings, engine);
        if (auto* p = getenv("SPOOL_PAGE")) ui.page = atoi(p);
        std::string title = settings.appTitle, clip;
        if (const char* c = glfwGetClipboardString(w)) clip = c;
        double lastSave = 0, lastClip = 0;
        bool wasBusy = false, shown = false;
        int finished = 0;
        while (!glfwWindowShouldClose(w)) {
            bool busy = engine.busy() || ui.animating();
            if (!shown || busy) glfwPollEvents(); else glfwWaitEventsTimeout(0.25);
            if (glfwGetWindowAttrib(w, GLFW_ICONIFIED)) { glfwWaitEventsTimeout(0.25); }

            float sx = 1, sy = 1;
            glfwGetWindowContentScale(w, &sx, &sy);
            float scale = std::max(0.5f, sx);
            glfwSetWindowSizeLimits(w, int(680 * scale), int(430 * scale), GLFW_DONT_CARE, GLFW_DONT_CARE);

            ui.beforeFrame(scale);
            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();
            ui.draw();
            ImGui::Render();
            int fw, fh;
            glfwGetFramebufferSize(w, &fw, &fh);
            glViewport(0, 0, fw, fh);
            glClearColor(settings.theme.bg.r, settings.theme.bg.g, settings.theme.bg.b, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            glfwSwapBuffers(w);
            if (!shown) { shown = true; glfwShowWindow(w); }

            if (ui.restart) glfwSetWindowShouldClose(w, 1);
            ui.afterFrame();
            if (!dropped.empty()) { ui.dropFiles(dropped); dropped.clear(); }
            if (ui.themeChanged) { ui.themeChanged = false; styleWindow(w, settings.theme); }
            if (title != settings.appTitle) { title = settings.appTitle; glfwSetWindowTitle(w, title.empty() ? "Spool" : title.c_str()); }

            double now = glfwGetTime();
            if (now - lastClip > 0.5) {
                lastClip = now;
                if (settings.watchClipboard)
                    if (const char* c = glfwGetClipboardString(w); c && clip != c) { clip = c; ui.clipboard(clip); }
            }
            if (now - lastSave > 0.5) {
                lastSave = now;
                if (!glfwGetWindowAttrib(w, GLFW_MAXIMIZED) && !glfwGetWindowAttrib(w, GLFW_ICONIFIED)) {
                    int ww, wh;
                    glfwGetWindowSize(w, &ww, &wh);
                    settings.winW = int(ww / scale);
                    settings.winH = int(wh / scale);
                }
                engine.save();
                std::string text = settingsText(settings);
                if (text != saved) { saved = text; engine.updateSettings(settings); saveSettings(settings); }
            }
            int done;
            { std::lock_guard l(engine.mutex); done = engine.finishedCount; }
            busy = engine.busy();
            if (wasBusy && !busy && done != finished) {
                finished = done;
                if (settings.soundWhenDone) {
#ifdef _WIN32
                    MessageBeep(MB_ICONASTERISK);
#endif
                    if (!glfwGetWindowAttrib(w, GLFW_FOCUSED)) glfwRequestWindowAttention(w);
                }
            }
            wasBusy = busy;
        }
        restartWanted = ui.restart;
        glfwHideWindow(w);
        std::string text = settingsText(settings);
        if (text != saved) saveSettings(settings);
    }
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(w);
    glfwTerminate();
    return 0;
}

#ifdef _WIN32
// Two copies would fight over the same list, so a second start brings the first window forward.
static HANDLE onlyOne() {
    HANDLE m = CreateMutexW(nullptr, FALSE, L"Local\\SpoolIsRunning");
    DWORD r = m ? WaitForSingleObject(m, 400) : WAIT_OBJECT_0;
    if (r == WAIT_OBJECT_0 || r == WAIT_ABANDONED) return m ? m : INVALID_HANDLE_VALUE;
    EnumWindows([](HWND h, LPARAM) -> BOOL {
        if (!GetPropW(h, L"SpoolWindow")) return TRUE;
        if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
        SetForegroundWindow(h);
        return FALSE;
    }, 0);
    CloseHandle(m);
    return nullptr;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    HANDLE only = onlyOne();
    if (!only) return 0;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int r = run();
    CoUninitialize();
    if (only != INVALID_HANDLE_VALUE) { ReleaseMutex(only); CloseHandle(only); }
    if (restartWanted) startProgram(exePath());
    return r;
}
#else
int main() { return run(); }
#endif
