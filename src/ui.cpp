#include "ui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"

#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_NO_STDIO
#include "stb_image.h"

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

using namespace ImGui;

// ================================================================= drawing

static ImVec4 V(const Color& c, float a = 1) { return {c.r, c.g, c.b, a}; }
static Color mix(const Color& a, const Color& b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
static ImU32 C(const Color& c, float a = 1) { return GetColorU32(V(c, a)); }

static const Theme* T = nullptr; // the live theme, set every frame

// Cuts text with an ellipsis so it fits, without splitting a UTF-8 character.
static std::string fit(const std::string& s, float w) {
    if (CalcTextSize(s.c_str()).x <= w) return s;
    size_t lo = 0, hi = s.size();
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        if (CalcTextSize((s.substr(0, mid) + "...").c_str()).x <= w) lo = mid; else hi = mid - 1;
    }
    while (lo > 0 && ((unsigned char)s[lo] & 0xC0) == 0x80) lo--;
    return s.substr(0, lo) + "...";
}

static void fitText(const std::string& s, float w, const Color& c) {
    std::string f = fit(s, w);
    PushStyleColor(ImGuiCol_Text, V(c));
    TextUnformatted(f.c_str());
    PopStyleColor();
    if (f != s && IsItemHovered()) SetTooltip("%s", s.c_str());
}
static void muted(const char* t) { PushStyleColor(ImGuiCol_Text, V(T->muted)); PushTextWrapPos(0); TextUnformatted(t); PopTextWrapPos(); PopStyleColor(); }
static void colored(const char* t, const Color& c) { PushStyleColor(ImGuiCol_Text, V(c)); PushTextWrapPos(0); TextUnformatted(t); PopTextWrapPos(); PopStyleColor(); }

static bool legacy() { return T->style == 1; }

// Light and dark edges around the last item, for the 3D button style.
static void bevel(bool sunken = false) {
    if (!T->raised) return;
    ImVec2 a = GetItemRectMin(), b = GetItemRectMax();
    ImDrawList* d = GetWindowDrawList();
    bool in = sunken || IsItemActive();
    ImU32 light = C(mix(T->control, {1, 1, 1}, 0.75f)), dark = C(mix(T->control, {0, 0, 0}, 0.45f));
    d->AddRectFilled(a, {b.x, a.y + 1}, in ? dark : light);
    d->AddRectFilled(a, {a.x + 1, b.y}, in ? dark : light);
    d->AddRectFilled({a.x, b.y - 1}, b, in ? light : dark);
    d->AddRectFilled({b.x - 1, a.y}, b, in ? light : dark);
}
static bool btn(const char* label, ImVec2 size = {0, 0}) { bool r = Button(label, size); bevel(); return r; }

static bool mainButton(const char* label, ImVec2 size = {0, 0}) {
    if (legacy()) { // old programs mark the default button with a coloured outline
        bool r = btn(label, size);
        float f = GetFontSize() / 16;
        GetWindowDrawList()->AddRect(GetItemRectMin(), GetItemRectMax(), C(T->accent, GetStyle().Alpha), GetStyle().FrameRounding, 0, std::max(1.f, std::round(1.5f * f)));
        return r;
    }
    PushStyleColor(ImGuiCol_Button, V(T->accent));
    PushStyleColor(ImGuiCol_ButtonHovered, V(mix(T->accent, T->text, 0.15f)));
    PushStyleColor(ImGuiCol_ButtonActive, V(mix(T->accent, T->bg, 0.15f)));
    PushStyleColor(ImGuiCol_Text, V(T->onAccent));
    bool r = btn(label, size);
    PopStyleColor(4);
    return r;
}

// A choice drawn as a small button. Wraps to the next line when the row is full.
static bool pill(const char* label, bool on, bool first) {
    const ImGuiStyle& st = GetStyle();
    float w = CalcTextSize(label, nullptr, true).x + st.FramePadding.x * 2;
    if (!first) {
        float gap = st.ItemSpacing.x * 0.6f;
        SameLine(0, gap);
        if (GetContentRegionAvail().x < w) NewLine();
    }
    return on ? (mainButton(label), false) : btn(label);
}
// Continues the row only if the next button still fits.
static void sameLineFor(const char* next) {
    SameLine();
    if (GetContentRegionAvail().x < CalcTextSize(next, nullptr, true).x + GetStyle().FramePadding.x * 2) NewLine();
}
template <class Val> static bool pills(const char* id, Val& v, std::initializer_list<std::pair<const char*, Val>> opts) {
    PushID(id);
    bool changed = false, first = true;
    if (legacy()) {
        const char* now = "Custom";
        for (auto& o : opts) if (v == o.second) now = o.first;
        SetNextItemWidth(std::min(GetContentRegionAvail().x, GetFontSize() * 16));
        if (BeginCombo("##c", now)) {
            for (auto& o : opts) if (Selectable(o.first, v == o.second)) { v = o.second; changed = true; }
            EndCombo();
        }
        PopID();
        return changed;
    }
    for (auto& o : opts) { if (pill(o.first, v == o.second, first)) { v = o.second; changed = true; } first = false; }
    PopID();
    return changed;
}

// Check boxes and radio buttons close to the text height, lined up with full-height controls beside them.
template <class F> static bool small(F&& draw) {
    ImVec2 f = GetStyle().FramePadding;
    float y = std::floor(f.y * (legacy() ? 0.f : 0.3f)), off = f.y - y;
    BeginGroup();
    SetCursorPosY(GetCursorPosY() + off);
    PushStyleVar(ImGuiStyleVar_FramePadding, {f.x, y});
    bool r = draw();
    PopStyleVar();
    EndGroup();
    return r;
}
static bool check(const char* name, bool* v) { return small([&] { return Checkbox(name, v); }); }
static bool radio(const char* name, bool on) { return small([&] { return RadioButton(name, on); }); }

static void label(const char* t) { PushStyleColor(ImGuiCol_Text, V(legacy() ? T->text : T->muted)); TextUnformatted(t); PopStyleColor(); }
static void full() { SetNextItemWidth(-FLT_MIN); }

static void heading(const char* t, float scale = 1.12f) {
    PushFont(nullptr, GetStyle().FontSizeBase * scale);
    TextUnformatted(t);
    PopFont();
}

// A label on the left with controls beside it. Controls that wrap stay in their column.
static float gLabel = 4.9f; // width of the label column, in font sizes
template <class F> static void row(const char* name, F&& body) {
    float x = GetCursorPosX();
    AlignTextToFramePadding();
    label(name);
    SameLine();
    SetCursorPosX(x + GetFontSize() * gLabel);
    BeginGroup();
    body();
    EndGroup();
}
static void clearChild() { PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0)); }

// A titled panel. In legacy style it is a group box with the title set into its outline.
static bool beginBox(const char* title, ImVec2 size = {0, 0}, ImGuiChildFlags flags = ImGuiChildFlags_AutoResizeY) {
    if (legacy()) {
        clearChild();
        float h = GetTextLineHeight();
        PushStyleVar(ImGuiStyleVar_WindowPadding, {GetStyle().WindowPadding.x + 2, h + 3});
        PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.f);
        BeginChild(title, size, flags | ImGuiChildFlags_AlwaysUseWindowPadding);
        PopStyleVar(2);
        PopStyleColor();
        ImVec2 p = GetWindowPos(), z = GetWindowSize();
        ImDrawList* d = GetWindowDrawList();
        PushClipRect(p, {p.x + z.x, p.y + z.y}, false);
        d->AddRect({std::floor(p.x), std::floor(p.y + h * 0.5f)}, {std::floor(p.x + z.x), std::floor(p.y + z.y - 1)}, C(T->line), T->rounding);
        float w = CalcTextSize(title, nullptr, true).x;
        d->AddRectFilled({p.x + 7, p.y}, {p.x + 13 + w, p.y + h}, C(T->bg));
        d->AddText({p.x + 10, p.y}, C(T->text), title, FindRenderedTextEnd(title));
        PopClipRect();
        return true;
    }
    BeginChild(title, size, flags | ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    heading(std::string(title, FindRenderedTextEnd(title)).c_str());
    return true;
}
static void endBox() { EndChild(); }

static void rule() { // thin line between rows
    ImVec2 p = GetCursorScreenPos();
    p.y = std::floor(p.y);
    GetWindowDrawList()->AddRectFilled(p, {p.x + GetContentRegionAvail().x, p.y + 1}, C(T->line, 0.7f));
    Dummy({0, 1});
}
static float btnW(const char* t) { return CalcTextSize(t, nullptr, true).x + GetStyle().FramePadding.x * 2; }
static void toRight(float width) { SetCursorPosX(std::max(GetCursorPosX(), GetCursorPosX() + GetContentRegionAvail().x - width)); }

static bool closeButton(const char* tip) {
    float z = GetFrameHeight();
    ImVec2 p = GetCursorScreenPos();
    bool r = InvisibleButton("x", {z, z});
    ImDrawList* d = GetWindowDrawList();
    bool hot = IsItemHovered() || IsItemFocused();
    if (hot) d->AddRectFilled(p, {p.x + z, p.y + z}, C(mix(T->control, T->text, 0.12f)), GetStyle().FrameRounding);
    float m = z * 0.34f;
    ImU32 c = C(hot ? T->text : T->muted);
    d->AddLine({p.x + m, p.y + m}, {p.x + z - m, p.y + z - m}, c, z / 18);
    d->AddLine({p.x + z - m, p.y + m}, {p.x + m, p.y + z - m}, c, z / 18);
    SetItemTooltip("%s", tip);
    return r;
}

static void dashedBox(ImDrawList* d, ImVec2 a, ImVec2 b, float r, ImU32 c, float th) {
    r = std::min(r, (b.x - a.x) / 3);
    auto side = [&](ImVec2 p, ImVec2 q) {
        float len = std::hypot(q.x - p.x, q.y - p.y);
        int n = std::max(1, int(len / (th * 9)));
        ImVec2 s{(q.x - p.x) / n, (q.y - p.y) / n};
        for (int i = 0; i < n; i++) d->AddLine({p.x + s.x * (i + 0.2f), p.y + s.y * (i + 0.2f)}, {p.x + s.x * (i + 0.8f), p.y + s.y * (i + 0.8f)}, c, th);
    };
    side({a.x + r, a.y}, {b.x - r, a.y}); side({b.x, a.y + r}, {b.x, b.y - r}); side({b.x - r, b.y}, {a.x + r, b.y}); side({a.x, b.y - r}, {a.x, a.y + r});
    const float pi = 3.14159265f;
    const std::pair<ImVec2, float> corners[] = {{{a.x + r, a.y + r}, pi}, {{b.x - r, a.y + r}, pi * 1.5f}, {{b.x - r, b.y - r}, 0}, {{a.x + r, b.y - r}, pi / 2}};
    if (r > 1) for (auto& [m, st] : corners) { d->PathArcTo(m, r, st, st + pi / 2); d->PathStroke(c, 0, th); }
}

// ==================================================================== logo

static const float kHole = 0.27f, kHoleAt = 0.56f, kHub = 0.17f; // proportions of the reel

void drawSpool(ImDrawList* d, ImVec2 c, float r, ImU32 color, ImU32 holes, float angle) {
    d->AddCircleFilled(c, r, color, 48);
    for (int i = 0; i < 3; i++) {
        float a = angle - 1.5707963f + i * 2.0943951f;
        d->AddCircleFilled({c.x + std::cos(a) * r * kHoleAt, c.y + std::sin(a) * r * kHoleAt}, r * kHole, holes, 24);
    }
    d->AddCircleFilled(c, r * kHub, holes, 20);
}

std::vector<unsigned char> spoolIcon(int n, const Color& k) {
    std::vector<unsigned char> px(size_t(n) * n * 4);
    float r = n * 0.48f, mid = n / 2.f;
    const int ss = 5; // samples per side, for smooth edges
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            int in = 0;
            for (int s = 0; s < ss * ss; s++) {
                float dx = x + (s % ss + 0.5f) / ss - mid, dy = y + (s / ss + 0.5f) / ss - mid;
                bool on = std::hypot(dx, dy) <= r && std::hypot(dx, dy) > r * kHub;
                for (int i = 0; i < 3 && on; i++) {
                    float a = -1.5707963f + i * 2.0943951f;
                    on = std::hypot(dx - std::cos(a) * r * kHoleAt, dy - std::sin(a) * r * kHoleAt) > r * kHole;
                }
                in += on;
            }
            unsigned char* p = &px[(size_t(y) * n + x) * 4];
            p[0] = (unsigned char)(k.r * 255); p[1] = (unsigned char)(k.g * 255); p[2] = (unsigned char)(k.b * 255);
            p[3] = (unsigned char)(in * 255 / (ss * ss));
        }
    return px;
}

