#pragma once
#include "ui_widgets.h"
#include "settings.h"
#include <cmath>
#include <limits>

namespace nyx::minui
{
enum class Category { Combat, Render, Utility, World, Blatant, Inventory, Settings };

// Use this same scale for the font, controls and panel layout.
inline float FitScale(float requested)
{
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    return std::max(0.1f, std::min({requested, screen.x / 1360.f, screen.y / 750.f}));
}

namespace shell
{
constexpr const char* names[] = {
    "Combat", "Render", "Utility", "World", "Blatant", "Inventory", "Settings"
};
constexpr int index(Category c) { return static_cast<int>(c); }

struct Panel
{
    ImVec2 origin;     // logical units, survives resolution/scale changes
    float content;     // previous frame's measured body height
    bool shown = true;
    bool folded = false;
    bool moved = false;
};

struct Layout
{
    Panel dock{{11, 93}, 272};
    Panel panels[7] = {
        {{237, 88}, 306}, {{1131, 95}, 748}, {{908, 95}, 476}, {{460, 93}, 408},
        {{684, 93}, 272}, {{461, 611}, 68}, {{685, 455}, 238}
    };
    unsigned applied = std::numeric_limits<unsigned>::max();
};

inline Layout& layout()
{
    static Layout state;
    return state;
}

inline void Sync(Settings& cfg)
{
    Layout& s = layout();
    if (s.applied != cfg.minLayoutRevision)
    {
        s.dock.origin = { cfg.minPanelPos[0][0], cfg.minPanelPos[0][1] };
        for (int i = 0; i < 7; ++i)
        {
            s.panels[i].origin = { cfg.minPanelPos[i + 1][0], cfg.minPanelPos[i + 1][1] };
            s.panels[i].shown = (cfg.minPanelFlags[i + 1] & 1) != 0;
            s.panels[i].folded = (cfg.minPanelFlags[i + 1] & 2) != 0;
            s.panels[i].moved = (cfg.minPanelFlags[i + 1] & 4) != 0;
        }
        s.dock.moved = (cfg.minPanelFlags[0] & 4) != 0;
        s.applied = cfg.minLayoutRevision;
    }
    cfg.minPanelPos[0][0] = s.dock.origin.x;
    cfg.minPanelPos[0][1] = s.dock.origin.y;
    cfg.minPanelFlags[0] = static_cast<unsigned char>(s.dock.moved ? 4 : 0);
    for (int i = 0; i < 7; ++i)
    {
        cfg.minPanelPos[i + 1][0] = s.panels[i].origin.x;
        cfg.minPanelPos[i + 1][1] = s.panels[i].origin.y;
        cfg.minPanelFlags[i + 1] = static_cast<unsigned char>(
            (s.panels[i].shown ? 1 : 0) | (s.panels[i].folded ? 2 : 0) |
            (s.panels[i].moved ? 4 : 0));
    }
}

// Local paths keep the 14px symbols crisp without an icon font.
inline void icon(Category category, ImVec2 center, float s, ImU32 ink)
{
    auto* d = ImGui::GetWindowDrawList();
    auto p = [=](float x, float y) { return ImVec2(center.x + x*s, center.y + y*s); };
    auto line = [&](float x, float y, float u, float v, float w = 1.5f) {
        d->AddLine(p(x,y), p(u,v), ink, w*s);
    };
    const ImU32 cut = ImGui::GetColorU32(IM_COL32(15,17,33,255));
    switch (category)
    {
    case Category::Combat:
        d->AddTriangleFilled(p(-7,-6), p(1,-6), p(-7,2), ink);
        line(-3,3,5,-5,2);
        d->AddTriangleFilled(p(3,-5),p(7,-7),p(5,-3),ink);
        line(-6,0,0,6); line(-5,5,-7,7,2);
        d->AddLine(p(-5,-4), p(-3,-2), cut, 1.2f*s);
        break;
    case Category::Render:
        d->AddTriangleFilled(p(-7,-2),p(3,-7),p(7,-1),ink);
        line(-7,-2,-4,-5,2);
        d->AddCircleFilled(p(0,3),3.4f*s,ink);
        d->AddCircleFilled(p(2,1),1.5f*s,cut);
        break;
    case Category::Utility:
        line(-6,6,4,-4,2.2f);
        d->AddCircleFilled(p(4,-4),3*s,ink);
        d->AddCircleFilled(p(5.6f,-5.6f),2.5f*s,cut);
        line(-5,-5,5,5,1.5f); line(1,1,6,6,3);
        d->AddCircleFilled(p(-5,-5),2*s,ink);
        break;
    case Category::World:
        d->AddCircle(center,6.4f*s,ink,20,1.5f*s);
        d->AddTriangleFilled(p(-6,0),p(-1,-7),p(2,-2),ink);
        d->AddTriangleFilled(p(-5,0),p(2,-3),p(-1,2),ink);
        line(-3,0,-1,5,2); line(2,3,5,2,2);
        break;
    case Category::Blatant:
        d->AddCircleFilled(p(0,-1),5.2f*s,ink);
        d->AddRectFilled(p(-3,2),p(3,6),ink,s);
        for (float sign : {-1.f,1.f})
        {
            d->AddCircleFilled(p(2.2f*sign,0),1.5f*s,cut);
            line(5*sign,4,6.5f*sign,6);
            line(5*sign,-5,6.5f*sign,-7);
        }
        break;
    case Category::Inventory:
        d->AddRect(p(-3,-6),p(3,-2),ink,s,0,1.5f*s);
        d->AddRectFilled(p(-7,-4),p(7,6),ink,1.8f*s);
        d->AddLine(p(-7,0),p(7,0),cut,1.5f*s);
        d->AddRectFilled(p(-1,-1),p(1,2),ink);
        break;
    case Category::Settings:
        d->AddCircle(center,4.8f*s,ink,16,1.8f*s);
        for (int i = 0; i < 8; ++i)
        {
            const float x = std::cos(i * 0.78539816f), y = std::sin(i * 0.78539816f);
            line(x*5,y*5,x*7,y*7,2);
        }
        break;
    }
}

inline void chevron(ImVec2 c, float s, bool side, bool open)
{
    const float x = side ? 2*s : 4*s, y = side ? 4*s : (open ? 2*s : -2*s);
    const ImVec2 v[] = {
        {c.x-x, c.y+(side ? -y : y)}, {c.x+(side ? x : 0.f), c.y+(side ? 0.f : -y)},
        {c.x+(side ? -x : x), c.y+y}
    };
    ImGui::GetWindowDrawList()->AddPolyline(v, 3, ImGui::GetColorU32(IM_COL32(115,119,136,210)), 0, s);
}

inline void label(ImVec2 p, const char* text, float size, ImU32 color)
{
    // Match the visual size across font atlases with different ascenders.
    ImFont* font = ImGui::GetFont();
    const float measured = font->CalcTextSizeA(14.f, FLT_MAX, 0.f, "Combat").x;
    size *= std::clamp(49.f / std::max(1.f, measured), 0.85f, 1.45f);
    ImGui::GetWindowDrawList()->AddText(font, size, {p.x,p.y-size*0.5f},
                                       ImGui::GetColorU32(color), text);
}

inline void begin(const char* id, ImVec2 pos, ImVec2 size, float s, float opacity)
{
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(size);
    ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing);
    auto* dl = ImGui::GetWindowDrawList();
    const ImVec2 a = ImGui::GetWindowPos();
    const ImVec2 b{a.x+size.x,a.y+size.y};
    dl->PushClipRectFullScreen();
    for (int i=10; i>=1; --i)
    {
        const float r = i*s;
        dl->AddRectFilled({a.x-r,a.y-r+2*s}, {b.x+r,b.y+r+2*s},
            ImGui::GetColorU32(IM_COL32(0,0,10, (12-i)*2)), 5*s+r);
    }
    dl->PopClipRect();
    dl->AddRectFilled(a,b,ImGui::GetColorU32(ImVec4(0.051f,0.059f,0.122f,opacity)),5*s);
}

inline ImVec2 position(ImVec2 origin, ImVec2 size, float s)
{
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    return {std::clamp(std::round(origin.x*s), 0.f, std::max(0.f,screen.x-size.x)),
            std::clamp(std::round(origin.y*s), 0.f, std::max(0.f,screen.y-size.y))};
}

inline bool drag(Panel& panel, ImVec2 size, float s)
{
    const bool click = ImGui::InvisibleButton("##header",size);
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
    {
        const ImVec2 p = ImGui::GetMousePos(), offset = GImGui->ActiveIdClickOffset;
        panel.origin = {(p.x-offset.x)/s, (p.y-offset.y)/s};
        panel.moved = true;
    }
    return click && !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left);
}

