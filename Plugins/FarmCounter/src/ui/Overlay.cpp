#include "Overlay.h"
#include "Theme.h"
#include "Formatting.h"
#include "Text.h"
#include "../LootRows.h"
#include "../ZoneClassify.h"
#include "../../../../POEFixer/plugin_sdk/PluginInfoWindow.h"

#include <imgui.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

using FcText::I18n::Tr;
using FcText::I18n::TrF;

// As in ResourceReaders.cpp.
constexpr int32_t kHivebloodCap = 100000;

// A chaos amount in the overlay currency (0=exalted, 1=divine, 2=chaos), "--" while its rate is not known.
std::string Amount(float chaos, int overlayCurrency, const PriceProvider::Rates& rates, bool showPlus = false) {
    const float rate = overlayCurrency == 1 ? rates.divine : overlayCurrency == 2 ? 1.f : rates.exalted;
    return rate > 0.f ? FcText::Num(showPlus ? "%+.2f" : "%.2f", chaos / rate) : std::string("--");
}

std::string FormatThousands(int32_t n) {
    std::string s = std::to_string(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, ",");
    return s;
}

// Width of an icon scaled to a single text line, or 0 if the texture is invalid.
inline float IconWidthForLine(const IconTex& tex, float lineH) {
    return (tex.valid && tex.h > 0) ? lineH * (float)tex.w / (float)tex.h : 0.f;
}

// Drawn, not written: a font can lack the glyphs.
void DrawTriangle(ImDrawList* dl, ImVec2 c, float r, bool up, ImU32 col) {
    if (up) dl->AddTriangleFilled(ImVec2(c.x, c.y - r), ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y + r), col);
    else    dl->AddTriangleFilled(ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y - r), col);
}

float ExperienceRateColumnWidth() {
    // The width of the widest rate, so the map's XP beside it does not move with the value. Count() writes
    // at most three digits and K/M/B/T; its scientific form cannot come up, because XpTracker divides a
    // uint32 gain by a full second or more. The loss sign of a death counts, too.
    float digits = 0.f;
    for (char digit = '0'; digit <= '9'; ++digit) {
        const char text[] = {digit, digit, digit, '\0'};
        digits = (std::max)(digits, ImGui::CalcTextSize(text).x);
    }
    float unit = 0.f;
    for (const char* text : {"K", "M", "B", "T"})
        unit = (std::max)(unit, ImGui::CalcTextSize(text).x);
    const std::string rateText = FcText::I18n::TrF("overlay_xp_rate", { { "rate", "-." } });   // "-. XP/h"
    return std::ceil(digits + unit + ImGui::CalcTextSize(rateText.c_str()).x) + 1.f;
}

void DrawExperienceLine(const XpTracker& xp, const MapXpTracker& mapXp) {
    namespace I18n = FcText::I18n;
    ImGui::TextColored(FcTheme::kGold, "%s", I18n::TrF("overlay_level",
        { { "level", xp.HasSample() ? std::to_string(xp.Level()) : std::string("--") } }).c_str());
    ImGui::SameLine(0.f, 8.f);
    const ImVec2 ratePosition = ImGui::GetCursorScreenPos();
    ImGui::TextColored(xp.XpPerHour() < 0.0 ? FcTheme::kLoss : FcTheme::kXp, "%s", I18n::TrF("overlay_xp_rate",
        { { "rate", xp.HasSample() ? FcFormat::Count(xp.XpPerHour()) : std::string("--") } }).c_str());
    ImGui::SameLine(0.f, 8.f);
    ImGui::SetCursorScreenPos(ImVec2(ratePosition.x + ExperienceRateColumnWidth() + 8.f, ratePosition.y));
    ImGui::TextColored(mapXp.GainedXp() < 0 ? FcTheme::kLoss : FcTheme::kDim, "%s", I18n::TrF("overlay_map_xp",
        { { "xp", mapXp.HasSample() ? FcFormat::Count(static_cast<double>(mapXp.GainedXp()), true) : std::string("--") } }).c_str());
    if (ImGui::IsItemHovered()) {
        std::string tip = std::string(I18n::Tr("overlay_xp_tip_net")) + "\n" + I18n::TrF("overlay_xp_tip_rate",
            { { "xp", FcFormat::Count(static_cast<double>(xp.GainedXp()), true) }, { "time", FcFormat::Duration(xp.ActiveSeconds()) } });
        if (!xp.IsRunning()) tip += std::string(" ") + I18n::Tr("settings_xp_paused");
        ImGui::SetTooltip("%s", tip.c_str());
    }
}