static void progressBar(float p, float height, const Color& fill, float width = 0) {
    ImVec2 a = GetCursorScreenPos();
    float w = width > 0 ? width : GetContentRegionAvail().x;
    ImDrawList* d = GetWindowDrawList();
    float t = (float)GetTime(), from = 0, to = std::clamp(p, 0.f, 1.f);
    if (p < 0) { from = 0.5f + 0.5f * std::sin(t * 2.2f); from *= 0.75f; to = from + 0.25f; } // unknown length: a block slides
    if (T->progressStyle == 1) {
        float cell = height * 1.1f, gap = height * 0.35f;
        int n = std::max(1, int((w + gap) / (cell + gap)));
        cell = (w + gap) / n - gap;
        for (int i = 0; i < n; i++) {
            float mid = (i + 0.5f) / n;
            ImVec2 q{a.x + i * (cell + gap), a.y};
            d->AddRectFilled(q, {q.x + cell, q.y + height}, mid >= from && mid <= to ? C(fill) : C(T->control), std::min(T->roundBars, height * 0.25f));
        }
    } else {
        float h = T->progressStyle == 2 ? std::max(2.f, height * 0.3f) : height, y = a.y + (height - h) / 2, r = std::min(T->roundBars, h / 2);
        d->AddRectFilled({a.x, y}, {a.x + w, y + h}, C(T->control), r);
        if (to > from) d->AddRectFilled({a.x + w * from, y}, {a.x + std::max(w * to, w * from + r * 2), y + h}, C(fill), r);
    }
    if (T->controlBorder > 0 && T->progressStyle != 2) d->AddRect(a, {a.x + w, a.y + height}, C(T->line), std::min(T->roundBars, height / 2));
    Dummy({w, height});
}

// ================================================================ textures