inline void dock(float s, float opacity)
{
    Layout& state = layout();
    const ImVec2 size{std::round(190*s),std::round(276*s)};
    begin("##min_dock",position(state.dock.origin,size,s),size,s,opacity);
    const ImVec2 p = ImGui::GetWindowPos();
    const float mid = p.y+19*s;
    drag(state.dock, {size.x-28*s,34*s}, s);
    label({p.x+11*s,mid+s},"NYX",17*s,IM_COL32_WHITE);
    ImGui::SameLine();
    if (ImGui::InvisibleButton("##gear",{28*s,34*s}))
    {
        Panel& settings = state.panels[index(Category::Settings)];
        settings.shown = !settings.shown || settings.folded;
        settings.folded = false;
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
    {
        const unsigned applied = state.applied;
        state = Layout{};
        state.applied = applied;
    }
    ImGui::SetItemTooltip("Settings\nRight-click to reset the layout");
    icon(Category::Settings,{p.x+172*s,mid},s,
        ImGui::GetColorU32(ImGui::IsItemHovered() ? IM_COL32_WHITE : IM_COL32(106,110,126,255)));
    for (int i=0; i<IM_ARRAYSIZE(names); ++i)
    {
        Panel& panel = state.panels[i];
        const ImVec2 top{p.x,p.y+(34+34*i)*s};
        ImGui::SetCursorScreenPos(top);
        if (ImGui::InvisibleButton(names[i],{size.x,34*s}))
        {
            panel.shown = !panel.shown || panel.folded;
            panel.folded = false;
        }
        const bool lit = panel.shown || NyxSearchActive();
        const bool hover = ImGui::IsItemHovered();
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(top,{top.x+size.x,top.y+34*s},
            ImGui::GetColorU32(IM_COL32(255,255,255,hover ? 22 : lit ? 6 : 0)));
        const float y=top.y+17*s;
        icon(static_cast<Category>(i), {p.x+20*s,y},s,
             ImGui::GetColorU32(lit ? IM_COL32(94,132,255,255) : IM_COL32(108,113,129,255)));
        label({p.x+40*s,y},names[i],14*s, lit || hover ? IM_COL32_WHITE : IM_COL32(163,168,188,255));
        chevron({p.x+174*s,y},s,true,true);
    }
    ImGui::End();
}

inline bool search(float s, float opacity)
{
    const ImVec2 size{std::round(190*s),std::round(34*s)};
    begin("##min_search", {std::round((ImGui::GetIO().DisplaySize.x-size.x)/2),std::round(42*s)},
          size,s,opacity);
    const ImVec2 p = ImGui::GetWindowPos();
    static bool requestFocus = false;
    if (requestFocus || ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_F,ImGuiInputFlags_RouteGlobal))
    {
        ImGui::SetKeyboardFocusHere();
        requestFocus = false;
    }
    ImGui::SetNextItemWidth(size.x-33*s);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{9*s,std::max(0.f,(size.y-ImGui::GetFontSize())/2)});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,0.f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32_WHITE);
    bool changed = ImGui::InputText("##filter",g_nyxSearch,sizeof(g_nyxSearch),
                                     ImGuiInputTextFlags_EscapeClearsAll);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
    ImGui::SameLine();
    if (ImGui::InvisibleButton("##clear",{33*s,size.y}))
    {
        if (NyxSearchActive()) { g_nyxSearch[0]='\0'; changed = true; }
        requestFocus = true;
    }
    ImGui::SetItemTooltip(NyxSearchActive() ? "Clear search" : "Search  (Ctrl+F)");
    auto* d=ImGui::GetWindowDrawList();
    const auto col=ImGui::GetColorU32(ImGui::IsItemHovered() ? IM_COL32_WHITE : IM_COL32(116,120,138,255));
    const ImVec2 c{p.x+173*s,p.y+17*s};
    if (NyxSearchActive())
    {
        d->AddLine({c.x-4*s,c.y-4*s},{c.x+4*s,c.y+4*s},col,1.4f*s);
        d->AddLine({c.x-4*s,c.y+4*s},{c.x+4*s,c.y-4*s},col,1.4f*s);
    }
    else
    {
        d->AddCircle(c,5.2f*s,col,16,s);
        d->AddLine({c.x+4*s,c.y+4*s},{c.x+8*s,c.y+8*s},col,s);
    }
    ImGui::End();
    return changed;
}

