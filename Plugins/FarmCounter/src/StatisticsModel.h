#pragma once
#include "FarmTypes.h"
#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace FarmStatistics {
inline constexpr size_t NoRun = (std::numeric_limits<size_t>::max)();
using CategoryResolver = std::function<std::string(const std::string&)>;

struct Currency {
    int kind = 0; // 0: exalted, at the rate saved with each run; 1: divine, at the current rate; 2: chaos
    double exalted = 1.0;   // the current rates in chaos; 0 = not known
    double divine = 1.0;
};
struct Filter {
    bool currentSession = false;
    int archivedSession = -1;
    int64_t since = 0;
    std::string category;
};
struct Summary {
    size_t runs = 0, completedRuns = 0, invalidValues = 0;
    int64_t seconds = 0, gold = 0, hiveblood = 0, beacons = 0;
    std::array<int64_t, 5> kills{};
    double value = 0, completedValue = 0;
    bool rated = true;   // false: a run has no rate for the currency (HasRate), so no value here is an amount of it
    double bestValue = 0, worstValue = 0;
    size_t bestRun = NoRun, worstRun = NoRun;
    double PerHour() const;
    double AverageValue() const;
    int64_t Kills() const;
    // Normal, Magic, Rare and Unique, the Rogue Exiles counted with the last.
    std::array<int64_t, 4> KillsByRarity() const;
};
struct Category {
    std::string key;
    Summary summary;
};
struct Snapshot {
    Summary summary;
    std::vector<Category> categories;
    std::vector<size_t> rows;
};
struct LootTotal {
    std::string name, iconPath;
    int64_t stack = 0;
    double chaos = 0, value = 0;
    bool rated = true;
};
struct SessionTotal {
    size_t runs = 0;
    double value = 0;
    bool rated = true;
};
enum class Sort { Date, Map, Profit, Duration, Rate, Kills, Gold };

// Whether the run's value can be told in the currency. Without a rate RunValue and everything summed from
// it are chaos amounts: good for an order, never to be shown with the currency's unit.
bool HasRate(const MapRun& run, const Currency& currency);
double RunValue(const MapRun& run, const Currency& currency);
double RunRate(const MapRun& run, const Currency& currency);
Snapshot Build(const std::vector<MapRun>& runs, int activeIndex, const Filter& filter,
               const Currency& currency, const CategoryResolver& category);
// The session that is not archived yet: the same value as Build with Filter::currentSession.
SessionTotal OpenSession(const std::vector<MapRun>& runs, const Currency& currency);
std::vector<LootTotal> AggregateLoot(const std::vector<MapRun>& runs,
                                   const std::vector<size_t>& rows, const Currency& currency);
void SortRows(std::vector<size_t>& rows, const std::vector<MapRun>& runs,
              const Currency& currency, Sort sort, bool ascending);
std::unordered_map<std::string, size_t> CountCategories(const std::vector<MapRun>& runs,
                                                      const CategoryResolver& category);
} // namespace FarmStatistics