// Small colored square at the cursor, for a rarity without an icon.
void KcDrawRarityDot(ImVec4 col) {
    float sz  = ImGui::GetTextLineHeight() * 0.75f;
    float pad = (ImGui::GetTextLineHeight() - sz) * 0.5f;
    ImVec2 p  = ImGui::GetCursorScreenPos();
    p.y += pad;
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + sz, p.y + sz),
        ImGui::ColorConvertFloat4ToU32(col), 2.f);
    ImGui::Dummy(ImVec2(sz + 3.f, ImGui::GetTextLineHeight()));
}

void KcDrawRarityMark(const IconTextures* icons, int rarity, ImVec4 dotCol) {
    if (icons) {
        const AtlasIcon& ic = icons->Monster(rarity);
        if (ic.valid) {
            const float lh = ImGui::GetTextLineHeight();
            ImGui::Image(ic.tex, ImVec2(lh, lh), ic.uv0, ic.uv1);
            return;
        }
    }
    KcDrawRarityDot(dotCol);
}

// The count of each rarity that is switched on, then "(total)"; the bare total when none is drawn.
void DrawKillCountInline(const IconTextures* icons, const KillCounter& kc, const OverlaySettings& s) {
    const int  total = kc.Total();
    const bool any   = s.kcShowNormal || s.kcShowMagic || s.kcShowRare || s.kcShowUnique ||
        (s.kcShowRogue && kc.Rogue() > 0);
    if (!any) { ImGui::Text("%d", total); return; }
    if (s.kcShowNormal) {
        KcDrawRarityMark(icons, 0, ImVec4(0.85f, 0.85f, 0.85f, 1.f));
        ImGui::SameLine(0.f, 2.f); ImGui::Text("%d", kc.Normal()); ImGui::SameLine(0.f, 8.f);
    }
    if (s.kcShowMagic) {
        KcDrawRarityMark(icons, 1, ImVec4(0.33f, 0.53f, 1.f, 1.f));
        ImGui::SameLine(0.f, 2.f); ImGui::Text("%d", kc.Magic()); ImGui::SameLine(0.f, 8.f);
    }
    if (s.kcShowRare) {
        KcDrawRarityMark(icons, 2, ImVec4(1.f, 0.87f, 0.2f, 1.f));
        ImGui::SameLine(0.f, 2.f); ImGui::Text("%d", kc.Rare()); ImGui::SameLine(0.f, 8.f);
    }
    if (s.kcShowUnique) {
        KcDrawRarityMark(icons, 3, ImVec4(1.f, 0.5f, 0.1f, 1.f));
        ImGui::SameLine(0.f, 2.f); ImGui::Text("%d", kc.Unique()); ImGui::SameLine(0.f, 8.f);
    }
    if (s.kcShowRogue && kc.Rogue() > 0) {
        if (icons) {
            const AtlasIcon& ri = icons->RogueExile();
            if (ri.valid) {
                const float lh = ImGui::GetTextLineHeight();
                ImGui::Image(ri.tex, ImVec2(lh, lh), ri.uv0, ri.uv1);
            } else {
                KcDrawRarityDot(ImVec4(0.85f, 0.35f, 0.15f, 1.f));
            }
        }
        ImGui::SameLine(0.f, 2.f); ImGui::Text("%d", kc.Rogue()); ImGui::SameLine(0.f, 8.f);
    }
    ImGui::Text("(%d)", total);
}