Ui::Tex Ui::loadTexture(const std::string& path) {
    Tex t;
    std::string data;
    if (!readFile(P(path), data) || data.empty()) return t;
    int n = 0;
    unsigned char* px = stbi_load_from_memory((const stbi_uc*)data.data(), (int)data.size(), &t.w, &t.h, &n, 4);
    if (!px) return Tex{};
    GLint maxSize = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
    if (t.w <= maxSize && t.h <= maxSize) {
        glGenTextures(1, &t.id);
        glBindTexture(GL_TEXTURE_2D, t.id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, t.w, t.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
    stbi_image_free(px);
    return t;
}
void Ui::freeTexture(Tex& t) { if (t.id) glDeleteTextures(1, &t.id); t = Tex{}; }

// =================================================================== setup

Ui::Ui(Settings& st, Engine& en) : s(st), e(en) { fonts = listFonts(); }
Ui::~Ui() { player.unload(); for (auto& [id, c] : covers) freeTexture(c.second); for (auto& [id, t] : thumbs) freeTexture(t); freeTexture(bg); }

void Ui::say(const std::string& t) { notice = t; noticeUntil = GetTime() + 5; }

void Ui::beforeFrame(float scale) {
    dpi = scale;
    T = &s.theme;
    const Theme& t = s.theme;
    u = dpi * t.fontSize / 16.f;

    if (loadedFont != t.font) {
        loadedFont = t.font;
        ImGuiIO& io = GetIO();
        io.Fonts->Clear();
        std::error_code ec;
        std::string path = t.font;
#ifdef _WIN32
        std::string dir = "C:\\Windows\\Fonts\\";
        if (auto* w = getenv("WINDIR")) dir = std::string(w) + "\\Fonts\\";
        if (path.empty() || !fs::exists(P(path), ec)) path = dir + "segoeui.ttf";
        const std::vector<std::string> extra = {dir + "segoeui.ttf", dir + "msyh.ttc", dir + "YuGothM.ttc", dir + "malgun.ttf", dir + "seguisym.ttf"};
#else
        if (path.empty() || !fs::exists(P(path), ec)) path = "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf";
        const std::vector<std::string> extra = {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"};
#endif
        // Fonts are read into memory here because ImGui's file loader stops the program on a missing file.
        auto addFont = [&](const std::string& p, bool merge) {
            std::string data;
            if (!readFile(P(p), data) || data.size() < 1000) return false;
            void* mem = MemAlloc(data.size());
            memcpy(mem, data.data(), data.size());
            ImFontConfig c;
            c.MergeMode = merge;
            c.Flags |= ImFontFlags_NoLoadError;
            return io.Fonts->AddFontFromMemoryTTF(mem, (int)data.size(), 0, &c) != nullptr;
        };
        bool ok = addFont(path, false);
        if (!ok) io.Fonts->AddFontDefaultVector();
        for (auto& x : extra) if (x != path) addFont(x, true); // other alphabets and symbols
    }
    if (loadedBg != t.bgImage) {
        loadedBg = t.bgImage;
        freeTexture(bg);
        if (!t.bgImage.empty()) { bg = loadTexture(t.bgImage); if (!bg.id) say("That picture couldn't be opened."); }
    }

    ImGuiStyle st;
    st.FontSizeBase = t.fontSize;
    st.FontScaleDpi = dpi;
    float g = t.spacing;
    st.WindowPadding = {10 * g, 8 * g};
    st.FramePadding = {9 * g, (t.style ? 3 : 4) * g};
    st.ItemSpacing = {7 * g, 6 * g};
    st.ItemInnerSpacing = {6 * g, 4 * g};
    st.CellPadding = {4 * g, 0};
    st.IndentSpacing = 16;
    st.ScrollbarSize = t.scrollbar;
    st.GrabMinSize = 12;
    st.WindowRounding = 0;
    st.ChildRounding = t.rounding;
    st.FrameRounding = t.roundControls;
    st.PopupRounding = std::min(t.rounding, 12.f);
    st.GrabRounding = t.roundControls;
    st.ScrollbarRounding = t.rounding;
    st.WindowBorderSize = 0;
    st.ChildBorderSize = t.border;
    st.FrameBorderSize = t.controlBorder;
    st.PopupBorderSize = 1;
    st.ScaleAllSizes(dpi);
    float pa = bg.id ? 0.92f : 1.f;
    Color hov = t.style ? mix(t.control, t.accent, 0.13f) : mix(t.control, t.text, 0.12f), act = t.style ? mix(t.control, t.accent, 0.26f) : mix(t.control, t.text, 0.2f);
    auto set = [&](ImGuiCol i, const Color& c, float a = 1) { st.Colors[i] = V(c, a); };
    StyleColorsDark(&st);
    set(ImGuiCol_Text, t.text); set(ImGuiCol_TextDisabled, t.muted);
    set(ImGuiCol_WindowBg, t.bg, 0); set(ImGuiCol_ChildBg, t.panel, pa); set(ImGuiCol_PopupBg, t.style ? t.field : t.panel);
    set(ImGuiCol_Border, t.line);
    set(ImGuiCol_FrameBg, t.field); set(ImGuiCol_FrameBgHovered, mix(t.field, t.text, t.style ? 0.03f : 0.08f)); set(ImGuiCol_FrameBgActive, mix(t.field, t.text, t.style ? 0.03f : 0.14f));
    set(ImGuiCol_Button, t.control); set(ImGuiCol_ButtonHovered, hov); set(ImGuiCol_ButtonActive, act);
    set(ImGuiCol_Header, t.control); set(ImGuiCol_HeaderHovered, hov); set(ImGuiCol_HeaderActive, act);
    set(ImGuiCol_CheckMark, t.style ? t.text : t.accent); set(ImGuiCol_CheckboxSelectedBg, t.field); set(ImGuiCol_SliderGrab, t.accent); set(ImGuiCol_SliderGrabActive, t.accent);
    set(ImGuiCol_ScrollbarBg, t.panel, 0); set(ImGuiCol_ScrollbarGrab, t.style ? mix(t.bg, t.text, 0.2f) : t.control); set(ImGuiCol_ScrollbarGrabHovered, hov); set(ImGuiCol_ScrollbarGrabActive, act);
    set(ImGuiCol_Separator, t.line); set(ImGuiCol_TextSelectedBg, t.accent, 0.4f); set(ImGuiCol_NavCursor, t.accent);
    set(ImGuiCol_InputTextCursor, t.text);
    GetStyle() = st;
}

// ==================================================================== frame

void Ui::draw() {
    std::lock_guard lock(e.mutex);
    ImGuiViewport* vp = GetMainViewport();
    ImDrawList* d = GetBackgroundDrawList();
    ImVec2 a = vp->Pos, b{a.x + vp->Size.x, a.y + vp->Size.y};
    d->AddRectFilled(a, b, C(s.theme.bg));
    if (bg.id) {
        float k = std::max(vp->Size.x / bg.w, vp->Size.y / bg.h), w = vp->Size.x / k / bg.w, h = vp->Size.y / k / bg.h;
        d->AddImage((ImTextureID)(intptr_t)bg.id, a, b, {0.5f - w / 2, 0.5f - h / 2}, {0.5f + w / 2, 0.5f + h / 2});
        d->AddRectFilled(a, b, C(s.theme.bg, s.theme.bgDim));
    }
    for (auto it = thumbs.begin(); it != thumbs.end();) {
        bool used = std::any_of(e.cards.begin(), e.cards.end(), [&](auto& c) { return c->id == it->first; });
        if (used) ++it; else { freeTexture(it->second); it = thumbs.erase(it); }
    }
    for (auto it = covers.begin(); it != covers.end();) {
        bool used = std::any_of(e.cards.begin(), e.cards.end(), [&](auto& c) { return c->id == it->first; });
        if (used) ++it; else { freeTexture(it->second.second); it = covers.erase(it); }
    }
    if (shownPreview && shownPreview != e.preview) { player.unload(); shownPreview.reset(); dragging = 0; }
    if (page != 0 && player.playing()) player.pause();
    if (e.resumed) { say("Picked up " + std::to_string(e.resumed) + (e.resumed == 1 ? " unfinished download." : " unfinished downloads.")); e.resumed = 0; }
    if (s.spinLogo && e.busy()) spin += GetIO().DeltaTime * 1.6f; // the reel turns while something is running
    if (!GetIO().WantTextInput && IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_V)) pasteLinks();

    SetNextWindowPos(a);
    SetNextWindowSize(vp->Size);
    float pad = legacy() ? 0 : 8 * u;
    PushStyleVar(ImGuiStyleVar_WindowPadding, {pad, pad});
    Begin("main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
    PopStyleVar();
    auto pageBody = [&] {
        if (page == 0) homePage();
        if (page == 1) lookPage();
        if (page == 2) settingsPage();
        if (page == 3) historyPage();
        if (page == 4) followPage();
    };
    const ImGuiWindowFlags still = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (legacy()) {
        PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
        toolbar();
        PopStyleVar();
        float sb = GetTextLineHeight() + 8 * u;
        clearChild();
        PushStyleVar(ImGuiStyleVar_WindowPadding, {7 * u, 6 * u});
        BeginChild("page", {0, -sb - GetStyle().ItemSpacing.y}, ImGuiChildFlags_AlwaysUseWindowPadding, still);
        PopStyleVar();
        PopStyleColor();
        pageBody();
        EndChild();
        statusBar();
    } else {
        float menuW = 112 * u;
        if (s.menuPosition == 2) topBar();
        if (s.menuPosition == 0) { sideMenu(); SameLine(); }
        clearChild();
        BeginChild("page", {s.menuPosition == 1 ? -(menuW + GetStyle().ItemSpacing.x) : 0, 0}, 0, still);
        PopStyleColor();
        pageBody();
        EndChild();
        if (s.menuPosition == 1) { SameLine(); sideMenu(); }
    }

    if (GetTime() < noticeUntil) {
        SetNextWindowPos({b.x - 14 * u, b.y - (legacy() ? 34 : 14) * u}, 0, {1, 1});
        Begin("notice", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoInputs);
        GetWindowDrawList()->AddRectFilled(GetWindowPos(), {GetWindowPos().x + GetWindowSize().x, GetWindowPos().y + GetWindowSize().y}, C(s.theme.accent), std::min(T->rounding, 12.f) * dpi);
        PushStyleColor(ImGuiCol_Text, V(s.theme.onAccent));
        TextUnformatted(notice.c_str());
        PopStyleColor();
        End();
    }
    End();
}

void Ui::afterFrame() {
    auto run = std::move(later);
    later.clear();
    for (auto& f : run) f();
}

std::string Ui::statusText() {
    if (e.installing) return (e.tools.ready() ? "Updating: " : "Setting up: ") + e.installStep;
    if (!e.tools.ready()) return "Needs the one-time setup";
    int run = 0, wait = 0, look = 0;
    double speed = 0;
    for (auto& j : e.jobs) { run += j->state == Job::Running; wait += j->state == Job::Queued; if (j->state == Job::Running) speed += j->speed; }
    for (auto& c : e.cards) look += c->state == LinkCard::Looking;
    std::string t;
    auto add = [&](const std::string& x) { t += (t.empty() ? "" : ", ") + x; };
    if (run) add(std::to_string(run) + " running");
    if (wait) add(std::to_string(wait) + " waiting");
    if (look) add("checking " + std::to_string(look) + (look == 1 ? " link" : " links"));
    if (speed > 0) add(fmtBytes(speed) + "/s");
    return t.empty() ? "Ready" : t;
}

static const std::pair<const char*, int> kPages[] = {{"Home", 0}, {"History", 3}, {"Following", 4}, {"Look", 1}, {"Settings", 2}};

void Ui::topBar() {
    float h = GetFrameHeight() + 4 * u, r = h * 0.44f;
    ImVec2 p = GetCursorScreenPos();
    drawSpool(GetWindowDrawList(), {p.x + r + 2 * u, p.y + h / 2}, r, C(T->accent), C(T->bg), spin);
    SetCursorPos({GetCursorPosX() + r * 2 + 10 * u, GetCursorPosY() + 2 * u});
    AlignTextToFramePadding();
    heading(fit(s.appTitle, 200 * u).c_str(), 1.2f);
    for (auto& [name, i] : kPages) {
        SameLine(0, i ? 3 * u : 16 * u);
        bool on = page == i;
        PushStyleColor(ImGuiCol_Button, on ? V(T->control) : ImVec4(0, 0, 0, 0));
        if (Button(name)) page = i;
        PopStyleColor();
        if (on) { ImVec2 a = GetItemRectMin(), b = GetItemRectMax(); GetWindowDrawList()->AddRectFilled({a.x + 7 * u, b.y - 2 * u}, {b.x - 7 * u, b.y}, C(T->accent)); }
    }
    SameLine();
    if (updateReady()) {
        BeginDisabled(e.busy());
        if (mainButton("Restart to update")) restart = true;
        EndDisabled();
        SetItemTooltip("Version %s is ready", e.appUpdateVersion.c_str());
        SameLine();
    }
    std::string st = fit(statusText(), GetContentRegionAvail().x - 6 * u);
    toRight(CalcTextSize(st.c_str()).x + 4 * u);
    AlignTextToFramePadding();
    PushStyleColor(ImGuiCol_Text, V(T->muted));
    TextUnformatted(st.c_str());
    PopStyleColor();
}

void Ui::sideMenu() {
    clearChild();
    BeginChild("menu", {112 * u, 0}, 0, ImGuiWindowFlags_NoScrollbar);
    PopStyleColor();
    float r = 13 * u;
    ImVec2 p = GetCursorScreenPos();
    drawSpool(GetWindowDrawList(), {p.x + r + u, p.y + r + u}, r, C(T->accent), C(T->bg), spin);
    SetCursorPos({r * 2 + 8 * u, 4 * u});
    heading(fit(s.appTitle, 74 * u).c_str(), 1.15f);
    SetCursorPosY(r * 2 + 10 * u);
    PushStyleVar(ImGuiStyleVar_ButtonTextAlign, {0, 0.5f});
    for (auto& [name, i] : kPages) {
        bool on = page == i;
        PushStyleColor(ImGuiCol_Button, on ? V(T->control) : ImVec4(0, 0, 0, 0));
        if (Button(name, {-FLT_MIN, 0})) page = i;
        PopStyleColor();
        if (on) { ImVec2 a = GetItemRectMin(), b = GetItemRectMax(); GetWindowDrawList()->AddRectFilled({a.x, a.y + 5 * u}, {a.x + 2.5f * u, b.y - 5 * u}, C(T->accent)); }
    }
    PopStyleVar();
    if (updateReady()) {
        BeginDisabled(e.busy());
        if (mainButton("Update", {-FLT_MIN, 0})) restart = true;
        EndDisabled();
        SetItemTooltip("Restart into version %s", e.appUpdateVersion.c_str());
    }
    muted(statusText().c_str());
    EndChild();
}

// ------------------------------------------------------------------- legacy

enum Icon { IcList, IcPaste, IcFiles, IcLook, IcGear, IcDown, IcClock, IcFollow };
static void drawIcon(ImDrawList* d, Icon k, ImVec2 c, float r, ImU32 col) {
    float th = std::max(1.5f, r * 0.14f);
    d->AddCircle(c, r, col, 32, th);
    float q = r * 0.5f;
    auto line = [&](float x0, float y0, float x1, float y1) { d->AddLine({c.x + x0 * q, c.y + y0 * q}, {c.x + x1 * q, c.y + y1 * q}, col, th); };
    switch (k) {
    case IcList: line(-1, -0.7f, 1, -0.7f); line(-1, 0, 1, 0); line(-1, 0.7f, 1, 0.7f); break;
    case IcPaste: line(-1, 0, 1, 0); line(0, -1, 0, 1); break;
    case IcFiles: line(-0.7f, -1, 0.2f, -1); line(0.2f, -1, 0.8f, -0.4f); line(0.8f, -0.4f, 0.8f, 1); line(0.8f, 1, -0.7f, 1); line(-0.7f, 1, -0.7f, -1); break;
    case IcLook: d->PathArcTo(c, r * 0.62f, -1.5707963f, 1.5707963f); d->PathFillConvex(col); break;
    case IcGear: d->AddCircle(c, r * 0.3f, col, 20, th); for (int i = 0; i < 8; i++) { float a = i * 0.7853982f; d->AddLine({c.x + std::cos(a) * r * 0.42f, c.y + std::sin(a) * r * 0.42f}, {c.x + std::cos(a) * r * 0.64f, c.y + std::sin(a) * r * 0.64f}, col, th); } break;
    case IcClock: line(0, -1, 0, 0.1f); line(0, 0.1f, 0.75f, 0.5f); break;
    case IcFollow: d->PathArcTo(c, q, -0.6f, 4.2f); d->PathStroke(col, 0, th); d->AddTriangleFilled({c.x + q * 0.15f, c.y - q * 0.75f}, {c.x + q * 1.35f, c.y - q * 0.9f}, {c.x + q * 1.05f, c.y + q * 0.2f}, col); break;
    case IcDown: line(0, -1, 0, 0.9f); line(-0.8f, 0.1f, 0, 0.95f); line(0.8f, 0.1f, 0, 0.95f); break;
    }
}

static bool toolButton(const char* name, Icon ic, bool on, float h, float u, bool strong = false) {
    float r = h * 0.29f, w = r * 2 + CalcTextSize(name).x + 17 * u;
    ImVec2 p = GetCursorScreenPos();
    bool hit = InvisibleButton(name, {w, h});
    ImDrawList* d = GetWindowDrawList();
    bool hot = (IsItemHovered() || IsItemFocused()) && GetStyle().Alpha > 0.9f;
    ImVec2 a{p.x + 1, p.y + 3 * u}, b{p.x + w - 1, p.y + h - 3 * u};
    if (hot || on) { d->AddRectFilled(a, b, C(mix(T->bg, T->accent, hot ? 0.16f : 0.09f)), T->roundControls); d->AddRect(a, b, C(mix(T->line, T->accent, 0.45f)), T->roundControls); }
    drawIcon(d, ic, {p.x + 6 * u + r, p.y + h / 2}, r, C(strong ? T->accent : T->text, strong ? 1.f : 0.72f));
    d->AddText({p.x + 11 * u + r * 2, p.y + (h - GetTextLineHeight()) / 2}, C(T->text), name);
    SameLine();
    return hit;
}

void Ui::toolbar() {
    float h = 40 * u;
    ImVec2 p = GetCursorScreenPos(), z = GetContentRegionAvail();
    ImDrawList* d = GetWindowDrawList();
    ImU32 top = C(mix(T->panel, {1, 1, 1}, 0.45f)), low = C(mix(T->panel, {0, 0, 0}, 0.05f));
    d->AddRectFilledMultiColor(p, {p.x + z.x, p.y + h}, top, top, low, low);
    d->AddRectFilled({p.x, std::floor(p.y + h)}, {p.x + z.x, std::floor(p.y + h) + 1}, C(T->line));
    float r = h * 0.33f;
    drawSpool(d, {p.x + r + 8 * u, p.y + h / 2}, r, C(T->accent), C(mix(T->panel, {1, 1, 1}, 0.2f)), spin);
    SetCursorPosX(GetCursorPosX() + r * 2 + 14 * u);
    if (toolButton("Downloads", IcList, page == 0, h, u)) page = 0;
    if (toolButton("Paste link", IcPaste, false, h, u)) pasteLinks();
    if (toolButton("Add files", IcFiles, false, h, u)) chooseFiles();
    if (toolButton("History", IcClock, page == 3, h, u)) page = 3;
    if (toolButton("Following", IcFollow, page == 4, h, u)) page = 4;
    if (toolButton("Look", IcLook, page == 1, h, u)) page = 1;
    if (toolButton("Settings", IcGear, page == 2, h, u)) page = 2;
    if (updateReady()) {
        BeginDisabled(e.busy());
        if (toolButton("Restart to update", IcDown, false, h, u, true)) restart = true;
        EndDisabled();
    }
    int ready = 0;
    for (auto& c : e.cards) ready += c->state == LinkCard::Ready;
    float w = h * 0.58f + CalcTextSize("Download all").x + 20 * u;
    if (GetContentRegionAvail().x > w) {
        toRight(w);
        BeginDisabled(!ready);
        if (toolButton("Download all", IcDown, false, h, u, ready > 0)) downloadAll();
        EndDisabled();
    }
    NewLine();
    SetCursorPosY(h + 1);
}

void Ui::statusBar() {
    ImVec2 p = GetCursorScreenPos(), z = GetContentRegionAvail();
    ImDrawList* d = GetWindowDrawList();
    d->AddRectFilled({p.x, std::floor(p.y)}, {p.x + z.x, std::floor(p.y) + 1}, C(T->line));
    std::string left = statusText(), right = e.toolVersion.empty() ? "" : "yt-dlp " + e.toolVersion;
    float y = p.y + (z.y - GetTextLineHeight()) / 2, rw = CalcTextSize(right.c_str()).x;
    d->AddText({p.x + 8 * u, y}, C(T->text), fit(left, z.x - rw - 40 * u).c_str());
    if (!right.empty()) {
        d->AddLine({p.x + z.x - rw - 16 * u, p.y + 4 * u}, {p.x + z.x - rw - 16 * u, p.y + z.y - 3 * u}, C(T->line));
        d->AddText({p.x + z.x - rw - 8 * u, y}, C(T->muted), right.c_str());
    }
}

// ===================================================================== home

static std::string formatName(const Format& f) {
    static const std::map<std::string, std::string> n = {{"mp3", "MP3"}, {"m4a", "M4A"}, {"opus", "Opus"}, {"ogg", "OGG"}, {"flac", "FLAC"}, {"wav", "WAV"},
        {"original", "original audio"}, {"mp4", "MP4"}, {"mkv", "MKV"}, {"webm", "WebM"}, {"mov", "MOV"}, {"avi", "AVI"}};
    std::string r = n.at(f.ext());
    if (f.audioOnly && f.audioFormat != "flac" && f.audioFormat != "wav" && f.audioFormat != "original")
        r += f.vbr && f.audioFormat == "mp3" ? " V" + std::to_string(f.vbrQuality) : " " + std::to_string(f.bitrate);
    return r;
}

static const Quality* pick(const std::vector<Quality>& q, int max) {
    if (q.empty()) return nullptr;
    for (auto& x : q) if (!max || x.height <= max) return &x;
    return &q.back();
}
static std::string qualityText(const Quality& q) {
    std::string t = q.label;
    if (q.label.rfind("4320", 0) == 0) t += " (8K)";
    if (q.label.rfind("2160", 0) == 0) t += " (4K)";
    if (q.hdr) t += " HDR";
    if (q.bytes > 0) t += ", " + fmtBytes(q.bytes);
    return t;
}

void Ui::submitLinks(const std::string& text) {
    page = 0;
    if (s.skipLookup) {
        auto l = extractLinks(text);
        std::string have;
        for (auto& x : l) { // ones you already have go through the list, where the warning shows
            if (s.warnOwned && e.owned("", x, s.format.audioOnly || soundOnlySite(x))) have += x + "\n"; else e.queueUrl(x, "", s.format);
        }
        if (!have.empty()) { e.addLinks(have); say("You already have one of these. It's in the list if you want it again."); }
        if (l.empty()) say("No YouTube or SoundCloud link in there."); else linkText.clear();
        return;
    }
    if (e.addLinks(text)) linkText.clear();
    else say("No YouTube or SoundCloud link in there.");
}
void Ui::pasteLinks() {
    const char* c = GetClipboardText();
    submitLinks(c ? c : "");
}
void Ui::chooseFiles() { later.push_back([this] { auto f = pickFiles(false); if (!f.empty()) dropFiles(f); }); }
void Ui::downloadAll() {
    std::vector<int> ids;
    for (auto& c : e.cards) if (c->state == LinkCard::Ready) ids.push_back(c->id);
    std::reverse(ids.begin(), ids.end()); // oldest first
    int had = 0;
    for (int id : ids) {
        for (auto& c : e.cards) if (c->id == id && s.warnOwned && !c->isList && !c->local && e.owned(c->key, c->url, c->fit(s.format).audioOnly)) { had++; id = 0; break; }
        if (id) e.queueCard(id, s.format);
    }
    if (had) say("Left out " + std::to_string(had) + (had == 1 ? " track" : " tracks") + " you already have.");
    page = 0;
}

void Ui::clipboard(const std::string& text) {
    if (!s.watchClipboard) return;
    if (!extractLinks(text).empty()) { submitLinks(text); say("Added a copied link."); }
}

void Ui::dropFiles(const std::vector<std::string>& paths) {
    std::vector<std::string> media;
    std::error_code ec;
    for (auto& p : paths) {
        if (!fs::is_regular_file(P(p), ec)) continue;
        std::string x = lower(S(P(p).extension()));
        if (x == ".jpg" || x == ".jpeg" || x == ".png" || x == ".bmp") { // a picture is a cover for the track being edited
            if (editing.size() == 1) for (auto& c : e.cards) if (c->id == *editing.begin()) { c->tags.on = true; c->tags.cover = p; e.touch(); }
            if (editing.size() != 1) say("To use a picture as a cover, press Edit on one track first.");
            continue;
        }
        media.push_back(p);
    }
    if (media.empty()) return;
    page = 0;
    if (!s.skipLookup) return e.addFiles(media);
    for (auto& p : media) e.queueFile(p, s.format);
    say(std::to_string(media.size()) + (media.size() == 1 ? " file" : " files") + " queued as " + formatName(s.format) + ".");
}

void Ui::setupCard() {
    if (e.tools.ready()) return;
    if (e.installing) {
        TextUnformatted(("Getting " + e.installStep).c_str());
        progressBar(e.installProgress, 12 * u, legacy() ? T->good : T->accent);
    } else {
        heading("One-time setup");
        muted("Spool needs three free helper programs from GitHub: yt-dlp, FFmpeg and Deno. They take about 470 MB and stay in this app's own folder.");
        if (!e.installError.empty()) colored(e.installError.c_str(), T->bad);
        if (mainButton("Set up now")) e.installTools(false);
    }
    rule();
}

void Ui::dropZone() {
    ImVec2 p = GetCursorScreenPos(), z = GetContentRegionAvail();
    if (z.y < 60 * u || z.x < 60 * u) return;
    bool hit = InvisibleButton("drop", z);
    bool hot = IsItemHovered() || IsItemFocused();
    ImDrawList* d = GetWindowDrawList();
    const char *l1 = "Drop files here, or paste a link", *l2 = "YouTube and SoundCloud, single links or whole playlists";
    float th = GetTextLineHeight(), big = GetFontSize() * 1.25f;
    float box = std::clamp(z.y - big - th - 60 * u, 40 * u, 128 * u), total = box + big + th + 20 * u;
    ImVec2 c{p.x + z.x / 2, p.y + (z.y - total) / 2 + box / 2};
    ImU32 line = C(hot ? T->accent : mix(T->muted, T->panel, 0.25f));
    dashedBox(d, {c.x - box / 2, c.y - box / 2}, {c.x + box / 2, c.y + box / 2}, std::min(T->rounding * 1.6f + (legacy() ? 14 : 0), 28.f) * u, line, 2.5f * u);
    drawSpool(d, c, box * 0.3f, C(T->accent), C(legacy() ? T->field : T->panel), spin);
    float y = c.y + box / 2 + 12 * u;
    PushFont(nullptr, GetStyle().FontSizeBase * 1.25f);
    std::string t1 = fit(l1, z.x - 16 * u);
    d->AddText({c.x - CalcTextSize(t1.c_str()).x / 2, y}, C(T->text), t1.c_str());
    PopFont();
    std::string t2 = fit(l2, z.x - 16 * u);
    d->AddText({c.x - CalcTextSize(t2.c_str()).x / 2, y + big + 5 * u}, C(T->muted), t2.c_str());
    if (hit) pasteLinks();
    SetItemTooltip("Click to paste the link you copied");
}

void Ui::homePage() {
    float gap = GetStyle().ItemSpacing.x, side = std::min((legacy() ? 292 : 326) * u, GetContentRegionAvail().x * 0.48f);
    auto left = [&] {
        clearChild();
        BeginChild("left", {s.formatOnLeft ? 0 : -(side + gap), 0}, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        PopStyleColor();
        // Link row
        float right = btnW("Add") + gap + (legacy() ? 0 : btnW("Paste") + btnW("Files") + gap * 2);
        SetNextItemWidth(-right);
        bool enter = InputTextWithHint("##links", "YouTube or SoundCloud link", &linkText, ImGuiInputTextFlags_EnterReturnsTrue);
        SameLine();
        BeginDisabled(trim(linkText).empty());
        if (btn("Add") || (enter && !trim(linkText).empty())) submitLinks(linkText);
        EndDisabled();
        if (!legacy()) {
            SameLine();
            if (mainButton("Paste")) pasteLinks();
            SetItemTooltip("Add the link you copied (Ctrl+V)");
            SameLine();
            if (btn("Files")) chooseFiles();
            SetItemTooltip("Convert audio or video from this computer");
        }
        // One list for links and downloads
        if (legacy()) PushStyleColor(ImGuiCol_ChildBg, V(T->field, bg.id ? 0.92f : 1.f));
        BeginChild("list", {0, 0}, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
        if (legacy()) PopStyleColor();
        setupCard();
        if (!e.cards.empty()) {
            int ready = 0;
            for (auto& c : e.cards) ready += c->state == LinkCard::Ready;
            if (ready > 1) {
                if (mainButton(("Download all " + std::to_string(ready)).c_str())) downloadAll();
                SameLine();
                if (btn("Clear links")) { auto v = e.cards; for (auto& c : v) e.removeCard(c->id); }
                rule();
            }
            auto cards = e.cards;
            for (auto& c : cards) linkRow(*c);
        }
        if (!e.jobs.empty()) {
            int queued = 0, over = 0;
            for (auto& j : e.jobs) { queued += j->state == Job::Queued; over += j->state != Job::Queued && j->state != Job::Running; }
            if (!e.running() && queued) { if (mainButton(("Start " + std::to_string(queued)).c_str())) e.start(); SameLine(); }
            AlignTextToFramePadding();
            label("Downloads");
            SameLine();
            toRight(btnW("Clear finished") + gap + btnW("Open folder"));
            if (btn("Open folder")) { std::error_code ec; auto dir = P(s.format.audioOnly ? s.audioDir : s.videoDir); fs::create_directories(dir, ec); openInShell(dir); }
            SameLine();
            BeginDisabled(!over);
            if (btn("Clear finished")) e.clearFinished();
            EndDisabled();
            rule();
            auto list = e.jobs;
            for (auto it = list.rbegin(); it != list.rend(); ++it) jobRow(**it);
        }
        if ((e.cards.empty() && e.jobs.empty()) || GetContentRegionAvail().y > 170 * u) dropZone();
        EndChild();
        EndChild();
    };
    auto right = [&] {
        if (legacy()) beginBox("Output", {s.formatOnLeft ? side : 0, 0}, 0);
        else BeginChild("format", {s.formatOnLeft ? side : 0, 0}, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
        formatPanel();
        EndChild();
    };
    if (s.formatOnLeft) { right(); SameLine(); left(); } else { left(); SameLine(); right(); }
}

void Ui::linkRow(LinkCard& c) {
    PushID(c.id);
    if (s.showThumbs && c.state != LinkCard::Failed && GetContentRegionAvail().x > 340 * u) {
        ImVec2 p = GetCursorScreenPos(), z{GetFrameHeight() * 2 * 16 / 9 + GetStyle().ItemSpacing.y * 1.5f, GetFrameHeight() * 2 + GetStyle().ItemSpacing.y};
        float r = T->roundPictures * dpi;
        if (!c.thumbFile.empty() && !thumbs.count(c.id)) thumbs[c.id] = loadTexture(c.thumbFile);
        auto t = thumbs.find(c.id);
        if (t != thumbs.end() && t->second.id) { // fill the frame, keeping the middle of the picture
            float k = std::max(z.x / t->second.w, z.y / t->second.h), cu = z.x / k / t->second.w / 2, cv = z.y / k / t->second.h / 2;
            GetWindowDrawList()->AddImageRounded((ImTextureID)(intptr_t)t->second.id, p, {p.x + z.x, p.y + z.y}, {0.5f - cu, 0.5f - cv}, {0.5f + cu, 0.5f + cv}, IM_COL32_WHITE, r);
        }
        else {
            GetWindowDrawList()->AddRectFilled(p, {p.x + z.x, p.y + z.y}, C(T->control), r);
            drawSpool(GetWindowDrawList(), {p.x + z.x / 2, p.y + z.y / 2}, z.y * 0.28f, C(mix(T->control, T->accent, 0.6f)), C(T->control), c.state == LinkCard::Looking ? spin : 0);
        }
        Dummy(z);
        SameLine();
    }
    BeginGroup();
    float w = GetContentRegionAvail().x, x = GetFrameHeight() + GetStyle().ItemSpacing.x;
    bool gone = false, get = false;
    auto title = [&](const std::string& t, const Color& col) {
        AlignTextToFramePadding();
        fitText(t, w - x, col);
        SameLine();
        toRight(GetFrameHeight());
        gone = closeButton("Remove");
    };
    if (c.state == LinkCard::Looking) {
        title(c.url, T->muted);
        AlignTextToFramePadding();
        TextUnformatted(e.tools.ready() ? "Checking qualities" : "Waiting for the setup");
    } else if (c.state == LinkCard::Failed) {
        title(c.url, T->muted);
        if (btn("Retry")) e.retryCard(c.id);
        SameLine();
        AlignTextToFramePadding();
        colored(c.error.c_str(), T->bad);
    } else {
        title(c.title, T->text);
        const Format f = c.fit(s.format);
        int chosen = 0;
        for (auto& y : c.entries) chosen += y.selected;
        if (!f.audioOnly && !c.isList) {
            const Quality* q = pick(c.qualities, f.heightLimit());
            SetNextItemWidth(std::min(w * 0.5f, 172 * u));
            if (BeginCombo("##quality", q ? qualityText(*q).c_str() : "Best")) {
                const Quality* def = pick(c.qualities, s.format.heightLimit());
                if (Selectable(("Same as output settings: " + def->label).c_str(), c.maxHeight < 0)) c.maxHeight = -1;
                for (auto& y : c.qualities) if (Selectable(qualityText(y).c_str(), c.maxHeight == y.height)) c.maxHeight = y.height;
                EndCombo();
            }
            SameLine();
        }
        if (c.isList) {
            bool open = openLists.count(c.id);
            if (btn((std::to_string(chosen) + " of " + std::to_string(c.entries.size()) + "###pick").c_str())) { if (open) openLists.erase(c.id); else openLists.insert(c.id); }
            SetItemTooltip(open ? "Hide the list" : "Choose which ones to download");
            SameLine();
        }
        const HistoryItem* had = s.warnOwned && !c.isList && !c.local ? e.owned(c.key, c.url, f.audioOnly) : nullptr;
        BeginDisabled(c.isList && !chosen);
        if (had ? btn("Get again###go") : mainButton(((c.local ? "Make " : "Get ") + formatName(f) + "###go").c_str())) get = true;
        EndDisabled();
        SameLine();
        if (c.isList) {
            bool mix = c.url.find("list=RD") != std::string::npos;
            BeginDisabled(mix || c.local);
            if (btn("Follow")) OpenPopup("follow");
            EndDisabled();
            if (mix) SetItemTooltip("YouTube mixes change all the time, so they can't be followed");
            else SetItemTooltip("Download new tracks as they're added");
            followPopup(c);
        } else {
            bool on = editing.count(c.id);
            if (btn(on ? "Close edit###edit" : c.tags.on ? "Edited###edit" : "Edit###edit")) { if (on) editing.erase(c.id); else { editing.insert(c.id); if (!c.tags.on) c.tags = startingTags(c); } }
            SetItemTooltip("Title, artist, cover and file name");
            SameLine();
            bool open = e.preview && e.preview->cardId == c.id;
            if (btn(open ? "Close trim###trim" : c.cutFrom > 0 || c.cutTo > 0 ? "Trimmed###trim" : "Trim###trim")) { if (open) closeTrimmer(); else { closeTrimmer(); e.openPreview(c.id); } }
            SetItemTooltip("Listen and choose where it starts and ends");
        }
        std::string info = c.uploader;
        auto add = [&](const std::string& t) { if (!t.empty()) info += (info.empty() ? "" : ", ") + t; };
        if (c.duration > 0) add(fmtTime(c.duration));
        if (f.audioOnly && !c.local) add(c.audioInfo);
        if (had) info = "You have this, from " + dateText(had->when);
        SameLine();
        AlignTextToFramePadding();
        if (GetContentRegionAvail().x > 40 * u) fitText(info, GetContentRegionAvail().x, had ? T->good : T->muted); else NewLine();
    }
    EndGroup();
    if (c.state == LinkCard::Ready && c.isList && openLists.count(c.id)) {
        if (btn("All")) for (auto& y : c.entries) y.selected = true;
        SameLine();
        if (btn("None")) for (auto& y : c.entries) y.selected = false;
        float line = GetFrameHeight() + 2 * u;
        PushStyleColor(ImGuiCol_ChildBg, V(mix(T->panel, T->bg, 0.5f)));
        BeginChild("entries", {0, std::min<float>(8, (float)c.entries.size()) * line + GetStyle().WindowPadding.y * 2}, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
        PushStyleVar(ImGuiStyleVar_ItemSpacing, {GetStyle().ItemSpacing.x, 2 * u});
        ImGuiListClipper clip;
        clip.Begin((int)c.entries.size(), line);
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
                PushID(i);
                auto& y = c.entries[i];
                std::string time = y.duration > 0 ? fmtTime(y.duration) : "";
                bool have = s.warnOwned && e.owned(y.key, y.url, c.fit(s.format).audioOnly);
                check(fit(std::to_string(i + 1) + ". " + y.title, GetContentRegionAvail().x - GetFrameHeight() - (have ? 130 : 70) * u).c_str(), &y.selected);
                if (have) { SameLine(); colored("have it", T->good); }
                if (!time.empty()) { SameLine(); toRight(CalcTextSize(time.c_str()).x); label(time.c_str()); }
                PopID();
            }
        PopStyleVar();
        EndChild();
        PopStyleColor();
    }
    if (c.state == LinkCard::Ready && !c.isList) {
        if (editing.count(c.id)) tagEditor(c);
        if (e.preview && e.preview->cardId == c.id) trimmer(c);
    }
    rule();
    if (get) { if (e.preview && e.preview->cardId == c.id) closeTrimmer(); editing.erase(c.id); e.queueCard(c.id, s.format); }
    if (gone) { editing.erase(c.id); e.removeCard(c.id); }
    PopID();
}

void Ui::jobRow(Job& j) {
    PushID(j.id);
    float gap = GetStyle().ItemSpacing.x, w = GetContentRegionAvail().x;
    bool stopped = j.state != Job::Running && j.state != Job::Queued;
    std::vector<const char*> names;
    if (j.state == Job::Done) names = {"Play", "Folder"};
    else if (stopped) names = {"Retry"};
    else names = {"Cancel"};
    if (!j.log.empty()) names.push_back("Log");
    float bw = stopped ? GetFrameHeight() : -gap;
    for (auto* n : names) bw += btnW(n) + gap;
    AlignTextToFramePadding();
    fitText(j.title, w - bw - gap, T->text);
    SameLine();
    toRight(bw);
    for (size_t i = 0; i < names.size(); i++) {
        std::string n = names[i];
        if (i) SameLine();
        if (!btn(names[i])) continue;
        if (n == "Play") openInShell(P(j.result));
        if (n == "Folder") revealInShell(P(j.result));
        if (n == "Retry") e.retry(j.id);
        if (n == "Cancel") e.cancel(j.id);
        if (n == "Log") openLog = openLog == j.id ? 0 : j.id;
    }
    bool gone = false;
    if (stopped) { SameLine(); gone = closeButton("Remove from the list. The file stays."); }

    std::string fmt = formatName(j.format);
    if (!j.format.audioOnly && j.format.maxHeight) fmt += " up to " + std::to_string(j.format.maxHeight) + "p";
    if (j.state == Job::Running) {
        std::string t = j.step;
        if (j.progress >= 0) t += " " + std::to_string((int)(j.progress * 100)) + "%";
        if (j.speed > 0) t += ", " + fmtBytes(j.speed) + "/s";
        if (j.eta >= 0) t += ", " + fmtTime(j.eta) + " left";
        float bar = w * 0.45f, h = GetTextLineHeight();
        progressBar(j.progress, h * (s.compactQueue ? 0.6f : 0.85f), legacy() ? T->good : T->accent, bar);
        SameLine();
        fitText(t, w - bar - gap, T->muted);
    } else if (j.state == Job::Failed) colored(j.error.c_str(), T->bad);
    else if (j.state == Job::Done) { if (!s.compactQueue) fitText(fmt + ", saved to " + j.result, w, T->good); }
    else if (j.state == Job::Queued) fitText(fmt + (e.running() ? ", waiting" : ", press Start"), w, T->muted);
    else fitText("Cancelled", w, T->muted);

    if (openLog == j.id && !j.log.empty()) {
        PushStyleColor(ImGuiCol_ChildBg, V(mix(T->panel, T->bg, 0.6f)));
        BeginChild("log", {0, 150 * u}, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
        PushFont(nullptr, GetStyle().FontSizeBase * 0.85f);
        PushTextWrapPos(0);
        for (auto& l : j.log) TextUnformatted(l.c_str());
        PopTextWrapPos();
        if (GetScrollY() >= GetScrollMaxY() - 20 * u) SetScrollHereY(1);
        PopFont();
        EndChild();
        PopStyleColor();
        if (btn("Copy log")) { std::string all; for (auto& l : j.log) all += l + "\n"; SetClipboardText(all.c_str()); say("Log copied."); }
    }
    rule();
    if (gone) e.removeJob(j.id);
    PopID();
}

static void dropArtistCheck(Settings& s) {
    check("Leave the artist out of song names", &s.dropArtist);
    SetItemTooltip("\"bleood - pperfect\" is saved as \"pperfect\".\nThe artist still goes in the artist tag. Music only.");
}

void Ui::formatPanel() {
    gLabel = legacy() ? 4.4f : 4.0f;
    Format& f = s.format;
    SetNextItemWidth(-(btnW("Save as") + GetStyle().ItemSpacing.x));
    auto cur = std::find_if(s.presets.begin(), s.presets.end(), [&](auto& x) { return x.name == f.name; });
    std::string shown = cur == s.presets.end() ? "Custom" : sameFormat(*cur, f) ? f.name : f.name + " (edited)";
    if (BeginCombo("##preset", shown.c_str(), ImGuiComboFlags_HeightLarge)) {
        int del = -1;
        for (int i = 0; i < (int)s.presets.size(); i++) {
            PushID(i);
            SetNextItemAllowOverlap();
            if (Selectable(s.presets[i].name.c_str(), s.presets[i].name == f.name)) f = s.presets[i];
            SameLine();
            toRight(CalcTextSize("Delete").x + GetStyle().FramePadding.x * 2);
            if (SmallButton("Delete")) del = i;
            PopID();
        }
        if (del >= 0) s.presets.erase(s.presets.begin() + del);
        Separator();
        if (Selectable("Bring back the built-in presets"))
            for (auto& p : builtInPresets())
                if (std::none_of(s.presets.begin(), s.presets.end(), [&](auto& x) { return x.name == p.name; })) s.presets.push_back(p);
        EndCombo();
    }
    SameLine();
    if (btn("Save as")) { presetName = f.name; OpenPopup("savepreset"); }
    if (BeginPopup("savepreset")) {
        label("Preset name");
        SetNextItemWidth(220 * u);
        if (IsWindowAppearing()) SetKeyboardFocusHere();
        bool enter = InputText("##n", &presetName, ImGuiInputTextFlags_EnterReturnsTrue);
        SameLine();
        BeginDisabled(trim(presetName).empty());
        if (mainButton("Save") || (enter && !trim(presetName).empty())) {
            f.name = trim(presetName);
            auto it = std::find_if(s.presets.begin(), s.presets.end(), [&](auto& x) { return x.name == f.name; });
            if (it != s.presets.end()) *it = f; else s.presets.push_back(f);
            say("Preset saved.");
            CloseCurrentPopup();
        }
        EndDisabled();
        EndPopup();
    }

    static const std::pair<const char*, const char*> video[] = {{"MP4", "mp4"}, {"MKV", "mkv"}, {"WebM", "webm"}, {"MOV", "mov"}, {"AVI", "avi"}};
    static const std::pair<const char*, const char*> sound[] = {{"MP3", "mp3"}, {"M4A", "m4a"}, {"Opus", "opus"}, {"OGG", "ogg"}, {"FLAC", "flac"}, {"WAV", "wav"}, {"Original", "original"}};
    auto choose = [&](bool audio, const char* v) { f.audioOnly = audio; (audio ? f.audioFormat : f.container) = v; };
    if (legacy()) {
        row("Format", [&] {
            full();
            std::string now;
            for (auto& [n, v] : video) if (!f.audioOnly && f.container == v) now = std::string(n) + " video";
            for (auto& [n, v] : sound) if (f.audioOnly && f.audioFormat == v) now = std::string(n) + " sound";
            if (BeginCombo("##fmt", now.c_str(), ImGuiComboFlags_HeightLarge)) {
                for (auto& [n, v] : video) if (Selectable((std::string(n) + " video").c_str(), !f.audioOnly && f.container == v)) choose(false, v);
                Separator();
                for (auto& [n, v] : sound) if (Selectable((std::string(n) + " sound").c_str(), f.audioOnly && f.audioFormat == v)) choose(true, v);
                EndCombo();
            }
        });
    } else {
        auto set = [&](const char* id, auto& list, bool audio) {
            PushID(id);
            bool first = true;
            for (auto& [n, v] : list) { if (pill(n, f.audioOnly == audio && (audio ? f.audioFormat : f.container) == v, first)) choose(audio, v); first = false; }
            PopID();
        };
        row("Video", [&] { set("v", video, false); });
        row("Sound", [&] { set("a", sound, true); });
    }

    bool lossless = f.audioFormat == "flac" || f.audioFormat == "wav";
    if (!f.audioOnly) {
        row("Quality", [&] { pills("h", f.maxHeight, {{"Best", 0}, {"4K", 2160}, {"1440p", 1440}, {"1080p", 1080}, {"720p", 720}, {"480p", 480}, {"360p", 360}}); });
        row("FPS", [&] { pills("fps", f.maxFps, {{"Best", 0}, {"60", 60}, {"30", 30}}); });
        if (f.container == "mp4" || f.container == "mov") {
            check("Plays in any app (H.264)", &f.compat);
            if (f.reencode != "none") muted("Off for now: Video encoding below decides the codec.");
            else muted(f.compat ? "1440p and 4K get converted, which takes longer." : "Faster, but older players can't open 1440p and 4K.");
        }
        if (f.container == "avi") muted("For old players. Always re-encodes the video.");
    } else if (lossless) {
        row("Depth", [&] { pills("bits", f.bitDepth, {{"16-bit", 16}, {"24-bit", 24}}); });
        muted("Bigger file, same sound: the site already compressed it.");
    } else if (f.audioFormat == "original") muted("The site's own sound, not converted again.");
    else {
        if (!(f.vbr && f.audioFormat == "mp3")) row("Bitrate", [&] { pills("br", f.bitrate, {{"320", 320}, {"256", 256}, {"192", 192}, {"160", 160}, {"128", 128}, {"96", 96}, {"64", 64}}); });
        else row("Quality", [&] { full(); SliderInt("##vbr", &f.vbrQuality, 0, 9, f.vbrQuality == 0 ? "V0, best" : f.vbrQuality == 9 ? "V9, smallest" : "V%d"); });
        if (f.audioFormat == "mp3") check("Variable bitrate", &f.vbr);
        if (f.audioFormat == "opus" && f.bitrate > 256) muted("Opus tops out at 256.");
    }

    auto section = [&](const char* n) { bool o = CollapsingHeader(n); bevel(); return o; };
    if (section("Cut")) {
        row("From", [&] { SetNextItemWidth(90 * u); InputTextWithHint("##from", "0:00", &f.start); SameLine(); TextUnformatted("to"); SameLine(); SetNextItemWidth(90 * u); InputTextWithHint("##to", "the end", &f.end); });
        double a = 0, b = 0;
        bool oa = trim(f.start).empty() || parseTime(f.start, a), ob = trim(f.end).empty() || parseTime(f.end, b);
        if (!oa || !ob) colored("Write times like 1:23 or 0:45.5", T->bad);
        else if (b > 0 && b <= a) colored("The end has to come after the start.", T->bad);
        if (!f.audioOnly) { check("Cut on the exact frame", &f.exactCut); muted("Off is fast but may start a few seconds early."); }
    }
    if (section("Sound shaping")) {
        check("Even out loudness", &f.normalize);
        if (f.normalize) { full(); SliderFloat("##lufs", &f.lufs, -24, -8, "Target %.0f LUFS"); }
        row("Volume", [&] { full(); SliderFloat("##gain", &f.gainDb, -20, 20, "%+.1f dB"); });
        row("Fade in", [&] { full(); SliderFloat("##fi", &f.fadeIn, 0, 15, "%.1f s"); });
        row("Fade out", [&] { full(); SliderFloat("##fo", &f.fadeOut, 0, 15, "%.1f s"); });
        if (f.audioOnly) {
            row("Speed", [&] { full(); SliderFloat("##sp", &f.speed, 0.5f, 2, "%.2fx"); });
            f.speed = std::round(f.speed * 100) / 100;
            check("Keep the pitch", &f.keepPitch);
        }
        row("Rate", [&] { pills("sr", f.sampleRate, {{"Keep", 0}, {"44.1k", 44100}, {"48k", 48000}, {"96k", 96000}}); });
        row("Channels", [&] { pills("ch", f.channels, {{"Keep", 0}, {"Stereo", 2}, {"Mono", 1}}); });
        if (!f.audioOnly) row("Bitrate", [&] { pills("br2", f.bitrate, {{"320", 320}, {"256", 256}, {"192", 192}, {"128", 128}}); });
        if (btn("Reset sound")) { Format n; f.normalize = n.normalize; f.lufs = n.lufs; f.gainDb = f.fadeIn = f.fadeOut = 0; f.speed = 1; f.keepPitch = true; f.sampleRate = f.channels = 0; }
    }
    if (!f.audioOnly && section("Video encoding")) {
        row("Convert", [&] { pills("re", f.reencode, {{"Only if needed", std::string("none")}, {"H.264", "h264"}, {"H.265", "h265"}, {"AV1", "av1"}}); });
        if (f.container == "webm" && f.reencode != "none" && f.reencode != "av1") muted("WebM can't hold this, so it will use VP9.");
        std::string found = e.gpuEncoder == "nvenc" ? "Auto (NVIDIA)" : e.gpuEncoder == "amf" ? "Auto (AMD)" : e.gpuEncoder == "qsv" ? "Auto (Intel)" : e.gpuEncoder == "cpu" ? "Auto (CPU)" : "Auto";
        row("Use", [&] { pills("enc", f.encoder, {{found.c_str(), std::string("auto")}, {"CPU", "cpu"}, {"NVIDIA", "nvenc"}, {"AMD", "amf"}, {"Intel", "qsv"}}); });
        row("Quality", [&] { full(); SliderInt("##crf", &f.quality, 10, 40, "%d, lower is better"); });
        row("Effort", [&] { pills("sp", f.encodeSpeed, {{"Fast", 0}, {"Balanced", 1}, {"Small file", 2}}); });
        row("Prefer", [&] { pills("codec", f.preferCodec, {{"Any", std::string("any")}, {"H.264", "h264"}, {"VP9", "vp9"}, {"AV1", "av1"}}); });
        check("Allow HDR", &f.allowHdr);
    }
    if (section("Cover, tags, subtitles")) {
        check("Cover in the file", &f.embedCover);
        check("Cover as a separate picture", &f.saveCover);
        check("Title, artist and other tags", &f.embedTags);
        if (!f.audioOnly) {
            check("Chapters", &f.embedChapters);
            check("Subtitles", &f.subtitles);
            if (f.subtitles) {
                Indent();
                InputTextWithHint("Languages", "en,es,ja", &f.subLangs);
                check("Auto-generated too", &f.autoSubtitles);
                check("As separate files too", &f.saveSubtitles);
                Unindent();
            }
        }
    }
    if (section("File name")) {
        if (f.audioOnly) dropArtistCheck(s);
        pills("fn", f.fileName, {{"Title", std::string("%(title)s")}, {"Artist - Title", "%(artist,uploader)s - %(title)s"}, {"Channel folder", "%(uploader)s/%(title)s"}, {"Date, title", "%(upload_date)s %(title)s"}});
        full(); InputText("##tpl", &f.fileName);
        muted("Fields: %(title)s, %(uploader)s, %(height)s, %(id)s. A / makes a folder.");
    }
    if (section("Extra commands")) {
        muted("For power users. Added as they are.");
        row("yt-dlp", [&] { full(); InputText("##ey", &f.extraYtdlp); });
        row("ffmpeg", [&] { full(); InputText("##ef", &f.extraFfmpeg); });
    }
    gLabel = 4.9f;
}

// ================================================================ tag editor

static std::string stemOf(const std::string& p) { return S(P(p).stem()); }

TagEdit Ui::startingTags(const LinkCard& c) {
    TagEdit t;
    std::string raw = !c.trackTitle.empty() ? c.trackTitle : c.local ? stemOf(c.url) : c.title, who = !c.trackArtist.empty() ? c.trackArtist : c.uploader;
    t.title = raw; t.artist = who;
    t.fileName = c.local ? stemOf(c.url) : c.title;
    if (s.cleanTitles && c.fit(s.format).audioOnly) {
        CleanName n = cleanName(raw, who);
        t.title = n.title; t.artist = n.artist;
        t.fileName = stripJunk(t.fileName);
    }
    if (s.dropArtist && c.fit(s.format).audioOnly) {
        t.title = splitName(t.title, who).title;
        t.fileName = splitName(t.fileName, who).title;
    }
    t.fileName = safeFileName(t.fileName);
    t.album = c.album; t.genre = c.genre; t.year = c.year; t.track = c.trackNo;
    return t;
}

void Ui::tagEditor(LinkCard& c) {
    TagEdit& t = c.tags;
    bool ch = false;
    float side = 118 * u;
    BeginGroup();
    Tex pic;
    auto th = thumbs.find(c.id);
    if (!t.cover.empty()) {
        auto& own = covers[c.id];
        if (own.first != t.cover) { freeTexture(own.second); own = {t.cover, loadTexture(t.cover)}; if (!own.second.id) { say("That picture couldn't be opened."); t.cover.clear(); } }
        pic = own.second;
    } else if (th != thumbs.end()) pic = th->second;
    ImVec2 p = GetCursorScreenPos();
    float r = T->roundPictures * dpi;
    GetWindowDrawList()->AddRectFilled(p, {p.x + side, p.y + side}, C(T->control), r);
    if (pic.id) {
        float k = std::min(side / pic.w, side / pic.h), w = pic.w * k, h = pic.h * k;
        ImVec2 a{p.x + (side - w) / 2, p.y + (side - h) / 2};
        GetWindowDrawList()->AddImageRounded((ImTextureID)(intptr_t)pic.id, a, {a.x + w, a.y + h}, {0, 0}, {1, 1}, IM_COL32_WHITE, r);
    } else drawSpool(GetWindowDrawList(), {p.x + side / 2, p.y + side / 2}, side * 0.25f, C(mix(T->control, T->accent, 0.6f)), C(T->control));
    Dummy({side, side});
    if (btn("Change cover", {side, 0})) later.push_back([this, id = c.id] {
        auto f = pickFiles(true);
        std::lock_guard l(e.mutex);
        if (!f.empty()) for (auto& x : e.cards) if (x->id == id) { x->tags.on = true; x->tags.cover = f[0]; e.touch(); }
    });
    if (!t.cover.empty() && btn("Original", {side, 0})) { t.cover.clear(); ch = true; }
    EndGroup();
    SameLine();
    BeginGroup();
    auto field = [&](const char* name, std::string& v) { PushID(name); row(name, [&] { full(); ch |= InputText("##v", &v); }); PopID(); };
    field("Title", t.title);
    field("Artist", t.artist);
    field("Album", t.album);
    field("Genre", t.genre);
    row("Year", [&] { SetNextItemWidth(70 * u); ch |= InputText("##year", &t.year); SameLine(); label("Track"); SameLine(); SetNextItemWidth(70 * u); ch |= InputTextWithHint("##track", "3/12", &t.track); });
    field("File name", t.fileName);
    BeginDisabled(c.finding || trim(t.title).empty() || trim(t.artist).empty());
    if (mainButton(c.finding ? "Searching###find" : "Find tags###find")) e.findTagsFor(c.id);
    EndDisabled();
    SetItemTooltip("Looks up the album, year, track number, genre and cover on MusicBrainz");
    sameLineFor("Clean up");
    if (btn("Clean up")) { CleanName n = cleanName(t.title, t.artist); t.title = n.title; t.artist = n.artist; t.fileName = safeFileName(s.dropArtist ? splitName(stripJunk(t.fileName), t.artist).title : stripJunk(t.fileName)); ch = true; }
    SetItemTooltip("Drops things like (Official Video) and splits \"Artist - Song\"");
    sameLineFor("Swap artist and title");
    if (btn("Swap artist and title")) { std::swap(t.title, t.artist); ch = true; }
    sameLineFor("Name file from tags");
    if (btn("Name file from tags")) { t.fileName = safeFileName(t.artist.empty() || s.dropArtist ? t.title : t.artist + " - " + t.title); ch = true; }
    sameLineFor("Undo all");
    if (btn("Undo all")) { t = startingTags(c); e.touch(); ch = false; }
    if (!c.foundNote.empty()) muted(c.foundNote.c_str());
    std::string ext = c.fit(s.format).ext();
    if (!t.cover.empty() && (ext == "wav" || ext == "webm" || ext == "mov" || ext == "avi")) colored("This format can't hold a cover. The tags still go in.", T->bad);
    EndGroup();
    if (ch) { t.on = true; e.touch(); }
}

// =================================================================== trimmer

static std::string cutTime(double t) {
    char b[32];
    int m = (int)(t / 60);
    if (m >= 60) snprintf(b, sizeof b, "%d:%02d:%05.2f", m / 60, m % 60, t - m * 60);
    else snprintf(b, sizeof b, "%d:%05.2f", m, t - m * 60);
    return b;
}

void Ui::closeTrimmer() { player.unload(); shownPreview.reset(); dragging = 0; e.closePreview(); }

void Ui::trimmer(LinkCard& c) {
    auto pv = e.preview;
    if (pv->state == Preview::Loading) {
        AlignTextToFramePadding();
        muted("Loading the sound so you can listen");
        progressBar(-1, 12 * u, legacy() ? T->good : T->accent);
        return;
    }
    if (pv->state == Preview::Failed) return colored(pv->error.c_str(), T->bad);
    const Pcm& pcm = *pv->pcm;
    const double len = pcm.seconds(), least = std::min(0.2, len);
    double a = std::min(c.cutFrom, std::max(0.0, len - least)), b = c.cutTo > 0 ? std::min(c.cutTo, len) : len;
    bool set = false;
    if (shownPreview != pv) {
        shownPreview = pv;
        viewA = 0; viewB = len; dragging = 0;
        fromText = cutTime(a); toText = cutTime(b);
        if (!player.load(pv->pcm)) say("No sound device was found, so you can't listen, but you can still drag the handles.");
        player.seek(a);
    }
    auto toggle = [&] {
        if (player.playing()) return player.pause();
        double p = player.position();
        if (p < a - 0.01 || p >= b - 0.03) p = a;
        player.play(p, b);
    };

    // Waveform
    ImGuiIO& io = GetIO();
    ImDrawList* d = GetWindowDrawList();
    ImVec2 p = GetCursorScreenPos();
    float w = std::max(50.f, std::floor(GetContentRegionAvail().x)), h = 78 * u, grip = 9 * u;
    InvisibleButton("wave", {w, h});
    bool hover = IsItemHovered();
    if (hover) SetItemKeyOwner(ImGuiKey_MouseWheelY); // zoom instead of scrolling the list
    auto xOf = [&](double t) { return p.x + float((t - viewA) / (viewB - viewA)) * w; };
    auto tOf = [&](float x) { return viewA + (viewB - viewA) * std::clamp((x - p.x) / w, 0.f, 1.f); };
    if (hover && io.MouseWheel != 0) {
        double m = tOf(io.MousePos.x), span = std::clamp((viewB - viewA) * std::pow(0.8, io.MouseWheel), std::min(2.0, len), len);
        double f = (m - viewA) / (viewB - viewA);
        viewA = std::clamp(m - span * f, 0.0, len - span);
        viewB = viewA + span;
    }
    float da = std::fabs(io.MousePos.x - xOf(a)), db = std::fabs(io.MousePos.x - xOf(b));
    bool nearA = da <= grip && da <= db, nearB = db <= grip && !nearA;
    if (IsItemActivated()) dragging = nearA ? 1 : nearB ? 2 : 3;
    if (IsItemActive()) {
        double t = tOf(io.MousePos.x);
        if (dragging == 1) { a = std::clamp(t, 0.0, b - least); set = true; }
        if (dragging == 2) { b = std::clamp(t, a + least, len); set = true; }
        if (dragging == 3) { bool was = player.playing(); player.pause(); player.seek(t); if (was) player.play(t, t < b ? b : len); }
    }
    if (IsItemDeactivated()) { // hear the result right after moving a handle
        if (dragging == 1) player.play(a, b);
        if (dragging == 2) player.play(std::max(a, b - 2.5), b);
        dragging = 0;
    }
    if ((hover && (nearA || nearB)) || dragging == 1 || dragging == 2) SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    double now = player.position();
    if (player.playing() && dragging == 0 && (now > viewB || now < viewA)) { double span = viewB - viewA; viewA = std::clamp(now - span * 0.1, 0.0, len - span); viewB = viewA + span; }

    d->AddRectFilled(p, {p.x + w, p.y + h}, C(mix(T->panel, T->bg, 0.6f)), T->roundControls);
    d->PushClipRect(p, {p.x + w, p.y + h}, true);
    float step = std::max(2.f, std::round(3 * dpi)), mid = p.y + h / 2;
    double per = (viewB - viewA) / w;
    d->AddRectFilled({xOf(a), p.y}, {xOf(b), p.y + h}, C(T->accent, 0.13f));
    for (float x = 0; x < w; x += step) {
        double t = viewA + x * per;
        float v = std::max(1.f, std::pow(pcm.peak(t, t + step * per), 0.8f) * (h * 0.46f));
        d->AddRectFilled({p.x + x, mid - v}, {p.x + x + step - 1, mid + v}, C(t >= a && t <= b ? T->accent : mix(T->muted, T->bg, 0.5f)));
    }
    for (int i = 0; i < 2; i++) {
        float x = std::round(std::clamp(xOf(i ? b : a), p.x, p.x + w)), tw = 7 * u, s1 = i ? -1.f : 1.f;
        if (xOf(i ? b : a) < p.x - 1 || xOf(i ? b : a) > p.x + w + 1) continue;
        d->AddRectFilled({x - (i ? 2 * u : 0), p.y}, {x + (i ? 0 : 2 * u), p.y + h}, C(T->text));
        d->AddRectFilled({std::min(x, x + s1 * tw), mid - 13 * u}, {std::max(x, x + s1 * tw), mid + 13 * u}, C(T->text), 2 * u); // something to grab
    }
    float px = std::round(xOf(now));
    d->AddRectFilled({px - 0.5f * u, p.y}, {px + 1 * u, p.y + h}, C(T->good));
    d->PopClipRect();

    // Overview, only needed when zoomed in
    if (viewB - viewA < len - 0.01) {
        ImVec2 q = GetCursorScreenPos();
        float oh = 9 * u;
        InvisibleButton("overview", {w, oh});
        if (IsItemActive()) { double span = viewB - viewA; viewA = std::clamp((io.MousePos.x - q.x) / w * len - span / 2, 0.0, len - span); viewB = viewA + span; }
        d->AddRectFilled(q, {q.x + w, q.y + oh}, C(T->control), oh / 2);
        d->AddRectFilled({q.x + float(viewA / len) * w, q.y}, {q.x + std::max(float(viewB / len) * w, float(viewA / len) * w + oh), q.y + oh}, C(T->muted), std::min(oh / 2, T->roundBars));
    }

    // Controls
    if (mainButton(player.playing() ? "Pause###play" : "Play###play", {btnW("Pause"), 0}) || (!io.WantTextInput && IsKeyPressed(ImGuiKey_Space, false) && !IsAnyItemFocused())) toggle();
    SameLine();
    if (btn("Hear start")) player.play(a, std::min(b, a + 3));
    SameLine();
    if (btn("Hear end")) player.play(std::max(a, b - 3), b);
    sameLineFor("Start here");
    if (btn("Start here")) { a = std::clamp(now, 0.0, b - least); set = true; }
    SetItemTooltip("Start at the green line");
    sameLineFor("End here");
    if (btn("End here")) { b = std::clamp(now, a + least, len); set = true; }
    SetItemTooltip("End at the green line");
    sameLineFor("Reset trim");
    if (btn("Reset trim")) { a = 0; b = len; viewA = 0; viewB = len; set = true; }
    AlignTextToFramePadding();
    label("From");
    SameLine();
    auto timeField = [&](const char* id, std::string& text, double& v, double lo, double hi) {
        SetNextItemWidth(82 * u);
        InputText(id, &text);
        if (IsItemDeactivatedAfterEdit()) { double t; if (parseTime(text, t)) { v = std::clamp(t, lo, hi); set = true; } else text = cutTime(v); }
        return IsItemActive();
    };
    bool ta = timeField("##from", fromText, a, 0, b - least);
    SameLine();
    label("to");
    SameLine();
    bool tb = timeField("##to", toText, b, a + least, len);
    SameLine();
    fitText("Keeps " + fmtTime(b - a) + " of " + fmtTime(len) + ". Scroll on the sound to zoom.", GetContentRegionAvail().x, T->muted);
    if (set) {
        c.cutFrom = a > 0.02 ? a : 0;
        c.cutTo = b < len - 0.02 ? b : 0;
        if (!ta) fromText = cutTime(a);
        if (!tb) toText = cutTime(b);
        e.touch();
    }
    if (!c.fit(s.format).audioOnly) muted("Cutting a video exactly means converting it, so it takes longer.");
}

// ================================================================= following

static std::string everyText(int h) { return h == 1 ? "hour" : h == 24 ? "day" : std::to_string(h) + " hours"; }

void Ui::followPopup(LinkCard& c) {
    SetNextWindowSizeConstraints({320 * u, 0}, {380 * u, FLT_MAX});
    if (!BeginPopup("follow")) return;
    heading("Follow this playlist");
    muted(("While Spool is open, it looks for new tracks every " + everyText(s.followHours) + " and downloads them as " + formatName(c.fit(s.format)) + ".").c_str());
    if (radio("Only tracks added from now on", !followAll)) followAll = false;
    if (radio("Also get everything that's in it now", followAll)) followAll = true;
    check("Put them in their own folder", &followFolder);
    if (mainButton("Start following")) {
        e.follow(c.id, s.format, followAll, followFolder);
        say("Following. You can see it on the Following page.");
        CloseCurrentPopup();
    }
    EndPopup();
}

void Ui::followPage() {
    clearChild();
    BeginChild("followscroll");
    PopStyleColor();
    AlignTextToFramePadding();
    label("Look for new tracks every");
    SameLine();
    BeginGroup();
    pills("fh", s.followHours, {{"Hour", 1}, {"3 hours", 3}, {"6 hours", 6}, {"12 hours", 12}, {"Day", 24}});
    EndGroup();
    if (!e.follows.empty()) {
        sameLineFor("Check all now");
        if (btn("Check all now")) e.checkFollow("");
    }
    if (legacy()) PushStyleColor(ImGuiCol_ChildBg, V(T->field, bg.id ? 0.92f : 1.f));
    BeginChild("follows", {0, 0}, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    if (legacy()) PopStyleColor();
    if (e.follows.empty()) {
        heading("Nothing followed yet");
        muted("Paste a YouTube or SoundCloud playlist on the first page and press Follow. Spool then downloads new tracks as they're added, as long as it's open.");
    }
    auto list = e.follows;
    for (auto& f : list) {
        PushID(f->uid.c_str());
        float gap = GetStyle().ItemSpacing.x, w = GetContentRegionAvail().x;
        const char* pause = f->paused ? "Resume" : "Pause";
        float bw = btnW("Check now") + btnW(pause) + btnW("Folder") + GetFrameHeight() + gap * 3;
        AlignTextToFramePadding();
        fitText(f->title, w - bw - gap, T->text);
        SameLine();
        toRight(bw);
        BeginDisabled(f->checking || f->paused);
        if (btn("Check now")) e.checkFollow(f->uid);
        EndDisabled();
        SameLine();
        if (btn(pause)) { f->paused = !f->paused; e.touch(); }
        SameLine();
        if (btn("Folder")) {
            fs::path dir = P(f->format.audioOnly ? s.audioDir : s.videoDir);
            if (!f->subdir.empty()) dir /= P(f->subdir);
            std::error_code ec;
            fs::create_directories(dir, ec);
            openInShell(dir);
        }
        SameLine();
        bool gone = closeButton("Stop following. Your files stay.");
        std::string t = formatName(f->format) + ", " + std::to_string(f->total) + (f->total == 1 ? " track" : " tracks") + ", " + std::to_string(f->fetched) + " downloaded by Spool, ";
        t += f->checking ? "checking now" : f->paused ? "paused" : f->lastCheck ? "checked " + agoText(f->lastCheck) : "checking soon";
        if (!f->error.empty()) colored(("The last check didn't work: " + f->error).c_str(), T->bad);
        else fitText(t, w, T->muted);
        Format now = s.format;
        if (soundOnlySite(f->url)) now.audioOnly = true;
        if (formatName(now) != formatName(f->format)) { if (SmallButton(("Switch to " + formatName(now)).c_str())) { f->format = now; e.touch(); } }
        rule();
        if (gone) e.removeFollow(f->uid);
        PopID();
    }
    EndChild();
    EndChild();
}

// =================================================================== history

void Ui::historyPage() {
    float cw = btnW("Clear history") + GetStyle().ItemSpacing.x;
    SetNextItemWidth(-cw);
    InputTextWithHint("##hf", "Search what you've downloaded", &historyFilter);
    SameLine();
    BeginDisabled(e.history.empty());
    if (btn("Clear history")) OpenPopup("clear");
    EndDisabled();
    if (BeginPopup("clear")) {
        TextUnformatted("Forget everything you've downloaded? Your files stay.");
        if (mainButton("Clear it")) { e.clearHistory(); CloseCurrentPopup(); }
        SameLine();
        if (btn("Keep it")) CloseCurrentPopup();
        EndPopup();
    }
    if (historySeen != e.history.size() || shownFilter != historyFilter) {
        historySeen = e.history.size();
        shownFilter = historyFilter;
        historyRows.clear();
        std::string q = lower(trim(historyFilter));
        for (size_t i = e.history.size(); i-- > 0;) if (q.empty() || lower(e.history[i].title).find(q) != std::string::npos || lower(e.history[i].url).find(q) != std::string::npos) historyRows.push_back(i);
    }
    if (legacy()) PushStyleColor(ImGuiCol_ChildBg, V(T->field, bg.id ? 0.92f : 1.f));
    BeginChild("history", {0, 0}, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    if (legacy()) PopStyleColor();
    if (e.history.empty()) { heading("No history yet"); muted("Everything you download from now on shows up here, and Spool tells you when you paste something you already have."); }
    else if (historyRows.empty()) muted("Nothing matches that.");
    size_t remove = (size_t)-1;
    float line = GetFrameHeight() + 1 + GetStyle().ItemSpacing.y * 2, gap = GetStyle().ItemSpacing.x;
    ImGuiListClipper clip;
    clip.Begin((int)historyRows.size(), line);
    while (clip.Step())
        for (int k = clip.DisplayStart; k < clip.DisplayEnd; k++) {
            const HistoryItem h = e.history[historyRows[k]];
            PushID((int)historyRows[k]);
            bool there = e.fileThere(h.result);
            const char* act = there ? "Play" : "Get again";
            float w = GetContentRegionAvail().x, bw = btnW("Get again") + btnW("Folder") + GetFrameHeight() + gap * 2, info = 150 * u;
            AlignTextToFramePadding();
            fitText(h.title, w - bw - info - gap * 2, there ? T->text : T->muted);
            SameLine();
            toRight(bw + info + gap);
            fitText(lower(h.format) + ", " + (there ? dateText(h.when) : "file moved"), info, T->muted);
            SameLine();
            toRight(bw);
            if (btn(act, {btnW("Get again"), 0})) {
                if (there) openInShell(P(h.result));
                else if (h.local) say("That was a file from your computer. Drop it on Spool again.");
                else { page = 0; e.addLinks(h.url); }
            }
            SameLine();
            BeginDisabled(!there);
            if (btn("Folder")) revealInShell(P(h.result));
            EndDisabled();
            SameLine();
            if (closeButton("Forget this one. The file stays.")) remove = historyRows[k];
            rule();
            PopID();
        }
    EndChild();
    if (remove != (size_t)-1) { e.removeHistory(remove); historySeen = (size_t)-1; }
}

// ===================================================================== look

void Ui::applyTheme(const Theme& x) {
    Theme keep = s.theme;
    if (x.style != keep.style) s.otherTheme = keep;
    s.theme = x;
    Theme& t = s.theme; // things that are taste rather than theme stay as they were
    t.fontSize = keep.fontSize; t.font = keep.font; t.opacity = keep.opacity; t.spacing = keep.spacing;
    themeChanged = true;
}

void Ui::lookPage() {
    clearChild();
    BeginChild("lookscroll");
    PopStyleColor();
    Theme& t = s.theme;

    AlignTextToFramePadding();
    label("Style");
    SameLine();
    if (radio("Modern", t.style == 0) && t.style != 0) applyTheme(Theme(s.otherTheme));
    SameLine();
    if (radio("Legacy", t.style == 1) && t.style != 1) applyTheme(Theme(s.otherTheme));
    SetItemTooltip("Looks like a stock Windows program: toolbar, drop-downs, group boxes, status bar");

    // Themes, each drawn in its own colours
    float sw = 104 * u, sh = 50 * u;
    auto swatch = [&](const Theme& x) {
        ImVec2 p = GetCursorScreenPos(), q{p.x + sw, p.y + sh};
        bool hit = InvisibleButton("t", {sw, sh}), on = t.name == x.name;
        ImDrawList* d = GetWindowDrawList();
        float r = std::min(x.rounding, 10.f) * u, k = std::min(x.roundControls, 6.f) * u;
        d->AddRectFilled(p, q, C(x.bg), r);
        d->AddRectFilled({p.x + 6 * u, p.y + 6 * u}, {q.x - 6 * u, p.y + 25 * u}, C(x.style ? x.field : x.panel), r * 0.6f);
        if (x.style) d->AddRect({p.x + 6 * u, p.y + 6 * u}, {q.x - 6 * u, p.y + 25 * u}, C(x.line));
        drawSpool(d, {p.x + 17 * u, p.y + 15.5f * u}, 7 * u, C(x.accent), C(x.style ? x.field : x.panel));
        d->AddRectFilled({p.x + 30 * u, p.y + 11 * u}, {p.x + 58 * u, p.y + 20 * u}, C(x.accent), k);
        d->AddRectFilled({p.x + 62 * u, p.y + 11 * u}, {q.x - 11 * u, p.y + 20 * u}, C(x.control), k);
        d->PushClipRect(p, q, true);
        d->AddText({p.x + 7 * u, p.y + 28 * u}, C(x.text), x.name.c_str());
        d->PopClipRect();
        bool hot = IsItemHovered() || IsItemFocused();
        d->AddRect(p, q, C(on ? t.accent : hot ? t.text : t.line), r, 0, on ? 2 * u : 1);
        if (hit) applyTheme(Theme(x));
    };
    static const std::vector<Theme> builtin = builtInThemes();
    auto all = builtin;
    all.insert(all.end(), s.themes.begin(), s.themes.end());
    int del = -1;
    for (int i = 0; i < (int)all.size(); i++) {
        if (i) { SameLine(); if (GetContentRegionAvail().x < sw) NewLine(); }
        PushID(i);
        swatch(all[i]);
        if (i >= (int)builtin.size() && BeginPopupContextItem("ctx")) { if (Selectable("Delete theme")) del = i - (int)builtin.size(); EndPopup(); }
        PopID();
    }
    if (del >= 0) s.themes.erase(s.themes.begin() + del);
    SetNextItemWidth(170 * u);
    InputTextWithHint("##tn", "Name your theme", &themeName);
    SameLine();
    BeginDisabled(trim(themeName).empty());
    if (mainButton("Save theme")) {
        t.name = trim(themeName);
        auto it = std::find_if(s.themes.begin(), s.themes.end(), [&](auto& x) { return x.name == t.name; });
        if (it != s.themes.end()) *it = t; else s.themes.push_back(t);
        themeName.clear();
        say("Theme saved. Right-click it to delete.");
    }
    EndDisabled();
    sameLineFor("Copy to share");
    if (btn("Copy to share")) { SetClipboardText(themeToText(t).c_str()); say("Theme copied. Paste it to a friend."); }
    sameLineFor("Paste a theme");
    if (btn("Paste a theme")) {
        const char* c = GetClipboardText();
        Theme x = t;
        if (c && themeFromText(c, x)) { applyTheme(x); say("Theme applied."); } else say("There's no theme on the clipboard.");
    }

    int cols = GetContentRegionAvail().x > 860 * u ? 3 : GetContentRegionAvail().x > 520 * u ? 2 : 1;
    float cw = (GetContentRegionAvail().x - GetStyle().ItemSpacing.x * (cols - 1)) / cols;
    auto column = [&](int i, auto&& body) {
        if (i % cols) SameLine();
        clearChild();
        BeginChild(("col" + std::to_string(i)).c_str(), {cw, 0}, ImGuiChildFlags_AutoResizeY);
        PopStyleColor();
        body();
        EndChild();
    };
    auto shape = [&] {
        beginBox("Shape");
        float all4 = t.rounding == t.roundControls && t.rounding == t.roundBars && t.rounding == t.roundPictures ? t.rounding : -1;
        row("Corners", [&] { if (pills("cr", all4, {{"Square", 0.f}, {"Slight", 3.f}, {"Round", 9.f}, {"Pill", 18.f}})) t.rounding = t.roundControls = t.roundBars = t.roundPictures = all4; });
        row("Panels", [&] { full(); SliderFloat("##r1", &t.rounding, 0, 24, "%.0f"); });
        row("Buttons", [&] { full(); SliderFloat("##r2", &t.roundControls, 0, 24, "%.0f"); });
        row("Bars", [&] { full(); SliderFloat("##r3", &t.roundBars, 0, 24, "%.0f"); });
        row("Pictures", [&] { full(); SliderFloat("##r4", &t.roundPictures, 0, 24, "%.0f"); });
        row("Outlines", [&] {
            bool a = t.border > 0, b = t.controlBorder > 0;
            if (check("Panels##b", &a)) t.border = a;
            SameLine();
            if (check("Buttons##b", &b)) t.controlBorder = b;
        });
        row("Buttons", [&] { check("3D edges", &t.raised); });
        row("Progress", [&] { pills("ps", t.progressStyle, {{"Solid", 0}, {"Blocks", 1}, {"Line", 2}}); });
        progressBar(0.62f, 12 * u, legacy() ? t.good : t.accent);
        endBox();
    };
    auto colors = [&] {
        beginBox("Colors");
        const std::pair<const char*, Color*> cs[] = {{"Accent and logo", &t.accent}, {"Text on accent", &t.onAccent}, {"Background", &t.bg}, {"Panels", &t.panel}, {"Buttons", &t.control}, {"Fields", &t.field},
            {"Outlines", &t.line}, {"Text", &t.text}, {"Quiet text", &t.muted}, {"Success", &t.good}, {"Error", &t.bad}};
        float half = GetContentRegionAvail().x / 2, x0 = GetCursorPosX();
        for (int i = 0; i < 11; i++) {
            if (i % 2) { SameLine(); SetCursorPosX(x0 + half); }
            if (ColorEdit3(cs[i].first, &cs[i].second->r, ImGuiColorEditFlags_NoInputs)) themeChanged = true;
        }
        auto lum = [](const Color& c) { auto f = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }; return 0.2126f * f(c.r) + 0.7152f * f(c.g) + 0.0722f * f(c.b); };
        auto ratio = [&](const Color& a, const Color& b) { float x = lum(a), y = lum(b); return (std::max(x, y) + 0.05f) / (std::min(x, y) + 0.05f); };
        if (ratio(t.text, t.panel) < 4.5f) colored("Text is hard to read on these panels.", t.text);
        endBox();
        beginBox("Background picture");
        if (btn("Choose")) later.push_back([this] { auto f = pickFiles(true); if (!f.empty()) s.theme.bgImage = f[0]; });
        if (!t.bgImage.empty()) {
            SameLine();
            if (btn("Remove")) t.bgImage.clear();
            row("Fade", [&] { full(); SliderFloat("##dim", &t.bgDim, 0, 1, "%.2f"); });
        }
        endBox();
    };
    auto layout = [&] {
        beginBox("Text and layout");
        std::string cur = "System default";
        for (auto& [n, p] : fonts) if (p == t.font) cur = n;
        row("Font", [&] {
            full();
            if (BeginCombo("##font", cur.c_str(), ImGuiComboFlags_HeightLarge)) {
                full();
                if (IsWindowAppearing()) { fontFilter.clear(); SetKeyboardFocusHere(); }
                InputTextWithHint("##ff", "Search fonts", &fontFilter);
                if (Selectable("System default", t.font.empty())) t.font.clear();
                for (auto& [n, p] : fonts) {
                    if (!fontFilter.empty() && lower(n).find(lower(fontFilter)) == std::string::npos) continue;
                    PushID(p.c_str());
                    if (Selectable(n.c_str(), p == t.font)) t.font = p;
                    PopID();
                }
                EndCombo();
            }
        });
        // Sizes move everything under the mouse, so they apply on release.
        static float size = 0, space = 0;
        row("Size", [&] { full(); if (!size) size = t.fontSize; SliderFloat("##fs", &size, 12, 26, "%.0f"); if (IsItemDeactivatedAfterEdit()) t.fontSize = std::round(size); else if (!IsItemActive()) size = t.fontSize; });
        row("Density", [&] { pills("de", t.spacing, {{"Tight", 0.7f}, {"Compact", 1.f}, {"Roomy", 1.45f}}); });
        row("Spacing", [&] { full(); if (!space) space = t.spacing; SliderFloat("##sp", &space, 0.6f, 1.8f, "%.2f"); if (IsItemDeactivatedAfterEdit()) t.spacing = space; else if (!IsItemActive()) space = t.spacing; });
        row("Scrollbar", [&] { full(); SliderFloat("##sb", &t.scrollbar, 6, 22, "%.0f"); });
        row("Opacity", [&] { full(); if (SliderFloat("##op", &t.opacity, 0.4f, 1, "%.2f")) themeChanged = true; });
        row("App name", [&] { full(); InputText("##app", &s.appTitle); });
        if (!legacy()) row("Menu", [&] { pills("mp", s.menuPosition, {{"Top", 2}, {"Left", 0}, {"Right", 1}}); });
        row("Output", [&] { pills("fp", s.formatOnLeft, {{"Right side", false}, {"Left side", true}}); });
        check("Pictures in the list", &s.showThumbs);
        check("Shorter download rows", &s.compactQueue);
        check("Logo spins while working", &s.spinLogo);
        endBox();
    };
    column(0, shape);
    column(1, colors);
    column(2, layout);
    EndChild();
}

// ================================================================= settings

void Ui::settingsPage() {
    clearChild();
    BeginChild("setscroll");
    PopStyleColor();
    bool two = GetContentRegionAvail().x > 560 * u;
    float cw = two ? (GetContentRegionAvail().x - GetStyle().ItemSpacing.x) / 2 : 0;
    clearChild();
    BeginChild("s1", {cw, 0}, ImGuiChildFlags_AutoResizeY);
    PopStyleColor();
    beginBox("Where files go");
    auto folder = [&](const char* name, std::string& path) {
        PushID(name);
        row(name, [&] {
            SetNextItemWidth(-(btnW("Browse") + GetStyle().ItemSpacing.x));
            InputText("##p", &path);
            SameLine();
            if (btn("Browse")) later.push_back([&path] { auto p = pickFolder(path); if (!p.empty()) path = p; });
        });
        PopID();
    };
    folder("Sound", s.audioDir);
    folder("Video", s.videoDir);
    row("Same name", [&] { pills("ex", s.ifExists, {{"Keep both", 0}, {"Replace", 1}, {"Skip", 2}}); });
    endBox();
    beginBox("Downloading");
    row("At once", [&] { full(); SliderInt("##pj", &s.parallelJobs, 1, 8, "%d downloads"); });
    row("Each uses", [&] { full(); SliderInt("##fr", &s.fragments, 1, 16, "%d connections"); });
    row("Limit", [&] { full(); InputTextWithHint("##sl", "none, or 5M for 5 MB/s", &s.speedLimit); });
    row("Proxy", [&] { full(); InputTextWithHint("##px", "none", &s.proxy); });
    endBox();
    EndChild();
    if (two) SameLine();
    clearChild();
    BeginChild("s2", {0, 0}, ImGuiChildFlags_AutoResizeY);
    PopStyleColor();
    beginBox("Behavior");
    check("Start as soon as something is queued", &s.startNow);
    check("Queue links and files without checking first", &s.skipLookup);
    check("Add links when I copy them", &s.watchClipboard);
    check("Play a sound when everything is done", &s.soundWhenDone);
    check("Clean up music titles", &s.cleanTitles);
    SetItemTooltip("Drops things like (Official Video) and splits \"Artist - Song\" into artist and title");
    check("Find album, track number and genre for music", &s.findTags);
    SetItemTooltip("Looks each song up on MusicBrainz by artist, title and length.\nIf nothing fits exactly, the site's own tags stay.");
    dropArtistCheck(s);
    check("Tell me about tracks I already have", &s.warnOwned);
    endBox();
    beginBox("Updates");
    row("Spool", [&] { AlignTextToFramePadding(); TextUnformatted(("Version " + std::string(kAppVersion)).c_str()); });
    if (e.canUpdateApp()) {
        check("Update Spool automatically", &s.updateApp);
        bool working = e.appUpdate == Engine::UpChecking || e.appUpdate == Engine::UpDownloading;
        if (updateReady()) {
            BeginDisabled(e.busy());
            if (mainButton("Restart to update")) restart = true;
            EndDisabled();
            muted(("Version " + e.appUpdateVersion + " is installed and starts the next time Spool opens.").c_str());
        } else {
            BeginDisabled(working);
            if (btn("Check now")) e.checkAppUpdate();
            EndDisabled();
            SameLine();
            AlignTextToFramePadding();
            if (working) muted(e.appUpdate == Engine::UpChecking ? "Checking" : ("Downloading version " + e.appUpdateVersion).c_str());
            else if (e.appUpdate == Engine::UpFailed) colored(e.appUpdateError.c_str(), T->bad);
            else muted(e.appUpdateChecked ? "You have the newest version." : "");
        }
    } else muted("This copy wasn't built by your GitHub repo, so it can't update itself. Get Spool.exe from the repo's Releases page once.");
    check("Update the downloader automatically", &s.updateTools);
    endBox();
    beginBox("Helper programs");
    auto tool = [&](const char* n, bool ok, const std::string& extra) { row(n, [&] { AlignTextToFramePadding(); colored(ok ? ("Installed " + extra).c_str() : "Missing", ok ? T->good : T->bad); }); };
    tool("yt-dlp", !e.tools.ytdlp.empty(), e.toolVersion);
    tool("FFmpeg", !e.tools.ffmpeg.empty() && !e.tools.ffprobe.empty(), "");
    tool("Deno", !e.tools.deno.empty(), "");
    if (e.installing) { TextUnformatted(("Getting " + e.installStep).c_str()); progressBar(e.installProgress, 12 * u, legacy() ? T->good : T->accent); }
    else {
        if (!e.installError.empty()) colored(e.installError.c_str(), T->bad);
        if (mainButton("Update downloader")) e.installTools(true);
        sameLineFor("Reinstall all");
        if (btn("Reinstall all")) e.installTools(false);
        muted("If YouTube downloads start failing, update the downloader first.");
    }
    endBox();
    EndChild();
    muted("Save things you made, have permission for, or that are free to share. YouTube's and SoundCloud's terms don't allow downloading everything.");
    EndChild();
}
