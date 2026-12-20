#pragma once
#include "imgui.h"
#include <array>

// ── Palette struct ────────────────────────────────────────────────────────
struct NyxPalette {
    ImVec4 bg;          // main window background
    ImVec4 bg2;         // secondary / panel background
    ImVec4 bg3;         // input / widget background
    ImVec4 accent;      // primary accent (buttons, active toggles, sliders)
    ImVec4 accentHov;   // accent hovered
    ImVec4 accentAct;   // accent active / pressed
    ImVec4 text;        // primary text
    ImVec4 textDim;     // secondary / disabled text
    ImVec4 border;      // window and separator border
    ImVec4 green;       // positive / enabled indicator
    ImVec4 red;         // negative / enemy / warning
    ImVec4 yellow;      // caution
    ImVec4 header;      // collapsible / tab header background
    ImVec4 headerHov;
    ImVec4 sidebar{ 0.039f, 0.039f, 0.055f, 1.f }; // nav rail (default; Nyx palette overrides)
};

// ── Eight built-in palettes ───────────────────────────────────────────────
inline NyxPalette NyxPalette_Midnight() {
    return {
        /*bg*/       {0.05f,0.05f,0.07f,1.f},
        /*bg2*/      {0.08f,0.08f,0.11f,1.f},
        /*bg3*/      {0.11f,0.11f,0.15f,1.f},
        /*accent*/   {0.33f,0.40f,0.95f,1.f},
        /*accentHov*/{0.40f,0.47f,1.00f,1.f},
        /*accentAct*/{0.26f,0.33f,0.82f,1.f},
        /*text*/     {0.93f,0.93f,0.95f,1.f},
        /*textDim*/  {0.55f,0.55f,0.60f,1.f},
        /*border*/   {0.14f,0.14f,0.19f,1.f},
        /*green*/    {0.34f,0.95f,0.53f,1.f},
        /*red*/      {0.93f,0.26f,0.27f,1.f},
        /*yellow*/   {0.98f,0.78f,0.20f,1.f},
        /*header*/   {0.09f,0.09f,0.13f,1.f},
        /*headerHov*/{0.13f,0.13f,0.19f,1.f},
    };
}
inline NyxPalette NyxPalette_Incognito() {
    return {
        {0.05f,0.05f,0.05f,1.f},
        {0.09f,0.09f,0.09f,1.f},
        {0.13f,0.13f,0.13f,1.f},
        {0.34f,0.39f,0.95f,1.f},  // Discord blue
        {0.28f,0.32f,0.76f,1.f},
        {0.21f,0.25f,0.60f,1.f},
        {0.95f,0.95f,0.95f,1.f},
        {0.61f,0.61f,0.61f,1.f},
        {0.17f,0.17f,0.17f,1.f},
        {0.34f,0.95f,0.53f,1.f},
        {0.93f,0.26f,0.27f,1.f},
        {0.98f,0.78f,0.20f,1.f},
        {0.11f,0.11f,0.11f,1.f},
        {0.15f,0.15f,0.15f,1.f},
    };
}
inline NyxPalette NyxPalette_Neon() {
    return {
        {0.03f,0.03f,0.06f,1.f},
        {0.06f,0.04f,0.10f,1.f},
        {0.09f,0.06f,0.14f,1.f},
        {0.78f,0.10f,0.95f,1.f},  // hot purple
        {0.90f,0.20f,1.00f,1.f},
        {0.62f,0.08f,0.76f,1.f},
        {0.97f,0.97f,1.00f,1.f},
        {0.60f,0.55f,0.70f,1.f},
        {0.18f,0.10f,0.26f,1.f},
        {0.10f,0.95f,0.60f,1.f},
        {0.95f,0.15f,0.40f,1.f},
        {0.98f,0.80f,0.10f,1.f},
        {0.07f,0.05f,0.11f,1.f},
        {0.11f,0.07f,0.17f,1.f},
    };
}
inline NyxPalette NyxPalette_Light() {
    return {
        {0.94f,0.94f,0.96f,1.f},
        {0.98f,0.98f,1.00f,1.f},
        {1.00f,1.00f,1.00f,1.f},
        {0.26f,0.47f,0.95f,1.f},
        {0.36f,0.57f,1.00f,1.f},
        {0.18f,0.36f,0.80f,1.f},
        {0.10f,0.10f,0.12f,1.f},
        {0.45f,0.45f,0.50f,1.f},
        {0.80f,0.80f,0.85f,1.f},
        {0.13f,0.72f,0.33f,1.f},
        {0.85f,0.15f,0.18f,1.f},
        {0.75f,0.55f,0.00f,1.f},
        {0.90f,0.90f,0.93f,1.f},
        {0.84f,0.84f,0.88f,1.f},
    };
}
inline NyxPalette NyxPalette_Vape() {
    return {
        {0.07f,0.07f,0.10f,1.f},
        {0.11f,0.11f,0.15f,1.f},
        {0.14f,0.14f,0.19f,1.f},
        {0.00f,0.72f,0.84f,1.f},  // vape teal
        {0.10f,0.82f,0.94f,1.f},
        {0.00f,0.58f,0.70f,1.f},
        {0.90f,0.95f,0.98f,1.f},
        {0.50f,0.57f,0.63f,1.f},
        {0.15f,0.19f,0.24f,1.f},
        {0.20f,0.95f,0.55f,1.f},
        {0.95f,0.22f,0.28f,1.f},
        {0.98f,0.78f,0.20f,1.f},
        {0.10f,0.10f,0.14f,1.f},
        {0.14f,0.14f,0.20f,1.f},
    };
}
inline NyxPalette NyxPalette_Nyx() {
    return {
        {0.06f,0.05f,0.09f,1.f},
        {0.09f,0.07f,0.14f,1.f},
        {0.12f,0.10f,0.18f,1.f},
        {0.55f,0.30f,0.95f,1.f},  // nyx purple
        {0.65f,0.40f,1.00f,1.f},
        {0.44f,0.22f,0.80f,1.f},
        {0.95f,0.93f,0.98f,1.f},
        {0.56f,0.52f,0.65f,1.f},
        {0.16f,0.12f,0.24f,1.f},
        {0.34f,0.95f,0.53f,1.f},
        {0.93f,0.26f,0.27f,1.f},
        {0.98f,0.78f,0.20f,1.f},
        {0.08f,0.06f,0.12f,1.f},
        {0.12f,0.09f,0.18f,1.f},
    };
}
inline NyxPalette NyxPalette_Cherry() {
    return {
        {0.07f,0.04f,0.05f,1.f},
        {0.11f,0.06f,0.08f,1.f},
        {0.15f,0.09f,0.11f,1.f},
        {0.90f,0.20f,0.38f,1.f},  // cherry red
        {1.00f,0.30f,0.48f,1.f},
        {0.76f,0.14f,0.30f,1.f},
        {0.97f,0.92f,0.93f,1.f},
        {0.62f,0.52f,0.55f,1.f},
        {0.22f,0.11f,0.14f,1.f},
        {0.34f,0.95f,0.53f,1.f},
        {0.95f,0.55f,0.20f,1.f},
        {0.98f,0.78f,0.20f,1.f},
        {0.09f,0.05f,0.07f,1.f},
        {0.14f,0.08f,0.11f,1.f},
    };
}
inline NyxPalette NyxPalette_Ocean() {
    return {
        {0.04f,0.07f,0.10f,1.f},
        {0.06f,0.11f,0.16f,1.f},
        {0.08f,0.15f,0.22f,1.f},
        {0.10f,0.60f,0.90f,1.f},  // ocean blue
        {0.20f,0.72f,1.00f,1.f},
        {0.08f,0.48f,0.76f,1.f},
        {0.90f,0.96f,1.00f,1.f},
        {0.50f,0.62f,0.72f,1.f},
        {0.10f,0.19f,0.27f,1.f},
        {0.20f,0.95f,0.68f,1.f},
        {0.95f,0.30f,0.30f,1.f},
        {0.98f,0.80f,0.20f,1.f},
        {0.05f,0.09f,0.13f,1.f},
        {0.08f,0.14f,0.20f,1.f},
    };
}
// nyx vapev4 - faithful port of guis/new.lua's palette:
//   Main=(26,25,26) bg, panels Dark(Main,0.02), controls Light(Main,0.05),
//   Text=(200,200,200), dim ~Dark(Text,0.16), toggle-on green (0,0.7,0),
//   bind chip white@8%, arrows (140,140,140), dividers white@7%
inline NyxPalette NyxPalette_Vape4() {
    return {
        /*bg*/       {0.102f,0.098f,0.102f,1.f}, // (26,25,26)
        /*bg2*/      {0.082f,0.078f,0.082f,1.f}, // Dark(Main,0.02)
        /*bg3*/      {0.149f,0.145f,0.149f,1.f}, // Light(Main,0.05)
        /*accent*/   {0.000f,0.700f,0.000f,1.f}, // vape green
        /*accentHov*/{0.080f,0.780f,0.080f,1.f},
        /*accentAct*/{0.000f,0.580f,0.000f,1.f},
        /*text*/     {0.784f,0.784f,0.784f,1.f}, // (200,200,200)
        /*textDim*/  {0.549f,0.549f,0.549f,1.f}, // (140,140,140)
        /*border*/   {0.180f,0.180f,0.180f,1.f},
        /*green*/    {0.000f,0.700f,0.000f,1.f},
        /*red*/      {0.980f,0.196f,0.220f,1.f}, // alert (250,50,56)
        /*yellow*/   {0.925f,0.506f,0.169f,1.f}, // warning (236,129,43)
        /*header*/   {0.149f,0.145f,0.149f,1.f},
        /*headerHov*/{0.188f,0.184f,0.188f,1.f}, // Light(Main,0.0875)
        /*sidebar*/  {0.082f,0.078f,0.082f,1.f},
    };
}

