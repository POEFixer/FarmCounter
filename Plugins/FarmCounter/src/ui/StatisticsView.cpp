#include "StatisticsView.h"
#include "Settings.h"
#include "Theme.h"
#include "Formatting.h"
#include "Text.h"
#include "../StatisticsModel.h"
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <limits>
#include <set>
#include <unordered_map>

namespace Stats = FarmStatistics;
namespace {
constexpr float kViewInset = 12.f;
constexpr float kViewTopInset = 2.f;
using FcText::I18n::Key;
using FcText::I18n::Tr;
using FcText::I18n::TrF;
using FcText::I18n::TrId;
using FcText::Num;
using FcText::Show;
// "+12.50 chaos": the amount is formatted in code, the unit is the language's. "--" for a value that has
// no rate for the currency (Stats::HasRate).
std::string Money(double value, int currency, bool rated = true) {
    if (!rated || !std::isfinite(value)) return "--";
    const std::string amount = std::fabs(value) >= 10000000.0 ? FcFormat::Count(value, true)
                                                              : Num("%+.2f", value == 0 ? 0 : value);
    if (currency == 1) return TrF("stats_money_div", { { "value", amount } });
    if (currency == 2) return TrF("stats_money_chaos", { { "value", amount } });
    return TrF("stats_money_ex", { { "value", amount } });
}
// The Period and map-type order combos (keys, looked up when drawn).
constexpr const char* kPeriodKeys[] = {Key("stats_period_all"), Key("stats_period_7_days"), Key("stats_period_30_days")};
constexpr const char* kOrderKeys[] = {Key("stats_order_name"), Key("stats_order_avg"), Key("stats_order_rate"), Key("stats_order_runs")};
ImVec4 ValueColor(double value) { return value < 0 ? FcTheme::kLoss : FcTheme::kGain; }
std::string Fold(std::string text) {
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}
void Tip(const char* text) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) return;
    ImGui::BeginTooltip(); ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.f);
    ImGui::TextUnformatted(text); ImGui::PopTextWrapPos(); ImGui::EndTooltip();
}
// A map type's name: the zone's display name, or the language's "Unknown area" for the key
// FarmStatistics gives a run without a map name (a key, never shown as it is).
std::string CategoryText(const SettingsDeps& d, const std::string& key) {
    if (key == "Unknown area") return Tr("zones_unknown_area");
    return d.zones ? d.zones->CategoryDisplay(key) : key;
}
const std::string& MapName(const SettingsDeps& d, const MapRun& run) {
    return d.zones ? d.zones->Display(run.mapName) : run.mapName;
}
std::string Date(const MapRun& run) {
    if (!run.startedText.empty()) return run.startedText;
    if (run.startedAt > 0) {
        const auto timestamp = static_cast<time_t>(run.startedAt); std::tm local{};
        if (localtime_s(&local, &timestamp) == 0) {
            char text[32]; std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &local); return text;
        }
    }
    return run.dbId > 0 ? Tr("stats_unknown_date") : Tr("stats_not_saved_yet");
}
std::string EndDate(const MapRun& run) {
    if (run.startedAt > 0) {
        const auto timestamp = static_cast<time_t>(run.startedAt + (std::max)(0, run.durationSec));
        std::tm local{};
        if (localtime_s(&local, &timestamp) == 0) {
            char text[32]; std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &local); return text;
        }
    }
    return Date(run);
}
std::string KillBreakdown(const std::array<int64_t, 4>& kills) {
    return TrF("stats_kills_normal", { { "count", FcFormat::Count(static_cast<double>(kills[0])) } }) + " | " +
        TrF("stats_kills_magic", { { "count", FcFormat::Count(static_cast<double>(kills[1])) } }) + " | " +
        TrF("stats_kills_rare", { { "count", FcFormat::Count(static_cast<double>(kills[2])) } }) + " | " +
        TrF("stats_kills_unique", { { "count", FcFormat::Count(static_cast<double>(kills[3])) } });
}
std::string KillCell(const MapRun& run) {
    const auto kills = run.KillsByRarity();
    return FcFormat::Count(static_cast<double>(kills[0])) + "/" +
        FcFormat::Count(static_cast<double>(kills[1])) + "/" +
        FcFormat::Count(static_cast<double>(kills[2])) + "/" +
        FcFormat::Count(static_cast<double>(kills[3]));
}
void DrawKillIcons(const SettingsDeps& d, const std::array<int64_t, 5>& counts) {
    const float size = (std::max)(12.f, ImGui::GetTextLineHeight() * .9f);
    static constexpr const char* labels[] = {Key("stats_monsters_normal"), Key("stats_monsters_magic"),
        Key("stats_monsters_rare"), Key("stats_monsters_unique"), Key("kills_rogue")};
    const ImVec4 colors[] = {{1.f, 1.f, 1.f, 1.f}, {0.4f, 0.7f, 1.f, 1.f},
        {1.f, 1.f, 0.4f, 1.f}, {1.f, 0.5f, 0.f, 1.f}, {0.85f, 0.45f, 1.f, 1.f}};
    bool first = true;
    for (int i = 0; i < 5; ++i) {
        if (!first) ImGui::SameLine(0, 6);
        AtlasIcon empty;
        const AtlasIcon& icon = i == 4
            ? (d.icons ? d.icons->RogueExile() : empty)
            : (d.icons ? d.icons->Monster(i) : empty);
        if (icon.valid) ImGui::Image(icon.tex, ImVec2(size, size), icon.uv0, icon.uv1);
        else ImGui::TextColored(colors[i], "%s", "●");
        ImGui::SameLine(0, 2);
        ImGui::TextUnformatted(FcFormat::Count(static_cast<double>(counts[i])).c_str());
        Tip(Tr(labels[i]));
        first = false;
    }
}
void DrawKillIcons(const SettingsDeps& d, const MapRun& run) {
    DrawKillIcons(d, std::array<int64_t, 5>{run.killsNormal, run.killsMagic, run.killsRare,
        run.killsUnique, run.killsRogue});
}
// A run's status is a key (drawn through Tr): live, paused, archived or completed.
constexpr const char* kStatusLive = Key("stats_status_live");
constexpr const char* kStatusPaused = Key("stats_status_paused");
const char* StatusGlyph(const char* status) {
    if (std::strcmp(status, kStatusLive) == 0) return FcGlyph::Live;
    if (std::strcmp(status, kStatusPaused) == 0) return FcGlyph::Paused;
    return FcGlyph::Completed;
}
ImVec4 StatusColor(const char* status) {
    if (std::strcmp(status, kStatusLive) == 0) return FcTheme::kXp;
    if (std::strcmp(status, kStatusPaused) == 0) return FcTheme::kAccent;
    return FcTheme::kGain;
}
bool ResizeDown(const char* id, float& height, float minimum) {
    const float handleHeight = (std::max)(6.f, ImGui::GetFrameHeight() * .35f);
    const float width = (std::max)(1.f, ImGui::GetContentRegionAvail().x);
    const float previous = height;
    ImGui::InvisibleButton(id, ImVec2(width, handleHeight));
    // Bounded by the window, not by the room left: the handle stands in a scrolling child, where that can
    // be zero although the child scrolls on.
    const float maximum = (std::max)(minimum, (std::max)(1600.f, ImGui::GetWindowSize().y * 2.f));
    if (ImGui::IsItemActive()) {
        height = std::clamp(height + ImGui::GetIO().MouseDelta.y, minimum, maximum);
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    } else if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    }
    const ImU32 color = ImGui::GetColorU32(ImGui::IsItemActive() ? ImGuiCol_SeparatorActive :
        ImGui::IsItemHovered() ? ImGuiCol_SeparatorHovered : ImGuiCol_Separator);
    const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(min.x, min.y + handleHeight * .4f),
        ImVec2(max.x, max.y - handleHeight * .4f), color, 1.f);
    return height != previous;
}
const char* Status(const SettingsDeps& d, size_t index) {
    if (d.tracker->ActiveRunIndex() >= 0 && index == static_cast<size_t>(d.tracker->ActiveRunIndex()))
        return d.tracker->IsPaused() || !d.tracker->InMap() ? kStatusPaused : kStatusLive;
    return d.tracker->Runs()[index].archived ? Key("stats_status_archived") : Key("stats_status_completed");
}
// `label` is a key: its id is the key's in every language, its text the language's.
void Card(const char* label, const std::string& value, const std::string& footer,
          const ImVec4& accent, float width, float height, const char* tooltip) {
    ImGui::PushID(label);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(11, 8));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 7.f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
    if (ImGui::BeginChild("##card", ImVec2(width, height), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar)) {
        const auto position = ImGui::GetWindowPos();
        ImGui::GetWindowDrawList()->AddLineH(position.x + 9, position.x + width - 9, position.y + 1, ImGui::ColorConvertFloat4ToU32(accent), 2.f);
        ImGui::TextDisabled("%s", Tr(label)); ImGui::SameLine(0, 6);
        ImGui::TextColored(accent, "%s", value.c_str()); ImGui::SameLine(0, 6);
        ImGui::TextDisabled("%s", footer.c_str());
    }
    ImGui::EndChild(); Tip(tooltip);
    ImGui::PopStyleColor(); ImGui::PopStyleVar(2); ImGui::PopID();
}
void CurrencyTip(int kind) {
    Tip(Tr(kind == 0 ? Key("stats_currency_tip_exalted")
         : kind == 1 ? Key("stats_currency_tip_divine") : Key("stats_currency_tip_chaos")));
}
float CategoryHeight() { return (std::max)(40.f, ImGui::GetTextLineHeight() * 1.85f + 6); }
float ComboWidth(float minimum, std::initializer_list<const char*> labels) {
    for (const auto* label : labels) minimum = (std::max)(minimum,
        std::ceil(ImGui::CalcTextSize(label).x + ImGui::GetFrameHeight() + 2 * ImGui::GetStyle().FramePadding.x) + 1);
    return minimum;
}
bool NextControl(float width) {
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - kViewInset;
    if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width > right) return false;
    ImGui::SameLine(); return true;
}
std::string WrapControlText(const char* text, float width) {
    std::string result, line;
    const std::string source(text);
    for (size_t begin = 0; begin < source.size();) {
        const size_t space = source.find(' ', begin);
        const std::string word = source.substr(begin, space == std::string::npos ? space : space - begin);
        const std::string candidate = line.empty() ? word : line + " " + word;
        if (!line.empty() && ImGui::CalcTextSize(candidate.c_str()).x > width) {
            result += line + '\n'; line = word;
        } else line = candidate;
        if (space == std::string::npos) break;
        begin = space + 1;
    }
    return result + line;
}
bool BeginMetricLine(const char* id, float textWidth, bool frameHeight = false) {
    const ImVec2 padding(8, 6);
    const float available = std::floor(ImGui::GetContentRegionAvail().x);
    const float required = std::ceil(textWidth);
    const bool overflow = required + 2 * padding.x > available;
    const float lineHeight = frameHeight ? (std::max)(ImGui::GetTextLineHeight(), ImGui::GetFrameHeight()) : ImGui::GetTextLineHeight();
    const float height = lineHeight + 2 * padding.y + 1 +
        (overflow ? ImGui::GetStyle().ScrollbarSize : 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
    ImGui::SetNextWindowContentSize(ImVec2((std::max)(required, available - 2 * padding.x), 0));
    const bool visible = ImGui::BeginChild(id, ImVec2(0, height), ImGuiChildFlags_AlwaysUseWindowPadding,
        ImGuiWindowFlags_HorizontalScrollbar);
    if (visible) ImGui::PushTextWrapPos(-1);
    return visible;
}
void EndMetricLine(bool visible) {
    if (visible) ImGui::PopTextWrapPos();
    ImGui::EndChild(); ImGui::PopStyleVar();
}
float TableInnerWidth(float minimum) {
    // 0 = as wide as the view inside its vertical scrollbar. The available width given explicitly would
    // add an empty strip of horizontal scrolling.
    return minimum + ImGui::GetStyle().ScrollbarSize <= ImGui::GetContentRegionAvail().x ? 0.f : minimum;
}
} // namespace