inline bool visible(const Panel& p) { return p.shown || NyxSearchActive(); }
inline bool expanded(const Panel& p) { return !p.folded || NyxSearchActive(); }

// Keep the child as wide as the header. An overlaid thumb occupies the
// right margin, without shifting rows when an options group is opened.
inline void body(Panel& p, Category cat, ImVec2 size, float s, bool resetScroll, void (*draw)(Category))
{
    if (resetScroll) ImGui::SetNextWindowScroll({0,0});
    if (ImGui::BeginChild("##body",size,0,ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar))
    {
        auto* dl = ImGui::GetWindowDrawList();
        const bool scrollable = ImGui::GetScrollMaxY() > 0.f;
        ImDrawListSplitter layers;
        if (scrollable)
        {
            layers.Split(dl,2);
            layers.SetCurrentChannel(dl,1);
            const ImVec2 pos = ImGui::GetWindowPos();
            ImRect track(pos.x+size.x-6,pos.y+2,pos.x+size.x,pos.y+size.y);
            ImS64 scroll = static_cast<ImS64>(ImGui::GetScrollY());
            if (ImGui::ScrollbarEx(track, ImGui::GetID("##thumb"), ImGuiAxis_Y, &scroll,
                    static_cast<ImS64>(size.y), static_cast<ImS64>(size.y+ImGui::GetScrollMaxY())))
                ImGui::SetScrollY(static_cast<float>(scroll));
            layers.SetCurrentChannel(dl,0);
        }
        std::snprintf(g_nyxSection, sizeof(g_nyxSection), "%s", names[index(cat)]);
        draw(cat);
        ImGuiWindow* w = ImGui::GetCurrentWindow();
        p.content = std::max(0.f, w->DC.CursorMaxPos.y - w->DC.CursorStartPos.y) / s;
        if (scrollable) layers.Merge(dl);
    }
    ImGui::EndChild();
}

