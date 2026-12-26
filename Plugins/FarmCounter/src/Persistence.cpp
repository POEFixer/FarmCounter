#include "Persistence.h"
#include "ConfigFile.h"
#include "PriceProvider.h"
#include <algorithm>
#include <fstream>
#include <string>
#include <system_error>
#include <cmath>
#include <limits>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

// Users edit these files by hand, and nlohmann's value() throws on another type: the getters check it.
bool  GetB(const json& j, const char* k, bool  def) { auto it = j.find(k); return (it != j.end() && it->is_boolean())        ? it->get<bool>()  : def; }
int GetI(const json& j, const char* k, int def) {
    const auto it = j.find(k);
    if (it == j.end() || !it->is_number()) return def;
    const double value = it->get<double>();
    if (!std::isfinite(value) || value < (std::numeric_limits<int>::min)() ||
        value > (std::numeric_limits<int>::max)()) return def;
    return static_cast<int>(value);
}
float GetF(const json& j, const char* k, float def) {
    const auto it = j.find(k);
    if (it == j.end() || !it->is_number()) return def;
    const double value = it->get<double>();
    if (!std::isfinite(value) || std::fabs(value) > (std::numeric_limits<float>::max)()) return def;
    return static_cast<float>(value);
}
float LegacyFloat(const std::string& text, float def) {
    try {
        size_t consumed = 0;
        const float value = std::stof(text, &consumed);
        return consumed == text.size() && std::isfinite(value) ? value : def;
    } catch (...) { return def; }
}
std::string GetS(const json& j, const char* k)      { auto it = j.find(k); return (it != j.end() && it->is_string())         ? it->get<std::string>() : std::string(); }

// The older .txt formats: only read, so an update keeps the user's configuration.

bool LoadSettingsLegacy(const fs::path& p, OverlaySettings& out) {
    std::ifstream f(p);
    if (!f.is_open()) return false;
    std::string line;
    while (std::getline(f, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);
        if      (key == "ShowItems")         out.showItems         = (val == "1");
        else if (key == "ShowUnpriced")      out.showUnpriced      = (val == "1");
        else if (key == "ShowProfitPerHour") out.showProfitPerHour = (val == "1");
        else if (key == "OverlayCurrency")   { try { out.overlayCurrency = std::clamp(std::stoi(val), 0, 2); } catch (...) {} }
        else if (key == "WindowAlpha")       out.windowAlpha = std::clamp(LegacyFloat(val, out.windowAlpha), 0.1f, 1.f);
        else if (key == "WindowPosX")        out.windowPosX = LegacyFloat(val, out.windowPosX);
        else if (key == "WindowPosY")        out.windowPosY = LegacyFloat(val, out.windowPosY);
        else if (key == "ItShow")            out.itShow     = (val == "1");
        else if (key == "ItSound")           out.itSound    = (val == "1");
        else if (key == "ItVolume")          out.itVolume = std::clamp(LegacyFloat(val, out.itVolume), 0.f, 1.f);
        else if (key == "ItSeparate")        out.itSeparate = (val == "1");
        else if (key == "HbShow")            out.hbShow     = (val == "1");
        else if (key == "ItOverlayX")        out.itOverlayX = LegacyFloat(val, out.itOverlayX);
        else if (key == "ItOverlayY")        out.itOverlayY = LegacyFloat(val, out.itOverlayY);
        else if (key == "KcShow")            out.kcShow         = (val == "1");
        else if (key == "KcShowNormal")      out.kcShowNormal   = (val == "1");
        else if (key == "KcShowMagic")       out.kcShowMagic    = (val == "1");
        else if (key == "KcShowRare")        out.kcShowRare     = (val == "1");
        else if (key == "KcShowUnique")      out.kcShowUnique   = (val == "1");
        else if (key == "HbWarnNearCap")     out.hbWarnNearCap  = (val == "1");
        else if (key == "HbWarnThreshold")   { try { out.hbWarnThreshold = std::clamp(std::stoi(val), 50000, 100000); } catch (...) {} }
        else if (key == "HbShowMapGains")    out.hbShowMapGains = (val == "1");
    }
    return !f.bad();
}

bool LoadCustomPricesLegacy(const fs::path& p, PriceProvider& pp) {
    std::ifstream f(p);
    if (!f.is_open()) return false;
    auto& custom = pp.Custom();
    auto& names  = pp.CustomNames();
    auto& bases  = pp.CustomBase();
    std::string line;
    while (std::getline(f, line)) {
        auto eq = line.rfind('=');
        if (eq == std::string::npos || eq == 0) continue;
        std::string namepart = line.substr(0, eq);
        std::string val      = line.substr(eq + 1);
        auto pipe = namepart.find('|');
        std::string uname = (pipe != std::string::npos) ? namepart.substr(0, pipe) : namepart;
        std::string bname = (pipe != std::string::npos) ? namepart.substr(pipe + 1) : std::string();
        if (uname.empty()) continue;
        try {
            float exalts = LegacyFloat(val, 0.f);
            if (exalts > 0.0f) {
                const std::string key = PriceProvider::ToLower(uname);
                custom[key] = exalts;
                names[key]  = uname;
                bases[key]  = bname;
            }
        } catch (...) {}
    }
    return !f.bad();
}

} // namespace