void DrawLootNameCell(const OverlayDeps& d, const LootEntry& e, ImVec4 col, float lineH) {
    bool lost   = e.stackCount < 0;
    int  absStk = std::abs(e.stackCount);
    IconTex itex = d.icons->Item(e.iconPath);
    if (itex.valid && itex.h > 0) {
        ImGui::Image(itex.srv, ImVec2(lineH * (float)itex.w / (float)itex.h, lineH));
        ImGui::SameLine(0.f, 4.f);
    }
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    if (absStk > 1) ImGui::Text("%s %s  x%d", lost ? "-" : "+", e.name.c_str(), absStk);
    else            ImGui::Text("%s %s",      lost ? "-" : "+", e.name.c_str());
    ImGui::PopStyleColor();
}

void DrawSeparateIncursionBar(const ResourceReaders::ItState& it) {
    const float barH = 6.f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (it.ok) {
        float frac = it.max > 0 ? (float)it.cur / (float)it.max : 0.f;
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, FcTheme::kIncur);
        ImGui::ProgressBar(frac, ImVec2(-1.f, barH), "");
        ImVec2 rmin = ImGui::GetItemRectMin(), rmax = ImGui::GetItemRectMax();
        if (it.max > 0) {
            float w = rmax.x - rmin.x;
            for (int i = 1; i < it.max; ++i) {
                float x = rmin.x + w * ((float)i / (float)it.max);
                dl->AddLineV(x, rmin.y, rmax.y, IM_COL32(0, 0, 0, 100), 1.f);
            }
        }
        ImGui::PopStyleColor();
    } else {
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.3f, 0.3f, 0.3f, 1.f));
        ImGui::ProgressBar(0.f, ImVec2(-1.f, barH), "");
        ImGui::PopStyleColor();
    }
}

// The beacons' own window. Its Close (gear menu) turns "Show as separate window" off: the beacons go back
// into the counter window.
void DrawSeparateIncursionOverlay(const OverlayDeps& d) {
    const OverlaySettings& s = *d.settings;
    if (!s.itShow || !s.itSeparate) return;

    PluginSDK::InfoWindowOptions o;
    o.id = "incursion";
    o.title = nullptr;   // without a title the gear shows in the top-right corner on hover
    o.flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_AlwaysAutoResize |
              ImGuiWindowFlags_NoBackground;
    o.defaultPos = ImVec2(60.f, 20.f);   // just above the counter window's default place
    o.legacyPos = ImVec2(s.itOverlayX, s.itOverlayY);

    ImGui::SetNextWindowSize(ImVec2(230, 0), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    {
        PluginSDK::InfoWindow window(*d.overlay, o, &d.settings->itSeparate);
        if (window) DrawSeparateIncursionBar(d.resources->Incursion());
    }   // the window ends here; its style is popped only after it
    ImGui::PopStyleVar(2);
}

// The loot list: names on the left, values with their currency's icon on the right.
void DrawLootTable(const OverlayDeps& d, const std::vector<const LootEntry*>& rows, float lineH) {
    const int curIdx = d.settings->overlayCurrency;
    const IconTex& currency = d.icons->Currency(curIdx);
    const float iconW = IconWidthForLine(currency, lineH);
    const float gap   = iconW > 0.f ? 3.f : 0.f;
    // The value column is as wide as its widest value at the current font size. Measured afresh every
    // frame: a column left to fit itself would never get narrower again under the right alignment.
    struct Value { std::string text; float width = 0.f; };
    std::vector<Value> values(rows.size());
    float valueW = 0.f;
    for (size_t i = 0; i < rows.size(); ++i) {
        const LootEntry& e = *rows[i];
        if (!(e.chaosEach > 0.f) || !std::isfinite(e.chaosEach)) continue;
        values[i].text  = Amount(e.chaosEach * (float)e.stackCount, curIdx, d.rates);
        values[i].width = ImGui::CalcTextSize(values[i].text.c_str()).x + gap + iconW;
        valueW = (std::max)(valueW, values[i].width);
    }
    const float columnW = (std::max)(std::ceil(valueW), ImGui::GetFontSize() * 4.f);

    ImGuiTableFlags tfl = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoBordersInBody;
    if (!ImGui::BeginTable("##loot", 2, tfl)) return;
    ImGui::TableSetupColumn("##name",  ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("##price", ImGuiTableColumnFlags_WidthFixed, columnW);
    for (size_t i = 0; i < rows.size(); ++i) {
        const LootEntry& e = *rows[i];
        const ImVec4 col = e.stackCount < 0 ? FcTheme::kLoss : FcTheme::kGain;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        DrawLootNameCell(d, e, col, lineH);

        ImGui::TableNextColumn();
        const Value& value = values[i];
        if (value.text.empty()) continue;
        const float avail = ImGui::GetContentRegionAvail().x;
        if (avail > value.width) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - value.width);
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        ImGui::TextUnformatted(value.text.c_str());
        ImGui::PopStyleColor();
        if (iconW > 0.f) { ImGui::SameLine(0.f, gap); ImGui::Image(currency.srv, ImVec2(iconW, lineH)); }
    }
    ImGui::EndTable();
}

} // namespace

