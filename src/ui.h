#pragma once
#include "engine.h"
#include "imgui.h"
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

// The Spool mark: a tape reel. Drawn, not a picture, so it takes any colour and size.
void drawSpool(ImDrawList* d, ImVec2 centre, float radius, ImU32 color, ImU32 holes, float angle = 0);
std::vector<unsigned char> spoolIcon(int size, const Color& color); // RGBA, for the window and taskbar

class Ui {
public:
    Ui(Settings& s, Engine& e);
    ~Ui();

    void beforeFrame(float dpi);        // applies theme and font changes
    void draw();                        // one frame, engine lock held inside
    void afterFrame();                  // file dialogs and other blocking things
    void dropFiles(const std::vector<std::string>& paths);
    void clipboard(const std::string& text);
    bool themeChanged = true;           // main re-colours the title bar and opacity when set
    bool restart = false;               // the user asked to restart into the new version
    int page = 0;                       // 0 home, 1 look, 2 settings

private:
    Settings& s;
    Engine& e;
    float dpi = 1, u = 1;               // u = one layout unit in pixels
    std::string linkText, notice, presetName, themeName, loadedFont = "?", loadedBg = "?", fontFilter;
    double noticeUntil = 0;
    int openLog = 0;
    std::vector<std::pair<std::string, std::string>> fonts;
    std::vector<std::function<void()>> later;
    struct Tex { unsigned id = 0; int w = 0, h = 0; };
    std::map<int, Tex> thumbs;
    Tex bg;

    void say(const std::string& t);
    std::set<int> openLists;
    float spin = 0;

    void topBar();
    void sideMenu();
    void toolbar();                     // legacy
    void statusBar();                   // legacy
    void homePage();
    void lookPage();
    void settingsPage();
    void setupCard();
    void dropZone();
    void linkRow(LinkCard& c);
    void jobRow(Job& j);
    void formatPanel();
    void pasteLinks();
    void chooseFiles();
    void downloadAll();
    void submitLinks(const std::string& text);
    bool updateReady() const { return e.appUpdate == Engine::UpReady; }
    void applyTheme(const Theme& t);
    std::string statusText();
    static Tex loadTexture(const std::string& path);
    static void freeTexture(Tex& t);
};