bool SaveSettings(const fs::path& dir, const OverlaySettings& s) {
    if (dir.empty()) return false;   // no plugin root yet: the path would be the host's working directory
    json j;
    j["showItems"]         = s.showItems;
    j["visibleItemRows"]   = std::clamp(s.visibleItemRows, 1, 50);
    j["showUnpriced"]      = s.showUnpriced;
    j["showProfitPerHour"] = s.showProfitPerHour;
    j["showXpPerHour"]     = s.showXpPerHour;
    j["goldShow"]          = s.goldShow;
    j["overlayCurrency"]   = s.overlayCurrency;
    j["windowAlpha"]       = s.windowAlpha;
    j["showWindow"]        = s.showWindow;
    j["windowPosX"]        = s.windowPosX;
    j["windowPosY"]        = s.windowPosY;
    j["itShow"]            = s.itShow;
    j["itSound"]           = s.itSound;
    j["itVolume"]          = s.itVolume;
    j["itSeparate"]        = s.itSeparate;
    j["itOverlayX"]        = s.itOverlayX;
    j["itOverlayY"]        = s.itOverlayY;
    j["hbShow"]            = s.hbShow;
    j["kcShow"]            = s.kcShow;
    j["kcShowNormal"]      = s.kcShowNormal;
    j["kcShowMagic"]       = s.kcShowMagic;
    j["kcShowRare"]        = s.kcShowRare;
    j["kcShowUnique"]      = s.kcShowUnique;
    j["kcShowRogue"]       = s.kcShowRogue;
    j["hbWarnNearCap"]     = s.hbWarnNearCap;
    j["hbWarnThreshold"]   = s.hbWarnThreshold;
    j["hbShowMapGains"]    = s.hbShowMapGains;
    return ConfigFile::Write(dir / "config" / "settings.json", j);
}

StoredFile LoadSettings(const fs::path& dir, OverlaySettings& out) {
    json j;
    const StoredFile read = ConfigFile::Read(dir / "config" / "settings.json", j,
        [](const json& document) { return document.is_object(); });
    const auto legacyPath = dir / "config" / "settings.txt";
    std::error_code ec;
    const bool hasLegacy = read == StoredFile::Missing && (fs::exists(legacyPath, ec) || ec);
    if (read != StoredFile::Missing || hasLegacy) out.itSound = true;   // an earlier user; the file's value follows
    if (IsUnread(read)) return read;
    if (read != StoredFile::Missing) {
        out.showItems         = GetB(j, "showItems",         out.showItems);
        // Clamp before converting: an edited JSON number may exceed int range.
        if (auto it = j.find("visibleItemRows"); it != j.end() && it->is_number())
            out.visibleItemRows = static_cast<int>(std::clamp(it->get<double>(), 1.0, 50.0));
        out.showUnpriced      = GetB(j, "showUnpriced",      out.showUnpriced);
        out.showProfitPerHour = GetB(j, "showProfitPerHour", out.showProfitPerHour);
        out.showXpPerHour     = GetB(j, "showXpPerHour",     out.showXpPerHour);
        out.goldShow          = GetB(j, "goldShow",          out.goldShow);
        out.overlayCurrency   = std::clamp(GetI(j, "overlayCurrency", out.overlayCurrency), 0, 2);
        out.windowAlpha       = std::clamp(GetF(j, "windowAlpha", out.windowAlpha), 0.1f, 1.f);
        out.showWindow        = GetB(j, "showWindow",        out.showWindow);   // absent before 1.0.2: shown
        out.windowPosX        = GetF(j, "windowPosX",        out.windowPosX);
        out.windowPosY        = GetF(j, "windowPosY",        out.windowPosY);
        out.itShow            = GetB(j, "itShow",            out.itShow);
        out.itSound           = GetB(j, "itSound",           out.itSound);
        out.itVolume          = std::clamp(GetF(j, "itVolume", out.itVolume), 0.f, 1.f);
        out.itSeparate        = GetB(j, "itSeparate",        out.itSeparate);
        out.itOverlayX        = GetF(j, "itOverlayX",        out.itOverlayX);
        out.itOverlayY        = GetF(j, "itOverlayY",        out.itOverlayY);
        out.hbShow            = GetB(j, "hbShow",            out.hbShow);
        out.kcShow            = GetB(j, "kcShow",            out.kcShow);
        out.kcShowNormal      = GetB(j, "kcShowNormal",      out.kcShowNormal);
        out.kcShowMagic       = GetB(j, "kcShowMagic",       out.kcShowMagic);
        out.kcShowRare        = GetB(j, "kcShowRare",        out.kcShowRare);
        out.kcShowUnique      = GetB(j, "kcShowUnique",      out.kcShowUnique);
        out.kcShowRogue       = GetB(j, "kcShowRogue",       out.kcShowRogue);
        out.hbWarnNearCap     = GetB(j, "hbWarnNearCap",     out.hbWarnNearCap);
        out.hbWarnThreshold   = std::clamp(GetI(j, "hbWarnThreshold", out.hbWarnThreshold), 50000, 100000);
        out.hbShowMapGains    = GetB(j, "hbShowMapGains",    out.hbShowMapGains);
        return read;
    }
    // Not read is not missing: the defaults would be saved in its place.
    return hasLegacy && !LoadSettingsLegacy(legacyPath, out) ? StoredFile::Locked : read;
}