// minexe 'Matcha' - cream base, matcha green accent
inline NyxPalette NyxPalette_Matcha() {
    return {
        /*bg*/       {0.92f,0.94f,0.88f,1.f},  // cream
        /*bg2*/      {0.86f,0.89f,0.80f,1.f},
        /*bg3*/      {0.80f,0.84f,0.73f,1.f},
        /*accent*/   {0.45f,0.63f,0.33f,1.f},  // matcha green
        /*accentHov*/{0.52f,0.71f,0.40f,1.f},
        /*accentAct*/{0.36f,0.53f,0.26f,1.f},
        /*text*/     {0.16f,0.20f,0.14f,1.f},
        /*textDim*/  {0.42f,0.47f,0.38f,1.f},
        /*border*/   {0.70f,0.74f,0.62f,1.f},
        /*green*/    {0.30f,0.65f,0.30f,1.f},
        /*red*/      {0.85f,0.30f,0.25f,1.f},
        /*yellow*/   {0.80f,0.62f,0.10f,1.f},
        /*header*/   {0.82f,0.86f,0.75f,1.f},
        /*headerHov*/{0.76f,0.81f,0.68f,1.f},
    };
}

// matcha v2 external - near-black glass, leaf green accent
inline NyxPalette NyxPalette_MatchaUI() {
    return {
        /*bg*/       {0.045f,0.045f,0.055f,1.f},
        /*bg2*/      {0.075f,0.075f,0.090f,1.f},
        /*bg3*/      {0.105f,0.105f,0.125f,1.f},
        /*accent*/   {0.34f,0.80f,0.42f,1.f},  // matcha leaf green
        /*accentHov*/{0.42f,0.88f,0.50f,1.f},
        /*accentAct*/{0.27f,0.68f,0.34f,1.f},
        /*text*/     {0.93f,0.93f,0.95f,1.f},
        /*textDim*/  {0.52f,0.52f,0.58f,1.f},
        /*border*/   {0.15f,0.15f,0.19f,1.f},
        /*green*/    {0.34f,0.95f,0.53f,1.f},
        /*red*/      {0.93f,0.30f,0.32f,1.f},
        /*yellow*/   {0.98f,0.78f,0.20f,1.f},
        /*header*/   {0.09f,0.09f,0.12f,1.f},
        /*headerHov*/{0.13f,0.13f,0.17f,1.f},
    };
}