struct StatisticsView::State {
    enum class Action { None, NewSession, DeleteRun, DeleteSession, DeleteArchived };
    struct Selection { int64_t id = 0; size_t index = Stats::NoRun; uint64_t structure = 0; };
    // `description` is the confirmation question's key (a session's carries its number in `session`).
    struct Request { Action action = Action::None; Selection run; int session = -1; const char* description = nullptr; };

    uint64_t structure = (std::numeric_limits<uint64_t>::max)();
    uint64_t history = (std::numeric_limits<uint64_t>::max)();
    uint64_t zonesRevision = (std::numeric_limits<uint64_t>::max)();
    uint64_t generation = 0, lootGeneration = 0, detailGeneration = 0, trendGeneration = 0;
    int64_t minute = -1;
    int sessionMode = 0, archivedSession = -1, period = 0, currencyKind = 0, categoryOrder = 0;
    int activeIndex = (std::numeric_limits<int>::min)();
    bool dirty = true, categoryDirty = true, showTrend = false, hasArchived = false;
    float runTableHeight = 205.f, lootTotalsHeight = 220.f;
    float detailLootHeight = 145.f, detailModsHeight = 145.f;
    Stats::Currency currency;
    Stats::Sort sort = Stats::Sort::Date;
    bool ascending = false;
    std::string category, error, lastSearch;   // error: a key (drawn through Tr)
    std::array<char, 128> search{};
    Stats::Snapshot snapshot;
    std::vector<int> sessions;
    std::unordered_map<int64_t, size_t> byId;
    std::vector<size_t> categoryRows, recent;
    size_t allCount = 0;
    Selection selected;
    Request pending, apply;
    int revealQuestion = 0;   // frames left to scroll a new question into view (Confirm)
    std::vector<Stats::LootTotal> lootTotals, detailLoot;