void RenderOverlay(const OverlayDeps& d) {
    if (!d.tracker || !d.icons || !d.kills || !d.resources || !d.settings || !d.overlay)
        return;

    const OverlaySettings& s = *d.settings;
    FarmTracker& tr = *d.tracker;

    const bool settingsOpen = d.settingsOpenThisFrame;
    if (d.outSettingsConsumed) *d.outSettingsConsumed = false;

    const int curIdx = s.overlayCurrency;
    // By value: a reference from ZoneNames::Display lives only until the names change.
    auto disp = [&](const std::string& raw) -> std::string {
        return d.zones ? d.zones->Display(raw) : raw;
    };

    float totalChaos = 0.f;
    for (const auto& e : tr.Loot()) totalChaos += e.chaosEach * (float)e.stackCount;

    DrawSeparateIncursionOverlay(d);

    if (!s.showWindow) return;

    // In the game the window gives way to the mouse: it is not drawn while the cursor is over its place,
    // unless the settings are open. Judged before the window begins, so by the last frame's place and mode.
    // Detached (gear -> Game overlay mode off) it stands on the desktop, where the mouse of this ImGui
    // context, in game pixels, says nothing about it.
    static ImVec4 s_overlayRect = ImVec4(0, 0, 0, 0);
    static bool s_detached = false;
    ImVec2 mouse = ImGui::GetIO().MousePos;
    bool mouseOver = (s_overlayRect.z > s_overlayRect.x) &&
                     mouse.x >= s_overlayRect.x && mouse.x <= s_overlayRect.z &&
                     mouse.y >= s_overlayRect.y && mouse.y <= s_overlayRect.w;
    if (mouseOver && !settingsOpen && !s_detached) return;

    ImGuiWindowFlags wf = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
                          ImGuiWindowFlags_AlwaysAutoResize;
    if (!settingsOpen) wf |= ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoMouseInputs;

    PluginSDK::InfoWindowOptions o;
    o.id = "main";
    o.title = nullptr;
    o.flags = wf;
    o.defaultPos = ImVec2(60.f, 60.f);
    o.legacyPos = ImVec2(s.windowPosX, s.windowPosY);

    ImGui::SetNextWindowBgAlpha(s.windowAlpha);
    ImGui::SetNextWindowSizeConstraints(ImVec2(320, 40), ImVec2(600, 2000));
    // The window ends when `window` goes out of scope (every return below).
    PluginSDK::InfoWindow window(*d.overlay, o, &d.settings->showWindow);
    if (window.Began()) s_detached = window.Detached();
    if (!window) return;

    if (!window.Detached()) {
        ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        s_overlayRect = ImVec4(wp.x, wp.y, wp.x + ws.x, wp.y + ws.y);
    } else {
        s_overlayRect = ImVec4(0, 0, 0, 0);
    }

    const bool  inHideout = ClassifyZone(tr.CurrentZone()).isHideout;
    const bool  inMap     = tr.InMap();
    const bool  baseReady = tr.BaselineReady();
    const float lineH     = ImGui::GetTextLineHeight();
    ImDrawList* dl        = ImGui::GetWindowDrawList();
    const ImVec4 white(1, 1, 1, 1);

    // Header: map, timer, profit.
    if (!inHideout) {
        bool inSub = !tr.MapZoneName().empty() && tr.CurrentZone() != tr.MapZoneName();
        std::string zoneDisp =
            inSub ? (disp(tr.MapZoneName()) + " - " + disp(tr.CurrentZone()))
                  : (tr.MapZoneName().empty() ? disp(tr.CurrentZone()) : disp(tr.MapZoneName()));
        if (zoneDisp.empty()) zoneDisp = Tr("overlay_unknown_zone");

        // The whole run, as the profit beside it and its record in Statistics (Esc menu excluded).
        const int runSec = tr.CurrentRunSec();

        const float padX = 6.f, padY = 3.f;
        ImVec2 winPos  = ImGui::GetWindowPos();
        float  winW    = ImGui::GetWindowSize().x;
        ImVec2 p0      = ImVec2(winPos.x, winPos.y);
        float  rectH   = lineH + padY * 2.f;
        ImU32 fill = ImGui::ColorConvertFloat4ToU32(
            ImVec4(FcTheme::kAccent.x, FcTheme::kAccent.y, FcTheme::kAccent.z, 0.18f));
        float winRounding = ImGui::GetStyle().WindowRounding + 3.f;
        dl->AddRectFilled(p0, ImVec2(p0.x + winW, p0.y + rectH), fill, winRounding,
                          ImDrawFlags_RoundTop);

        ImGui::SetCursorScreenPos(ImVec2(p0.x + padX, p0.y + padY));
        ImGui::TextColored(FcTheme::kAccent, "%s", FcGlyph::Map);
        ImGui::SameLine(0.f, 5.f);
        ImGui::TextColored(white, "%s", zoneDisp.c_str());

        if (inMap) {
            ImGui::SameLine(0.f, 6.f);
            ImGui::TextColored(FcTheme::kDim, "(%s)", FcFormat::Duration(runSec, true).c_str());
            if (!baseReady) {
                ImGui::SameLine(0.f, 8.f);
                ImGui::TextColored(FcTheme::kAccent, "%s", Tr("overlay_scanning"));
            } else {
                ImGui::SameLine(0.f, 8.f);
                bool gain = totalChaos >= 0.f;
                ImVec4 pc = gain ? FcTheme::kGain : FcTheme::kLoss;
                ImVec2 tcur = ImGui::GetCursorScreenPos();
                float triR = lineH * 0.30f;
                DrawTriangle(dl, ImVec2(tcur.x + triR, tcur.y + lineH * 0.5f), triR, gain,
                             ImGui::ColorConvertFloat4ToU32(pc));
                ImGui::Dummy(ImVec2(triR * 2.f + 2.f, lineH));
                ImGui::SameLine(0.f, 3.f);
                ImGui::TextColored(pc, "%s", Amount(totalChaos, curIdx, d.rates, true).c_str());
                const IconTex& ci = d.icons->Currency(curIdx);
                float iw = IconWidthForLine(ci, lineH);
                if (iw > 0.f) { ImGui::SameLine(0.f, 3.f); ImGui::Image(ci.srv, ImVec2(iw, lineH)); }
            }
        }
        ImVec2 contentStart = ImGui::GetWindowPos();
        float  wp           = ImGui::GetStyle().WindowPadding.x;
        ImGui::SetCursorScreenPos(ImVec2(contentStart.x + wp, p0.y + rectH + 6.f));
    }

    // Session time, profit per hour, maps of the session, all recorded runs of this map; the kills below.
    {
        const int sess = tr.SessionActiveSec();
        const double pph = sess > 0 ? d.session.value / (sess / 3600.0) : 0.0;

        ImGui::TextColored(FcTheme::kDim, "%s", FcGlyph::Session);
        ImGui::SameLine(0.f, 4.f);
        ImGui::TextUnformatted(FcFormat::Duration(sess).c_str());

        if (s.showProfitPerHour) {
            ImGui::SameLine(0.f, 8.f); ImGui::TextDisabled("|"); ImGui::SameLine(0.f, 8.f);
            bool gain = pph >= 0.0;
            ImVec4 pc = gain ? FcTheme::kGain : FcTheme::kLoss;
            ImGui::TextColored(pc, "%s", FcGlyph::Profit);
            ImGui::SameLine(0.f, 4.f);
            ImGui::TextColored(pc, "%s", d.session.rated ? FcText::Num("%.1f", pph).c_str() : "--");
            const IconTex& ci = d.icons->Currency(curIdx);
            float iw = IconWidthForLine(ci, lineH);
            if (iw > 0.f) { ImGui::SameLine(0.f, 2.f); ImGui::Image(ci.srv, ImVec2(iw, lineH)); }
            ImGui::SameLine(0.f, 2.f); ImGui::TextColored(pc, "%s", Tr("overlay_per_hour"));
        }

        ImGui::SameLine(0.f, 8.f); ImGui::TextDisabled("|"); ImGui::SameLine(0.f, 8.f);
        ImGui::TextColored(FcTheme::kDim, "%s", FcGlyph::Map);
        ImGui::SameLine(0.f, 4.f);
        ImGui::Text("%zu", d.session.runs);
        if (inMap && d.currentMapCategory && !d.currentMapCategory->empty()) {
            ImGui::SameLine(0.f, 8.f); ImGui::TextDisabled("|"); ImGui::SameLine(0.f, 8.f);
            ImGui::BeginGroup();
            ImGui::TextColored(FcTheme::kDim, "%s", FcGlyph::Visits);
            ImGui::SameLine(0.f, 4.f);
            ImGui::Text("%zu", d.currentMapLifetimeRuns);
            ImGui::EndGroup();
            if (ImGui::IsItemHovered()) {
                const auto& name = d.zones ? d.zones->CategoryDisplay(*d.currentMapCategory) : *d.currentMapCategory;
                ImGui::SetTooltip("%s", TrF("overlay_visits_tip", { { "map", name } }).c_str());
            }
        }

        if (s.kcShow) {
            ImGui::Separator();
            ImGui::TextColored(FcTheme::kDim, "%s", FcGlyph::Kills);
            ImGui::SameLine(0.f, 4.f);
            DrawKillCountInline(d.icons, *d.kills, s);
        }
    }

    if (!tr.SessionRunning())
        ImGui::TextColored(FcTheme::kLoss, "%s", Tr("overlay_paused"));

    if (s.showXpPerHour) {
        ImGui::Spacing();
        DrawExperienceLine(tr.Experience(), tr.MapExperience());
    }

    // Gold, beacons, Hiveblood. A gold or Hiveblood total that was not read this time is drawn dimmed.
    bool barsDrawn = false;
    {
        ResourceReaders::HbState hb = d.resources->Hiveblood();
        ResourceReaders::ItState it = d.resources->Incursion();
        ResourceReaders::GdState gd = d.resources->Gold();
        const bool showIt = s.itShow && !s.itSeparate;
        const bool showHb = s.hbShow;
        const bool itOk = showIt && it.ok;
        const bool hbOk = showHb && hb.ok;
        const bool gdOk = s.goldShow && gd.ok;

        if (itOk || hbOk || gdOk) {
            ImGui::Separator();
            barsDrawn = true;
            const float barH = lineH * 0.55f;

            if (gdOk) {
                const ImVec4 col = ImVec4(FcTheme::kGold.x, FcTheme::kGold.y,
                                          FcTheme::kGold.z, gd.cached ? 0.65f : 1.f);
                ImGui::TextColored(col, "%s", FcGlyph::Gold);
                ImGui::SameLine(0.f, 4.f);
                std::string lbl = FormatThousands(gd.total);
                const int gain = tr.CurrentGoldGain();
                if (inMap && gain > 0) lbl += " (+" + FormatThousands(gain) + ")";
                ImGui::TextColored(col, "%s", lbl.c_str());
            }

            if (itOk) {
                int gain = (inMap && tr.ItHasBaseline() && it.cur > tr.ItBaseline())
                    ? (it.cur - tr.ItBaseline()) : 0;
                ImGui::TextColored(FcTheme::kIncur, "%s", FcGlyph::Item);
                ImGui::SameLine(0.f, 4.f);
                std::string lbl = std::to_string(it.cur) + " / " + std::to_string(it.max);
                if (gain > 0) lbl += " (+" + std::to_string(gain) + ")";
                ImGui::TextColored(FcTheme::kIncur, "%s", lbl.c_str());
                ImGui::SameLine(0.f, 6.f);
                float frac = it.max > 0 ? (float)it.cur / (float)it.max : 0.f;
                float w = ImGui::GetContentRegionAvail().x;
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (lineH - barH) * 0.5f);
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, FcTheme::kIncur);
                ImGui::ProgressBar(frac, ImVec2(w, barH), "");
                ImVec2 rmin = ImGui::GetItemRectMin(), rmax = ImGui::GetItemRectMax();
                if (it.max > 0) {
                    float bw = rmax.x - rmin.x;
                    for (int i = 1; i < it.max; ++i) {
                        float x = rmin.x + bw * ((float)i / (float)it.max);
                        dl->AddLineV(x, rmin.y, rmax.y, IM_COL32(0, 0, 0, 100), 1.f);
                    }
                }
                ImGui::PopStyleColor();
            }

            if (hbOk) {
                int gain = (inMap && tr.HbHasBaseline() && hb.total > tr.HbBaseline())
                    ? (hb.total - tr.HbBaseline()) : 0;
                const bool warn    = s.hbWarnNearCap && hb.total >= s.hbWarnThreshold;
                const bool flashOn = warn && std::fmod(ImGui::GetTime(), 1.0) < 0.5;
                ImVec4 col = warn
                    ? ImVec4(1.f, 0.45f, 0.30f, flashOn ? 1.f : 0.4f)
                    : ImVec4(FcTheme::kHive.x, FcTheme::kHive.y, FcTheme::kHive.z, hb.cached ? 0.65f : 1.f);
                ImGui::TextColored(col, "%s", FcGlyph::Item);
                ImGui::SameLine(0.f, 4.f);
                std::string lbl = FormatThousands(hb.total);
                if (inMap && gain > 0 && s.hbShowMapGains) lbl += " (+" + FormatThousands(gain) + ")";
                ImGui::TextColored(col, "%s", lbl.c_str());
                ImGui::SameLine(0.f, 6.f);
                float frac = (float)hb.total / (float)kHivebloodCap;
                float w = ImGui::GetContentRegionAvail().x;
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (lineH - barH) * 0.5f);
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, col);
                ImGui::ProgressBar(frac, ImVec2(w, barH), "");
                ImVec2 rmin = ImGui::GetItemRectMin(), rmax = ImGui::GetItemRectMax();
                float bw = rmax.x - rmin.x;
                for (int i = 1; i < 10; ++i) {
                    float x = rmin.x + bw * (i / 10.f);
                    dl->AddLineV(x, rmin.y, rmax.y, IM_COL32(0, 0, 0, 100), 1.f);
                }
                ImGui::PopStyleColor();
            }
        }
    }

    if (inHideout) return;

    if (inMap && baseReady && s.showItems) {
        const auto visible = SelectLootRows(tr.Loot(), s.showUnpriced, s.visibleItemRows);

        ImGui::Separator();

        if (visible.rows.empty()) {
            ImGui::TextDisabled("%s", Tr("overlay_no_changes"));
        } else {
            DrawLootTable(d, visible.rows, lineH);
            if (visible.hidden > 0)
                ImGui::TextDisabled("%s", TrF("overlay_more_items", { { "count", std::to_string(visible.hidden) } }).c_str());
        }
    }
}