inline NyxPalette GetPalette(int theme) {
    switch (theme) {
        case 0: return NyxPalette_Midnight();
        case 1: return NyxPalette_Incognito();
        case 2: return NyxPalette_Neon();
        case 3: return NyxPalette_Light();
        case 4: return NyxPalette_Vape();
        default:
        case 5: return NyxPalette_Nyx();
        case 6: return NyxPalette_Cherry();
        case 7: return NyxPalette_Ocean();
        case 8: return NyxPalette_Matcha();
        case 9: return NyxPalette_MatchaUI();
        case 10: return NyxPalette_Vape4();
    }
}

// Call once after ImGui::CreateContext() and again when uiTheme changes.
// p.bg alpha is overridden by g_cfg.uiOpacity at menu draw time.
// Derive hover/active shades from an accent in HSV space (V shift), which
// keeps saturation instead of greying out like per-channel +/- does.
inline void DeriveAccent(const ImVec4& base, ImVec4& hov, ImVec4& act) {
    float h, s, v;
    ImGui::ColorConvertRGBtoHSV(base.x, base.y, base.z, h, s, v);
    float hr, hg, hb;
    ImGui::ColorConvertHSVtoRGB(h, s * 0.92f, v + (1.f - v) * 0.18f, hr, hg, hb);
    hov = { hr, hg, hb, 1.f };
    ImGui::ColorConvertHSVtoRGB(h, s, v * 0.8f, hr, hg, hb);
    act = { hr, hg, hb, 1.f };
}