inline void column(Category cat, float s, float opacity, bool resetScroll, void (*draw)(Category))
{
    auto& panels = layout().panels;
    Panel& p = panels[index(cat)];
    if (!visible(p)) return;
    ImVec2 origin = p.origin;
    const float screen = ImGui::GetIO().DisplaySize.y/s;
    float cap = 601.f;
    // The two short panels follow their column until explicitly dragged.
    if (!p.moved)
    {
        if (cat == Category::World || cat == Category::Blatant)
        {
            const Panel& below = panels[index(cat == Category::World ? Category::Inventory : Category::Settings)];
            if (!below.moved && visible(below))
            {
                // Reserve only the visible lower panel, even if its content is very tall.
                const float room = std::min(601.f,screen-below.origin.y-5.f);
                const float lower = expanded(below) ? std::min(room,38.f+below.content) : 34.f;
                cap = std::min(cap,screen-origin.y-6.f-lower);
            }
        }
        if (cat == Category::Inventory || cat == Category::Settings)
        {
            const Panel& above = panels[index(cat == Category::Inventory ? Category::World : Category::Blatant)];
            if (!above.moved && visible(above) && expanded(above))
            {
                const float gap = cat == Category::Inventory ? -3.f : 1.f; // overlap lower padding only
                origin.y = std::max(origin.y,above.origin.y+std::min(601.f,38.f+above.content)+gap);
            }
        }
        cap = std::max(100.f,std::min(cap, screen-p.origin.y-5.f));
    }
    const float header = std::round(34*s);
    const float bodyH = expanded(p) ? std::max(1.f,std::round(std::min(p.content,cap-38.f)*s)) : 0.f;
    const ImVec2 size{std::round(190*s),header+bodyH+(bodyH ? std::round(4*s) : 0.f)};
    char id[48];
    std::snprintf(id,sizeof(id),"##min_%s",names[index(cat)]);
    begin(id,position(origin,size,s),size,s,opacity);
    const ImVec2 pos = ImGui::GetWindowPos();
    const float mid = pos.y+header*0.5f;
    if (drag(p,{size.x,header},s) && !NyxSearchActive()) p.folded = !p.folded;
    const ImU32 fg = ImGui::IsItemHovered() ? IM_COL32_WHITE : IM_COL32(205,210,229,255);
    icon(cat,{pos.x+19*s,mid},s,ImGui::GetColorU32(fg));
    label({pos.x+33*s,mid},names[index(cat)],13*s,fg);
    chevron({pos.x+174*s,mid},s,false,expanded(p));
    if (bodyH > 0) body(p,cat,{size.x,bodyH},s,resetScroll,draw);
    ImGui::End();
}
} // namespace shell

inline void Shell(float scale, float opacity, void (*draw)(Category))
{
    if (!draw || scale<=0 || ImGui::GetIO().DisplaySize.x<1 || ImGui::GetIO().DisplaySize.y<1) return;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{0,0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize,{1,1});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,0);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize,0);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding,0);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg,IM_COL32(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab,IM_COL32(118,121,141,170));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered,IM_COL32(169,176,204,255));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive,IM_COL32(209,214,229,255));
    const bool edited = shell::search(scale,opacity);
    shell::dock(scale,opacity);
    for (int i=0;i<IM_ARRAYSIZE(shell::names);++i)
        shell::column(static_cast<Category>(i),scale,opacity,edited,draw);
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar(6);
}
} // namespace nyx::minui