// custom_prices.json is an array of { "name": display name, "base": base type ("" for non-unique),
// "exalts": price in exalted orbs }.

static StoredFile ReadCustomPrices(const fs::path& dir, PriceProvider& out) {
    json arr;
    const StoredFile read = ConfigFile::Read(dir / "config" / "custom_prices.json", arr,
        [](const json& document) { return document.is_array(); });
    if (read == StoredFile::Missing) {
        const auto legacyPath = dir / "config" / "custom_prices.txt";
        std::error_code ec;
        const bool hasLegacy = fs::exists(legacyPath, ec);
        return ec || (hasLegacy && !LoadCustomPricesLegacy(legacyPath, out)) ? StoredFile::Locked : read;
    }
    if (IsUnread(read)) return read;
    for (const auto& e : arr) {
        if (!e.is_object()) continue;
        const std::string name = GetS(e, "name");
        const float exalts     = GetF(e, "exalts", 0.f);
        if (name.empty() || exalts <= 0.f) continue;
        const std::string key = PriceProvider::ToLower(name);
        out.Custom()[key]      = exalts;
        out.CustomNames()[key] = name;
        out.CustomBase()[key]  = GetS(e, "base");
    }
    return read;
}

bool SaveCustomPrices(const fs::path& dir, PriceProvider& pp) {
    if (dir.empty()) return false;
    pp.SetCustomUnsaved(true);
    if (pp.CustomFile() == StoredFile::Locked) {
        LoadCustomPrices(dir, pp);   // writes the joined list when the file can be read by now
        return !pp.CustomUnsaved();
    }
    json arr = json::array();
    for (const auto& [key, exalts] : pp.Custom()) {
        if (!std::isfinite(exalts) || exalts <= 0.f) continue;
        auto itN = pp.CustomNames().find(key);
        auto itB = pp.CustomBase().find(key);
        json e;
        e["name"]   = (itN != pp.CustomNames().end()) ? itN->second : key;
        e["base"]   = (itB != pp.CustomBase().end())  ? itB->second : std::string();
        e["exalts"] = exalts;
        arr.push_back(std::move(e));
    }
    if (!ConfigFile::Write(dir / "config" / "custom_prices.json", arr)) return false;
    pp.SetCustomFile(StoredFile::Loaded);
    pp.SetCustomUnsaved(false);
    return true;
}

void LoadCustomPrices(const fs::path& dir, PriceProvider& pp) {
    // A change that could not be written is later than the file: written now, never replaced by it.
    if (pp.CustomUnsaved() && pp.CustomFile() != StoredFile::Locked) {
        SaveCustomPrices(dir, pp);
        return;
    }
    // Read into another provider: a price deleted from the file goes, and a file that cannot be read
    // changes nothing.
    PriceProvider replacement;
    const StoredFile read = ReadCustomPrices(dir, replacement);
    if (KeepsMemory(pp.CustomFile(), read)) return;
    if (!IsUnread(read)) {
        // Prices set while the file could not be read join the ones it holds.
        if (IsUnread(pp.CustomFile())) {
            for (const auto& [key, exalts] : pp.Custom()) {
                replacement.Custom()[key]      = exalts;
                replacement.CustomNames()[key] = pp.CustomNames()[key];
                replacement.CustomBase()[key]  = pp.CustomBase()[key];
            }
        }
        pp.Custom().swap(replacement.Custom());
        pp.CustomNames().swap(replacement.CustomNames());
        pp.CustomBase().swap(replacement.CustomBase());
    }
    pp.SetCustomFile(read);
    if (pp.CustomUnsaved() && read != StoredFile::Locked) SaveCustomPrices(dir, pp);
}