    void SyncStructure(const SettingsDeps& d) {
        const auto revision = d.tracker->HistoryStructureRevision();
        if (structure == revision) return;
        structure = revision; dirty = true; byId.clear();
        std::set<int, std::greater<int>> archived;
        const auto& runs = d.tracker->Runs();
        for (size_t i = 0; i < runs.size(); ++i) {
            if (runs[i].dbId > 0) byId.emplace(runs[i].dbId, i);
            if (runs[i].archived) archived.insert(runs[i].sessionId);
        }
        sessions.assign(archived.begin(), archived.end()); hasArchived = !sessions.empty();
    }
    void Select(size_t index, const SettingsDeps& d) {
        selected = {d.tracker->Runs()[index].dbId, index, structure}; detailGeneration = 0;
    }
    void SortRows(const SettingsDeps& d) {
        Stats::SortRows(snapshot.rows, d.tracker->Runs(), currency, sort, ascending);
        if (sort == Stats::Sort::Map) {
            const auto& runs = d.tracker->Runs();
            std::stable_sort(snapshot.rows.begin(), snapshot.rows.end(), [&](size_t a, size_t b) {
                return ascending ? MapName(d, runs[a]) < MapName(d, runs[b]) : MapName(d, runs[a]) > MapName(d, runs[b]);
            });
        }
    }
    void Refresh(const SettingsDeps& d) {
        const uint64_t h = d.tracker->HistoryRevision();
        const uint64_t z = d.zones ? d.zones->Revision() : 0;
        const int active = d.tracker->ActiveRunIndex();
        const int64_t nowMinute = period ? static_cast<int64_t>(std::time(nullptr)) / 60 : 0;
        const auto rates = d.prices ? d.prices->CurrentRates() : PriceProvider::Rates{};
        const Stats::Currency next{currencyKind, rates.exalted, rates.divine};
        // The active index is compared, too: it can go while the history's revision stays (a discarded run
        // the database could not delete), and the averages leave the active run out.
        if (!dirty && history == h && zonesRevision == z && minute == nowMinute && activeIndex == active &&
            currency.kind == next.kind && currency.exalted == next.exalted && currency.divine == next.divine) return;
        history = h; zonesRevision = z; minute = nowMinute; currency = next; activeIndex = active; dirty = false;
        Stats::Filter filter;
        filter.currentSession = sessionMode == 1;
        filter.archivedSession = sessionMode == 2 ? archivedSession : -1;
        filter.since = period ? nowMinute * 60 - (period == 1 ? 7LL : 30LL) * 86400 : 0;
        filter.category = category;
        snapshot = Stats::Build(d.tracker->Runs(), active, filter, currency,
            [&](const std::string& raw) { return d.zones ? d.zones->CategoryKey(raw) : raw; });
        SortRows(d); ++generation; categoryDirty = true; allCount = 0;
        for (const auto& item : snapshot.categories) allCount += item.summary.runs;
        if (selected.id > 0) {
            const auto found = byId.find(selected.id);
            selected.index = found == byId.end() ? Stats::NoRun : found->second;
        } else if (selected.structure != structure) selected.index = Stats::NoRun;
        if (selected.index >= d.tracker->Runs().size() ||
            std::find(snapshot.rows.begin(), snapshot.rows.end(), selected.index) == snapshot.rows.end()) {
            selected = {};
            if (!snapshot.rows.empty()) Select(snapshot.rows.front(), d);
        }
    }
    void Controls(const SettingsDeps& d, bool& saveCurrency) {
        currencyKind = std::clamp(d.settings ? d.settings->overlayCurrency : currencyKind, 0, 2);
        const auto archivedLabel = [](int id) { return TrF("stats_session_archived", { { "id", std::to_string(id) } }); };
        const std::string preview = sessionMode == 0 ? std::string(Tr("stats_session_all"))
            : sessionMode == 1 ? std::string(Tr("stats_session_current")) : archivedLabel(archivedSession);
        const std::string widestSession = sessions.empty() ? std::string() : archivedLabel(sessions.front());
        const float sessionWidth = ComboWidth(155, {Tr("stats_session_all"), Tr("stats_session_current"), preview.c_str(), widestSession.c_str()});
        const float periodWidth = ComboWidth(108, {Tr(kPeriodKeys[0]), Tr(kPeriodKeys[1]), Tr(kPeriodKeys[2])});
        const float currencyWidth = ComboWidth(104, {Tr(FcText::kCurrencyKeys[0]), Tr(FcText::kCurrencyKeys[1]), Tr(FcText::kCurrencyKeys[2])});
        const float newWidth = (std::max)(120.f, std::ceil(ImGui::CalcTextSize(Tr("stats_new_session")).x + 2 * ImGui::GetStyle().FramePadding.x) + 1);
        // EndGroup and SameLine hand on the text baseline of the last framed widget: every label is aligned
        // to it, the first one included.
        ImGui::BeginGroup(); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("%s", Tr("stats_label_session")); ImGui::SetNextItemWidth(sessionWidth);
        if (ImGui::BeginCombo("##StatsSession", preview.c_str())) {
            if (ImGui::Selectable(TrId("stats_session_all"), sessionMode == 0)) { sessionMode = 0; dirty = true; }
            if (ImGui::Selectable(TrId("stats_session_current"), sessionMode == 1)) { sessionMode = 1; dirty = true; }
            for (int id : sessions) {
                const auto label = archivedLabel(id) + "###StatsArchived:" + std::to_string(id);
                if (ImGui::Selectable(label.c_str(), sessionMode == 2 && archivedSession == id)) {
                    sessionMode = 2; archivedSession = id; dirty = true;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndGroup(); NextControl(periodWidth);
        ImGui::BeginGroup(); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("%s", Tr("stats_label_period")); ImGui::SetNextItemWidth(periodWidth);
        if (FcText::KeyCombo("##StatsPeriod", period, kPeriodKeys, 3)) dirty = true;
        ImGui::EndGroup(); NextControl(currencyWidth);
        ImGui::BeginGroup(); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("%s", Tr("stats_label_currency")); ImGui::SetNextItemWidth(currencyWidth);
        if (FcText::KeyCombo("##StatsCurrency", currencyKind, FcText::kCurrencyKeys, 3)) { dirty = true; saveCurrency = true; }
        CurrencyTip(currencyKind); ImGui::EndGroup(); const bool beside = NextControl(newWidth);
        ImGui::BeginGroup(); if (beside) ImGui::Dummy(ImVec2(0, ImGui::GetFrameHeight()));
        if (ImGui::Button(TrId("stats_new_session"), ImVec2(newWidth, 0))) apply.action = Action::NewSession;
        Tip(Tr("stats_new_session_tip"));
        ImGui::EndGroup();
        if (!d.tracker->LastPersistenceError().empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, FcTheme::kLoss);
            // The tracker's error is a key it set (I18n::Key) or the database's own message, which
            // Tr hands back unchanged (a text that is no key is its own text).
            ImGui::TextWrapped("%s", TrF("stats_not_saved", { { "error", Tr(d.tracker->LastPersistenceError().c_str()) } }).c_str());
            ImGui::PopStyleColor();
        } else if (!d.tracker->DbOpen()) ImGui::TextColored(FcTheme::kLoss, "%s", Tr("stats_storage_unavailable"));
        if (!error.empty()) { ImGui::TextWrapped("%s", Tr(error.c_str())); if (ImGui::SmallButton(TrId("stats_dismiss"))) error.clear(); }
        ImGui::Separator();
    }
    // A delete question is asked where its button is (Confirm): under the run's summary line,
    // or in the sidebar's history block. Anywhere else a click on the button seems to do nothing.
    std::string Question(const Request& request) const {
        return request.action == Action::DeleteSession
            ? TrF("stats_confirm_delete_session", { { "id", std::to_string(request.session) } })
            : std::string(Tr(request.description));
    }
    void Ask(const Request& request) { pending = request; revealQuestion = 2; }
    // stacked: full-width buttons one under the other (the narrow sidebar); else side by side.
    void Confirm(bool stacked) {
        const std::string question = Question(pending);
        ImGui::PushStyleColor(ImGuiCol_Text, FcTheme::kLoss); ImGui::TextWrapped("%s", question.c_str()); ImGui::PopStyleColor();
        const ImVec2 size(stacked ? ImGui::GetContentRegionAvail().x : 0.f, 0.f);
        if (ImGui::Button(TrId("stats_confirm"), size)) { apply = pending; pending = {}; }
        if (!stacked) ImGui::SameLine();
        if (ImGui::Button(TrId("stats_cancel"), size)) pending = {};
        // A new question is scrolled into view: its pane can end right under the button that
        // asked (a small window, a large font), and an unseen question reads as a dead button.
        // Two frames, as the sidebar's footer takes the question's room from the next one.
        if (revealQuestion > 0) {
            --revealQuestion;
            const float visibleBottom = ImGui::GetWindowPos().y + ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y;
            if (ImGui::GetItemRectMax().y > visibleBottom) ImGui::SetScrollHereY(1.f);
        }
    }
    // The same run: by its database id, or (not saved yet) by its place in an unchanged history.
    static bool SameRun(const Selection& a, const Selection& b) {
        return a.id > 0 ? a.id == b.id : (b.id == 0 && a.index == b.index && a.structure == b.structure);
    }
    std::string RunMoney(const MapRun& run) const {
        return Money(Stats::RunValue(run, currency), currency.kind, Stats::HasRate(run, currency));
    }
    std::string CategoryName(const SettingsDeps& d, const Stats::Category& item) const {
        return CategoryText(d, item.key);
    }
    void CategoryRow(const std::string& label, const std::string& footer, bool isSelected) {
        ImGui::Selectable(label.c_str(), isSelected, ImGuiSelectableFlags_None, ImVec2(0, CategoryHeight()));
        const auto position = ImGui::GetItemRectMin();
        ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize() * .85f,
            ImVec2(position.x, position.y + ImGui::GetTextLineHeight() + 3),
            ImGui::ColorConvertFloat4ToU32(FcTheme::kDim), footer.c_str());
    }
    void Sidebar(const SettingsDeps& d) {
        ImGui::TextColored(FcTheme::kAccent, "%s", Tr("stats_map_types_title"));
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputTextWithHint("##StatsSearch", Tr("stats_search_hint"), search.data(), search.size())) categoryDirty = true;
        ImGui::SetNextItemWidth(-1);
        if (FcText::KeyCombo("##StatsCategoryOrder", categoryOrder, kOrderKeys, 4)) categoryDirty = true;
        Tip(Tr("stats_order_tip"));
        // A history question stays only while what it asks about is still on screen.
        if (pending.action == Action::DeleteSession && (sessionMode != 2 || pending.session != archivedSession)) pending = {};
        if (pending.action == Action::DeleteArchived && !hasArchived) pending = {};
        const bool historyQuestion = pending.action == Action::DeleteSession || pending.action == Action::DeleteArchived;
        const float actionWidth = ImGui::GetContentRegionAvail().x;
        const float textWidth = (std::max)(1.f, actionWidth - 2 * ImGui::GetStyle().FramePadding.x);
        const std::string deleteAll = WrapControlText(Tr("stats_delete_all_archived"), textWidth);
        const std::string deleteSession = WrapControlText(Tr("stats_delete_session"), textWidth);
        float footerHeight = ImGui::CalcTextSize(Tr("stats_manage_history"), nullptr, false, actionWidth).y +
            ImGui::CalcTextSize(deleteAll.c_str()).y + 2 * ImGui::GetStyle().FramePadding.y +
            5 * ImGui::GetStyle().ItemSpacing.y + 8;
        if (sessionMode == 2) footerHeight += ImGui::CalcTextSize(deleteSession.c_str()).y +
            2 * ImGui::GetStyle().FramePadding.y + ImGui::GetStyle().ItemSpacing.y;
        if (!hasArchived) footerHeight += ImGui::CalcTextSize(Tr("stats_no_archive_note"), nullptr, false, actionWidth).y +
            ImGui::GetStyle().ItemSpacing.y;
        if (historyQuestion) footerHeight += ImGui::CalcTextSize(Question(pending).c_str(), nullptr, false, actionWidth).y +
            2 * ImGui::GetFrameHeight() + 3 * ImGui::GetStyle().ItemSpacing.y;
        const float listHeight = (std::max)(80.f, ImGui::GetContentRegionAvail().y - footerHeight);
        if (ImGui::BeginChild("##StatsCategories", ImVec2(0, listHeight), ImGuiChildFlags_AlwaysUseWindowPadding)) {
            CategoryRow(std::string(Tr("stats_all_map_types")) + "###StatsCategory:all",
                TrF("stats_recorded_runs", { { "count", std::to_string(allCount) } }), category.empty());
            if (ImGui::IsItemClicked()) { category.clear(); dirty = true; Refresh(d); }
            if (categoryDirty || lastSearch != search.data()) {
                categoryDirty = false; lastSearch = search.data(); categoryRows.clear(); const auto query = Fold(lastSearch);
                for (size_t i = 0; i < snapshot.categories.size(); ++i) {
                    const auto& item = snapshot.categories[i];
                    if (query.empty() || Fold(CategoryName(d, item) + " " + item.key).find(query) != std::string::npos) categoryRows.push_back(i);
                }
                std::sort(categoryRows.begin(), categoryRows.end(), [&](size_t a, size_t b) {
                    const auto& left = snapshot.categories[a]; const auto& right = snapshot.categories[b];
                    if (categoryOrder) {
                        const auto score = [&](const Stats::Category& c) { return categoryOrder == 1 ? c.summary.AverageValue() :
                            categoryOrder == 2 ? c.summary.PerHour() : static_cast<double>(c.summary.runs); };
                        if (score(left) != score(right)) return score(left) > score(right);
                    }
                    const auto ln = CategoryName(d, left), rn = CategoryName(d, right);
                    return ln != rn ? ln < rn : left.key < right.key;
                });
            }
            std::string clicked;
            ImGuiListClipper clipper; clipper.Begin(static_cast<int>(categoryRows.size()), CategoryHeight() + ImGui::GetStyle().ItemSpacing.y);
            while (clipper.Step()) for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const auto& item = snapshot.categories[categoryRows[static_cast<size_t>(row)]];
                const std::string footer = TrF("stats_category_runs", { { "count", std::to_string(item.summary.runs) } }) + "  |  " +
                    TrF("stats_category_per_run", { { "value", Money(item.summary.AverageValue(), currency.kind, item.summary.rated) } });
                CategoryRow(CategoryName(d, item) + "###StatsCategory:" + item.key, footer, category == item.key);
                if (ImGui::IsItemClicked()) clicked = item.key;
                Tip(Tr("stats_category_tip"));
            }
            if (categoryRows.empty()) ImGui::TextDisabled("%s", Tr("stats_no_matching_types"));
            if (!clicked.empty()) { category = std::move(clicked); dirty = true; Refresh(d); }
        }
        ImGui::EndChild();
        ImGui::Separator(); ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", Tr("stats_manage_history")); ImGui::PopStyleColor();
        if (sessionMode == 2) {
            if (ImGui::Button((deleteSession + "###StatsDeleteSession").c_str(), ImVec2(actionWidth, 0)))
                Ask({Action::DeleteSession, {}, archivedSession, nullptr});   // its question carries the number
            Tip(Tr("stats_delete_session_tip"));
        }
        ImGui::BeginDisabled(!hasArchived);
        if (ImGui::Button((deleteAll + "###StatsDeleteArchived").c_str(), ImVec2(actionWidth, 0)))
            Ask({Action::DeleteArchived, {}, -1, Key("stats_confirm_delete_archived")});
        ImGui::EndDisabled();
        // The archive holds only the runs of sessions "New session" closed: with none yet the
        // button is off, and says why (a grey button alone was taken for a broken one).
        Tip(hasArchived ? Tr("stats_delete_all_archived_tip") : Tr("stats_no_archive_tip"));
        if (!hasArchived) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("%s", Tr("stats_no_archive_note")); ImGui::PopStyleColor();
        }
        if (historyQuestion) Confirm(true);
    }
    void Overview(const SettingsDeps& d) {
        const auto title = category.empty() ? std::string(Tr("stats_all_map_types")) : CategoryText(d, category);
        ImGui::TextWrapped("%s", title.c_str());
        const auto& sum = snapshot.summary;
        static constexpr const char* labels[] = {Key("stats_card_runs"), Key("stats_card_profit"), Key("stats_card_avg"), Key("stats_card_rate")};
        const std::array<std::string, 4> values = {std::to_string(sum.runs), Money(sum.value, currency.kind, sum.rated),
            Money(sum.AverageValue(), currency.kind, sum.rated && sum.completedRuns), Money(sum.PerHour(), currency.kind, sum.rated)};
        const std::array<std::string, 4> footers = {TrF("stats_card_runs_footer", { { "completed", std::to_string(sum.completedRuns) },
            { "live", std::to_string(sum.runs - sum.completedRuns) } }), Tr("stats_card_profit_footer"),
            Tr("stats_card_avg_footer"), Tr("stats_card_rate_footer")};
        const ImVec4 colors[] = {FcTheme::kAccent, ValueColor(sum.value), ValueColor(sum.AverageValue()), ValueColor(sum.PerHour())};
        static constexpr const char* tips[] = {Key("stats_card_runs_tip"), Key("stats_card_profit_tip"),
            Key("stats_card_avg_tip"), Key("stats_card_rate_tip")};
        const float available = ImGui::GetContentRegionAvail().x, spacing = ImGui::GetStyle().ItemSpacing.x;
        float minimumWidth = 170;
        for (size_t i = 0; i < values.size(); ++i)
            minimumWidth = (std::max)(minimumWidth, ImGui::CalcTextSize(Tr(labels[i])).x +
                ImGui::CalcTextSize(values[i].c_str()).x + 36);
        int columns = available >= 700 ? 4 : 2;
        while (columns > 1 && (available - (columns - 1) * spacing) / columns < minimumWidth) columns /= 2;
        const float width = (available - (columns - 1) * spacing) / columns;
        float height = (std::max)(34.f, ImGui::GetTextLineHeight() + 2 * ImGui::GetStyle().WindowPadding.y + 2);
        for (size_t i = 0; i < values.size(); ++i) {
            if (i % static_cast<size_t>(columns)) ImGui::SameLine();
            Card(labels[i], values[i], footers[i], colors[i], width, height, Tr(tips[i]));
        }
        const std::string timeText = TrF("stats_metric_time", { { "time", FcFormat::Duration(static_cast<double>(sum.seconds)) } });
        const std::string goldText = TrF("stats_metric_gold", { { "count", FcFormat::Count(static_cast<double>(sum.gold)) } });
        const std::string hiveText = TrF("stats_metric_hiveblood", { { "count", FcFormat::Count(static_cast<double>(sum.hiveblood)) } });
        const std::string beaconText = TrF("stats_metric_beacons", { { "count", FcFormat::Count(static_cast<double>(sum.beacons)) } });
        const std::string bestText = TrF("stats_metric_best", { { "value", Money(sum.bestValue, currency.kind, sum.rated && sum.completedRuns) } });
        const std::string worstText = TrF("stats_metric_worst", { { "value", Money(sum.worstValue, currency.kind, sum.rated && sum.completedRuns) } });
        const float iconSize = (std::max)(12.f, ImGui::GetTextLineHeight() * .9f);
        const float killWidth = 5.f * (iconSize + ImGui::CalcTextSize("999K").x + 8.f);
        const float trendWidth = ImGui::GetFrameHeight() + ImGui::CalcTextSize(Tr("stats_recent_runs")).x + ImGui::GetStyle().ItemSpacing.x;
        const float metricsWidth = ImGui::CalcTextSize(timeText.c_str()).x + ImGui::CalcTextSize(goldText.c_str()).x +
            ImGui::CalcTextSize(hiveText.c_str()).x + ImGui::CalcTextSize(beaconText.c_str()).x +
            ImGui::CalcTextSize(bestText.c_str()).x + ImGui::CalcTextSize(worstText.c_str()).x + killWidth +
            ImGui::GetStyle().ItemSpacing.x * 14 + ImGui::CalcTextSize(Tr("stats_metric_kills")).x + trendWidth;
        const bool metricsVisible = BeginMetricLine("##StatsOverviewMetrics", metricsWidth, true);
        if (metricsVisible) {
            auto separator = [] {
                ImGui::SameLine(0, 6); ImGui::TextDisabled("%s", "|"); ImGui::SameLine(0, 6);
            };
            ImGui::TextUnformatted(timeText.c_str()); separator();
            ImGui::TextDisabled("%s", Tr("stats_metric_kills")); ImGui::SameLine(0, 4); DrawKillIcons(d, sum.kills); separator();
            ImGui::TextUnformatted(goldText.c_str()); separator(); ImGui::TextUnformatted(hiveText.c_str()); separator();
            // Each tip on its own item: one on the whole line would join the tips of the items in it.
            ImGui::TextUnformatted(beaconText.c_str()); separator();
            ImGui::TextUnformatted(bestText.c_str()); Tip(Tr("stats_best_worst_tip")); separator();
            ImGui::TextUnformatted(worstText.c_str()); Tip(Tr("stats_best_worst_tip")); ImGui::SameLine(0, 12);
            ImGui::Checkbox(TrId("stats_recent_runs"), &showTrend); Tip(Tr("stats_trend_tip"));
        }
        EndMetricLine(metricsVisible);
        if (sum.invalidValues) {
            ImGui::PushStyleColor(ImGuiCol_Text, FcTheme::kLoss);
            ImGui::TextWrapped("%s", TrF("stats_invalid_values", { { "count", std::to_string(sum.invalidValues) } }).c_str());
            ImGui::PopStyleColor();
        }
    }
    void Trend(const SettingsDeps& d) {
        if (!showTrend) return;
        const auto& runs = d.tracker->Runs();
        if (trendGeneration != generation) {
            trendGeneration = generation; recent = snapshot.rows;
            const auto active = d.tracker->ActiveRunIndex();
            recent.erase(std::remove_if(recent.begin(), recent.end(), [&](size_t index) { return active >= 0 && index == static_cast<size_t>(active); }), recent.end());
            Stats::SortRows(recent, runs, currency, Stats::Sort::Date, true);
            if (recent.size() > 24) recent.erase(recent.begin(), recent.end() - 24);
        }
        if (recent.empty()) { ImGui::TextDisabled("%s", Tr("stats_no_completed_chart")); return; }
        ImGui::TextDisabled("%s", TrF("stats_latest_runs", { { "count", std::to_string(recent.size()) } }).c_str());
        // The day of a real date; a translated "no date" text whole (never cut inside a character).
        ImGui::TextDisabled("%s - %s", FcFormat::DayPart(Date(runs[recent.front()])).c_str(), FcFormat::DayPart(Date(runs[recent.back()])).c_str());
        ImGui::InvisibleButton("##StatsTrendBars", ImVec2(ImGui::GetContentRegionAvail().x, 48));
        const auto origin = ImGui::GetItemRectMin(), end = ImGui::GetItemRectMax();
        double low = 0, high = 0;
        for (size_t index : recent) { const double v = Stats::RunValue(runs[index], currency); low = (std::min)(low, v); high = (std::max)(high, v); }
        const double range = high > low ? high - low : 1;
        const auto y = [&](double v) { return end.y - 3 - static_cast<float>((v - low) / range) * (end.y - origin.y - 6); };
        const float barWidth = (end.x - origin.x) / static_cast<float>(recent.size());
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddLineH(origin.x, end.x, y(0), ImGui::GetColorU32(ImGuiCol_Border));
        for (size_t i = 0; i < recent.size(); ++i) {
            const double v = Stats::RunValue(runs[recent[i]], currency); const float top = (std::min)(y(0), y(v));
            draw->AddRectFilled(ImVec2(origin.x + static_cast<float>(i) * barWidth + 1, top),
                ImVec2(origin.x + static_cast<float>(i + 1) * barWidth - 1, (std::max)(top + 1, (std::max)(y(0), y(v)))), ImGui::ColorConvertFloat4ToU32(ValueColor(v)), 2);
        }
        if (ImGui::IsItemHovered()) {
            const size_t offset = (std::min)(recent.size() - 1, static_cast<size_t>((ImGui::GetIO().MousePos.x - origin.x) / barWidth));
            const auto& run = runs[recent[offset]];
            ImGui::BeginTooltip(); ImGui::Text("%s - %s", Date(run).c_str(), MapName(d, run).c_str());
            ImGui::TextUnformatted(RunMoney(run).c_str()); ImGui::EndTooltip();
            if (ImGui::IsMouseClicked(0)) Select(recent[offset], d);
        }
    }
    void RunTable(const SettingsDeps& d) {
        if (snapshot.rows.empty()) { ImGui::TextDisabled("%s", Tr("stats_no_runs_match")); return; }
        const auto& runs = d.tracker->Runs();
        const float scale = ImGui::GetFontSize() / 13.f;
        const float dateWidth = (std::max)(132.f * scale, ImGui::CalcTextSize("0000-00-00 00:00").x);
        const float moneyWidth = (std::max)(90.f * scale, ImGui::CalcTextSize(Money(-9999999.99, currency.kind).c_str()).x);
        const float timeWidth = (std::max)(60.f * scale, ImGui::CalcTextSize(FcFormat::Duration((std::numeric_limits<int>::max)(), true).c_str()).x);
        const float killsWidth = (std::max)(72.f * scale,
            ImGui::CalcTextSize("999K/999K/999K/999K").x + 2 * ImGui::GetStyle().CellPadding.x);
        const float goldWidth = 62.f * scale;
        // A fixed column is at least as wide as its translated header (and its sort arrow).
        const auto fit = [](const char* key, float width) {
            return (std::max)(width, ImGui::CalcTextSize(Tr(key)).x + ImGui::GetFontSize() + 2 * ImGui::GetStyle().CellPadding.x);
        };
        const float dateColumn = fit("stats_col_started", dateWidth), profitColumn = fit("stats_col_profit", moneyWidth);
        const float timeColumn = fit("stats_col_time", timeWidth), rateColumn = fit("stats_col_rate", moneyWidth);
        const float killsColumn = fit("stats_col_kills", killsWidth), goldColumn = fit("stats_col_gold", goldWidth);
        const float innerWidth = TableInnerWidth(dateColumn + profitColumn + rateColumn + timeColumn +
            killsColumn + goldColumn + 90.f * scale + 14 * ImGui::GetStyle().CellPadding.x);
        const auto flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY |
            ImGuiTableFlags_ScrollX | ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable | ImGuiTableFlags_Hideable | ImGuiTableFlags_PadOuterX;
        if (ImGui::BeginTable("##StatsRuns", 7, flags, ImVec2(0, runTableHeight), innerWidth)) {
            ImGui::TableSetupColumn(TrId("stats_col_started"), ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending, dateColumn, static_cast<ImGuiID>(Stats::Sort::Date));
            ImGui::TableSetupColumn(TrId("stats_col_map"), ImGuiTableColumnFlags_WidthStretch, 1, static_cast<ImGuiID>(Stats::Sort::Map));
            ImGui::TableSetupColumn(TrId("stats_col_profit"), ImGuiTableColumnFlags_WidthFixed, profitColumn, static_cast<ImGuiID>(Stats::Sort::Profit));
            ImGui::TableSetupColumn(TrId("stats_col_time"), ImGuiTableColumnFlags_WidthFixed, timeColumn, static_cast<ImGuiID>(Stats::Sort::Duration));
            ImGui::TableSetupColumn(TrId("stats_col_rate"), ImGuiTableColumnFlags_WidthFixed, rateColumn, static_cast<ImGuiID>(Stats::Sort::Rate));
            ImGui::TableSetupColumn(TrId("stats_col_kills"), ImGuiTableColumnFlags_WidthFixed, killsColumn, static_cast<ImGuiID>(Stats::Sort::Kills));
            ImGui::TableSetupColumn(TrId("stats_col_gold"), ImGuiTableColumnFlags_WidthFixed, goldColumn, static_cast<ImGuiID>(Stats::Sort::Gold));
            ImGui::TableSetupScrollFreeze(0, 1); ImGui::TableHeadersRow();
            if (auto* specs = ImGui::TableGetSortSpecs(); specs && specs->SpecsDirty && specs->SpecsCount) {
                sort = static_cast<Stats::Sort>(specs->Specs[0].ColumnUserID); ascending = specs->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
                SortRows(d); specs->SpecsDirty = false;
            }
            ImGuiListClipper clipper; clipper.Begin(static_cast<int>(snapshot.rows.size()));
            while (clipper.Step()) for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const size_t index = snapshot.rows[static_cast<size_t>(row)]; if (index >= runs.size()) continue;
                const auto& run = runs[index]; ImGui::PushID(static_cast<int>(index));
                ImGui::TableNextRow(); ImGui::TableNextColumn();
                const auto label = Date(run) + "##StatsRun:" + std::to_string(run.dbId);
                if (ImGui::Selectable(label.c_str(), selected.index == index, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) Select(index, d);
                Tip(Date(run).c_str());
                ImGui::TableNextColumn();
                const bool live = d.tracker->ActiveRunIndex() >= 0 && index == static_cast<size_t>(d.tracker->ActiveRunIndex());
                if (live) { ImGui::TextColored(FcTheme::kXp, "%s", Tr(Status(d, index))); ImGui::SameLine(); }
                ImGui::TextUnformatted(MapName(d, run).c_str()); Tip(run.mapName.c_str());
                ImGui::TableNextColumn(); ImGui::TextColored(ValueColor(Stats::RunValue(run, currency)), "%s", RunMoney(run).c_str());
                ImGui::TableNextColumn(); ImGui::TextUnformatted(FcFormat::Duration(run.durationSec, true).c_str());
                ImGui::TableNextColumn(); ImGui::TextUnformatted(Money(Stats::RunRate(run, currency), currency.kind, Stats::HasRate(run, currency)).c_str());
                ImGui::TableNextColumn();
                const auto killCell = KillCell(run);
                ImGui::TextUnformatted(killCell.c_str()); Tip(KillBreakdown(run.KillsByRarity()).c_str());
                ImGui::TableNextColumn(); ImGui::TextUnformatted(FcFormat::Count(run.goldGain).c_str()); ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ResizeDown("##StatsRunsResize", runTableHeight, 120.f);
        ImGui::TextDisabled("%s", TrF("stats_runs_hint", { { "count", std::to_string(snapshot.rows.size()) } }).c_str());
    }
    void LootTable(const SettingsDeps& d, const char* id, const std::vector<Stats::LootTotal>& items, float& height) {
        if (items.empty()) { ImGui::TextDisabled("%s", Tr("stats_no_loot")); return; }
        const float scale = ImGui::GetFontSize() / 13.f;
        const float headerPad = 2 * ImGui::GetStyle().CellPadding.x;   // a header's own text fits too (any language)
        const float quantityWidth = (std::max)({72.f * scale, ImGui::CalcTextSize("-9223372036854775808").x,
            ImGui::CalcTextSize(Tr("stats_col_quantity")).x + headerPad});
        const float valueWidth = (std::max)({112.f * scale, ImGui::CalcTextSize(Money(-9999999.99, currency.kind).c_str()).x,
            ImGui::CalcTextSize(Tr("stats_col_recorded_value")).x + headerPad});
        const float innerWidth = TableInnerWidth(180.f * scale + quantityWidth + valueWidth + 6 * ImGui::GetStyle().CellPadding.x);
        if (ImGui::BeginTable(id, 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH |
            ImGuiTableFlags_ScrollX | ImGuiTableFlags_PadOuterX, ImVec2(0, height), innerWidth)) {
            ImGui::TableSetupColumn(TrId("col_item"), ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn(TrId("stats_col_quantity"), ImGuiTableColumnFlags_WidthFixed, quantityWidth);
            ImGui::TableSetupColumn(TrId("stats_col_recorded_value"), ImGuiTableColumnFlags_WidthFixed, valueWidth);
            ImGui::TableSetupScrollFreeze(0, 1); ImGui::TableHeadersRow();
            const float rowHeight = (std::max)(16.f, ImGui::GetTextLineHeight()) + 2 * ImGui::GetStyle().CellPadding.y;
            ImGuiListClipper clipper; clipper.Begin(static_cast<int>(items.size()), rowHeight);
            while (clipper.Step()) for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto& item = items[static_cast<size_t>(i)]; ImGui::TableNextRow(0, rowHeight); ImGui::TableNextColumn();
                if (d.icons && !item.iconPath.empty()) {
                    const auto image = d.icons->Item(item.iconPath);
                    if (image.valid) { ImGui::Image(image.srv, ImVec2(16, 16)); ImGui::SameLine(); }
                }
                ImGui::TextUnformatted(item.name.c_str()); Tip(item.name.c_str());
                ImGui::TableNextColumn(); ImGui::Text("%lld", static_cast<long long>(item.stack));
                ImGui::TableNextColumn(); ImGui::TextColored(ValueColor(item.value), "%s", Money(item.value, currency.kind, item.rated).c_str());
            }
            ImGui::EndTable();
        }
        const std::string resizeId = std::string(id) + "Resize";
        ResizeDown(resizeId.c_str(), height, 100.f);
    }
    void Details(const SettingsDeps& d) {
        const auto& runs = d.tracker->Runs(); if (selected.index >= runs.size()) return;
        const auto& run = runs[selected.index];
        ImGui::SeparatorText(Tr("stats_run_details"));
        const auto& name = MapName(d, run);
        const std::string profit = RunMoney(run);
        const std::string duration = TrF("stats_run_duration", { { "time", FcFormat::Duration(run.durationSec, true) } });
        const auto resourcesLine = [](const std::string& gold, const std::string& hiveblood, const std::string& beacons) {
            return TrF("stats_metric_gold", { { "count", gold } }) + " | " + TrF("stats_metric_hiveblood", { { "count", hiveblood } }) +
                " | " + TrF("stats_metric_beacons", { { "count", beacons } });
        };
        const std::string resources = resourcesLine(FcFormat::Count(run.goldGain), std::to_string(run.hivebloodGain),
            std::to_string(run.beaconGain));
        const std::string endDate = EndDate(run) + (run.archived ? "  #" + std::to_string(run.sessionId) : "");
        const char* status = Status(d, selected.index);
        const bool active = d.tracker->ActiveRunIndex() >= 0 && selected.index == static_cast<size_t>(d.tracker->ActiveRunIndex());
        const float iconSize = (std::max)(12.f, ImGui::GetTextLineHeight() * .9f);
        const float killWidth = 5.f * (iconSize + ImGui::CalcTextSize("999K").x + 8.f);
        const float deleteWidth = ImGui::CalcTextSize(Tr("stats_delete_run")).x + 2 * ImGui::GetStyle().FramePadding.x;
        const float summaryWidth = ImGui::CalcTextSize(name.c_str()).x + ImGui::CalcTextSize(profit.c_str()).x +
            ImGui::CalcTextSize(duration.c_str()).x + killWidth + ImGui::CalcTextSize(resourcesLine("9999999", "999999", "999").c_str()).x +
            ImGui::CalcTextSize(endDate.c_str()).x + deleteWidth + ImGui::GetStyle().ItemSpacing.x * 14 + 80.f;
        const bool summaryVisible = BeginMetricLine("##StatsRunSummary", summaryWidth);
        if (summaryVisible) {
            auto separator = [] {
                ImGui::SameLine(0, 6); ImGui::TextDisabled("%s", "|"); ImGui::SameLine(0, 6);
            };
            ImGui::TextUnformatted(name.c_str()); separator();
            ImGui::TextColored(ValueColor(Stats::RunValue(run, currency)), "%s", profit.c_str()); separator();
            ImGui::TextDisabled("%s", duration.c_str()); separator();
            DrawKillIcons(d, run); separator();
            ImGui::TextDisabled("%s", resources.c_str()); separator();
            ImGui::TextColored(StatusColor(status), "%s", StatusGlyph(status)); Tip(Tr(status));
            ImGui::SameLine(0, 4); ImGui::TextDisabled("%s", endDate.c_str()); separator();
            ImGui::BeginDisabled(active);
            if (ImGui::SmallButton(TrId("stats_delete_run")))
                Ask({Action::DeleteRun, selected, -1, Key("stats_confirm_delete_run")});
            ImGui::EndDisabled();
            if (active) Tip(Tr("stats_active_run_tip"));
        }
        EndMetricLine(summaryVisible);
        // The run's question sits under its summary line; another run selected drops it.
        if (pending.action == Action::DeleteRun) {
            if (SameRun(pending.run, selected)) Confirm(false);
            else pending = {};
        }
        if (ImGui::BeginTabBar("##StatsDetails")) {
            if (ImGui::BeginTabItem(TrId("stats_tab_run_loot"))) {
                if (detailGeneration != generation) { detailLoot = Stats::AggregateLoot(runs, {selected.index}, currency); detailGeneration = generation; }
                LootTable(d, "##StatsDetailLootTable", detailLoot, detailLootHeight); ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(TrId("stats_tab_map_modifiers"))) {
                if (ImGui::BeginChild("##StatsModifiers", ImVec2(0, detailModsHeight), ImGuiChildFlags_AlwaysUseWindowPadding)) {
                    if (run.mapMods.empty()) ImGui::TextDisabled("%s", Tr("stats_no_modifiers"));
                    for (const auto& modifier : run.mapMods) {
                        ImGui::PushStyleColor(ImGuiCol_Text, FcTheme::kMod); ImGui::TextWrapped("%s", modifier.c_str()); ImGui::PopStyleColor();
                    }
                }
                ImGui::EndChild(); ResizeDown("##StatsModifiersResize", detailModsHeight, 80.f); ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    void Content(const SettingsDeps& d) {
        Overview(d);
        Trend(d);
        if (ImGui::BeginTabBar("##StatsViews")) {
            if (ImGui::BeginTabItem(TrId("stats_tab_map_runs"))) { RunTable(d); Details(d); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem(TrId("stats_tab_loot_totals"))) {
                if (lootGeneration != generation) { lootTotals = Stats::AggregateLoot(d.tracker->Runs(), snapshot.rows, currency); lootGeneration = generation; }
                ImGui::TextWrapped("%s", TrF("stats_loot_totals_note", { { "count", std::to_string(snapshot.rows.size()) } }).c_str());
                LootTable(d, "##StatsLootTotals", lootTotals, lootTotalsHeight);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    void Apply(const SettingsDeps& d) {
        if (apply.action == Action::None) return;
        bool success = false;
        switch (apply.action) {
        case Action::NewSession:
            success = d.tracker->NewSession();
            if (success) { sessionMode = 1; category.clear(); selected = {}; }
            break;
        case Action::DeleteRun: {
            size_t index = Stats::NoRun; const auto& runs = d.tracker->Runs();
            if (apply.run.id > 0) {
                for (size_t i = 0; i < runs.size(); ++i) if (runs[i].dbId == apply.run.id) { index = i; break; }
            } else if (apply.run.structure == d.tracker->HistoryStructureRevision()) index = apply.run.index;
            if (index < runs.size()) success = d.tracker->DeleteRunAt(static_cast<int>(index));
            else error = Key("stats_error_history_changed");
            break;
        }
        case Action::DeleteSession:
            success = d.tracker->DeleteArchivedSession(apply.session);
            if (success && sessionMode == 2 && archivedSession == apply.session) sessionMode = 0;
            break;
        case Action::DeleteArchived:
            success = d.tracker->DeleteAllArchived();
            if (success && sessionMode == 2) sessionMode = 0;
            break;
        default: break;
        }
        if (success) { dirty = true; error.clear(); pending = {}; }
        else if (error.empty() && d.tracker->LastPersistenceError().empty()) error = Key("stats_error_change_failed");
        apply = {};
    }
};
StatisticsView::StatisticsView() : m_state(std::make_unique<State>()) {}
StatisticsView::~StatisticsView() = default;
void StatisticsView::Draw(const SettingsDeps& d) {
    if (!d.tracker) { ImGui::TextDisabled("%s", Tr("stats_unavailable")); return; }
    auto& state = *m_state; bool saveCurrency = false;
    const auto origin = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(origin.x + kViewInset, origin.y + kViewTopInset));
    ImGui::BeginGroup();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 10));
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(8, 5));
    ImGui::PushID(this); state.SyncStructure(d); state.Controls(d, saveCurrency); state.Refresh(d);
    const float available = ImGui::GetContentRegionAvail().x - kViewInset;
    const float sidebar = std::clamp(available * .23f, 170.f, 240.f);
    const float bodyHeight = (std::max)(230.f, ImGui::GetContentRegionAvail().y - kViewTopInset);
    if (ImGui::BeginChild("##StatsSidebar", ImVec2(sidebar, bodyHeight), ImGuiChildFlags_Borders)) state.Sidebar(d);
    ImGui::EndChild(); ImGui::SameLine();
    if (ImGui::BeginChild("##StatsContent", ImVec2((std::max)(1.f, available - sidebar - ImGui::GetStyle().ItemSpacing.x), bodyHeight),
        ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_AlwaysVerticalScrollbar)) state.Content(d);
    ImGui::EndChild(); ImGui::PopID();
    ImGui::PopStyleVar(2); ImGui::EndGroup();
    // Applied after everything is drawn: it changes the tracker's history, which the drawing refers to.
    if (saveCurrency && d.settings) { d.settings->overlayCurrency = state.currencyKind; d.SettingsChanged(); }
    state.Apply(d);
}