inline void ApplyNyxTheme(const NyxPalette& p) {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding    = 6.f;
    s.ChildRounding     = 5.f;
    s.FrameRounding     = 4.f;
    s.GrabRounding      = 4.f;
    s.TabRounding       = 4.f;
    s.ScrollbarRounding = 4.f;
    s.PopupRounding     = 5.f;
    s.WindowBorderSize  = 1.f;
    s.FrameBorderSize   = 0.f;
    s.ItemSpacing       = {8.f, 6.f};
    s.ItemInnerSpacing  = {6.f, 4.f};
    s.FramePadding      = {9.f, 4.f};
    s.WindowPadding     = {0.f, 0.f}; // menu draws its own padding (sidebar + content child)
    s.IndentSpacing     = 14.f;
    s.ScrollbarSize     = 5.f;  // vape uses ~2px scrollbars
    s.GrabMinSize       = 12.f;
    s.TabBarBorderSize  = 1.f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg]             = p.bg;
    c[ImGuiCol_ChildBg]              = p.bg2;
    c[ImGuiCol_PopupBg]              = p.bg2;
    c[ImGuiCol_Border]               = p.border;
    c[ImGuiCol_BorderShadow]         = {0,0,0,0};
    c[ImGuiCol_FrameBg]              = p.bg3;
    c[ImGuiCol_FrameBgHovered]       = p.headerHov;
    c[ImGuiCol_FrameBgActive]        = p.header;
    c[ImGuiCol_TitleBg]              = p.bg;
    c[ImGuiCol_TitleBgActive]        = p.bg2;
    c[ImGuiCol_TitleBgCollapsed]     = p.bg;
    c[ImGuiCol_MenuBarBg]            = p.bg2;
    c[ImGuiCol_ScrollbarBg]          = p.bg;
    c[ImGuiCol_ScrollbarGrab]        = p.border;
    c[ImGuiCol_ScrollbarGrabHovered] = p.textDim;
    c[ImGuiCol_ScrollbarGrabActive]  = p.accent;
    c[ImGuiCol_CheckMark]            = p.accent;
    c[ImGuiCol_SliderGrab]           = p.accent;
    c[ImGuiCol_SliderGrabActive]     = p.accentAct;
    c[ImGuiCol_Button]               = p.bg3;
    c[ImGuiCol_ButtonHovered]        = p.headerHov; // a step up, not a full accent flood
    c[ImGuiCol_ButtonActive]         = { p.accent.x, p.accent.y, p.accent.z, 0.85f };
    c[ImGuiCol_Header]               = p.header;
    c[ImGuiCol_HeaderHovered]        = p.headerHov;
    c[ImGuiCol_HeaderActive]         = p.accent;
    c[ImGuiCol_Separator]            = p.border;
    c[ImGuiCol_SeparatorHovered]     = p.accentHov;
    c[ImGuiCol_SeparatorActive]      = p.accent;
    c[ImGuiCol_ResizeGrip]           = p.border;
    c[ImGuiCol_ResizeGripHovered]    = p.accentHov;
    c[ImGuiCol_ResizeGripActive]     = p.accent;
    c[ImGuiCol_Tab]                  = p.bg2;
    c[ImGuiCol_TabHovered]           = p.headerHov;
    c[ImGuiCol_TabActive]            = p.bg3;
    c[ImGuiCol_TabUnfocused]         = p.bg2;
    c[ImGuiCol_TabUnfocusedActive]   = p.bg3;
    c[ImGuiCol_Text]                 = p.text;
    c[ImGuiCol_TextDisabled]         = p.textDim;
    c[ImGuiCol_PlotLines]            = p.accent;
    c[ImGuiCol_PlotLinesHovered]     = p.accentHov;
    c[ImGuiCol_PlotHistogram]        = p.accent;
    c[ImGuiCol_PlotHistogramHovered] = p.accentHov;
    c[ImGuiCol_TableHeaderBg]        = p.header;
    c[ImGuiCol_TableBorderStrong]    = p.border;
    c[ImGuiCol_TableBorderLight]     = p.border;
    c[ImGuiCol_TextSelectedBg]       = {p.accent.x,p.accent.y,p.accent.z,0.35f};
    c[ImGuiCol_NavHighlight]         = p.accent;
    c[ImGuiCol_DragDropTarget]       = p.accent;
}
