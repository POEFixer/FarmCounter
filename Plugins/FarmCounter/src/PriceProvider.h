#pragma once
// Prices in chaos: the user's custom prices first, then the host's price service (ctx()->Prices), which
// loads and refreshes the prices of the league chosen in POEFixer and caches the item icons as local PNG
// files. The plugin has no price data and no HTTP of its own.
#include "../../../POEFixer/plugin_sdk/PluginSDK.h"
#include "FarmTypes.h"
#include <string>
#include <unordered_map>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>

// The host's by-item answers for PriceProvider::LookupItem (desktop 371+), by item address and
// shown name: the backpack is read once a second on the render thread, and every answer is a
// component walk on the host.
class ItemQuoteCache {
public:
    struct Quote {
        std::string english;            // the English name the host priced the item by
        PluginSDK::PriceResult price;
    };
    static constexpr size_t kMax = 4096;

    // Once per read, before the lookups: forgets every answer when the area (its items are re-created) or
    // the price revision changed.
    void Sync(uint64_t areaCounter, uint64_t priceRevision) {
        if (areaCounter == m_area && priceRevision == m_revision && m_quotes.size() < kMax) return;
        m_area = areaCounter;
        m_revision = priceRevision;
        m_quotes.clear();
    }
    Quote* Find(uintptr_t item, const std::string& name) {
        const auto it = m_quotes.find(Key(item, name));
        return it == m_quotes.end() ? nullptr : &it->second;
    }
    void Store(uintptr_t item, const std::string& name, Quote quote) {
        if (quote.english.empty()) return;   // not read: asked again next time
        m_quotes[Key(item, name)] = std::move(quote);
    }

private:
    static std::string Key(uintptr_t item, const std::string& name) {
        std::string key = std::to_string(item);
        key += '\n';
        key += name;
        return key;
    }
    std::unordered_map<std::string, Quote> m_quotes;
    uint64_t m_area = ~0ull, m_revision = ~0ull;
};

class PriceProvider {
public:
    // iconPath: the host's local PNG, "" until it is downloaded; the next scans pick it up. pricedBy: the
    // English name LookupItem found the price under, "" when it was looked up by the shown name or is a
    // custom price.
    struct Priced { bool found = false; float chaos = 0.0f; std::string category; std::string iconPath; std::string pricedBy; };

    void SetContext(const PluginSDK::Context* ctx) { m_ctx = ctx; }

    Priced Lookup(const std::string& name) const {
        // The icon of an item with a custom price still comes from the host, when it knows the item.
        auto cit = m_custom.find(ToLower(name));
        if (cit != m_custom.end()) {
            std::string icon = m_ctx ? m_ctx->Prices.LookupPrice(name).iconPath : std::string();
            return { true, cit->second * ExaltedInChaos(), {}, std::move(icon) };
        }

        if (m_ctx) {
            auto r = m_ctx->Prices.LookupPrice(name);
            if (r.found) return { true, r.chaos, r.category, std::move(r.iconPath) };
        }
        return {};
    }

    // The price of an item the backpack holds, by its identity (desktop 371+): the host prices
    // the item's English name (its unique, unidentified-unique art or base type), so a game in
    // any language gets the same price as an English one. `name` is the name the game shows
    // (custom prices are keyed by it; a custom price on the English name counts too). On an
    // older host, or when the host could not read the item, this is Lookup(name). `cache` (when
    // given) keeps the host's answers (ItemQuoteCache); custom prices are applied afresh.
    Priced LookupItem(uintptr_t item, const std::string& name, ItemQuoteCache* cache = nullptr) const {
        if (m_custom.count(ToLower(name)) || !m_ctx || !item || !m_ctx->Prices.CanLookupByItem())
            return Lookup(name);
        ItemQuoteCache::Quote* known = cache ? cache->Find(item, name) : nullptr;
        ItemQuoteCache::Quote fresh;
        if (!known) {
            fresh.price = m_ctx->Prices.LookupPriceByItem(item, &fresh.english);
            if (fresh.english.empty()) return Lookup(name);   // the item could not be read
            if (cache) {
                cache->Store(item, name, fresh);
                known = cache->Find(item, name);
            }
        } else if (known->price.found && known->price.iconPath.empty()) {
            // The host caches icons in the background: a kept answer picks its icon up later.
            known->price.iconPath = m_ctx->Prices.LookupPrice(known->english).iconPath;
        }
        const ItemQuoteCache::Quote& q = known ? *known : fresh;
        auto cit = m_custom.find(ToLower(q.english));
        if (cit != m_custom.end()) return { true, cit->second * ExaltedInChaos(), {}, q.price.iconPath };
        if (q.price.found) return { true, q.price.chaos, q.price.category, q.price.iconPath, q.english };
        return {};   // read and unpriced: never a guess by the shown name
    }

    // What one Exalted / Divine Orb is worth in Chaos Orbs; in Path of Exile 2 an Exalted Orb is a
    // fraction of one. 0 = not known: the host has no price data (yet), nothing can be converted.
    struct Rates { float exalted = 0.f, divine = 0.f; };
    Rates CurrentRates() const {
        if (!m_ctx) return {};
        const auto known = [](float rate) { return std::isfinite(rate) && rate > 0.0001f ? rate : 0.f; };
        const PluginSDK::PriceRates rates = m_ctx->Prices.GetRates();
        return { known(rates.exaltedInChaos), known(rates.divineInChaos) };
    }

    PluginSDK::PriceStatus Status() const {
        return m_ctx ? m_ctx->Prices.GetStatus() : PluginSDK::PriceStatus{};
    }

    // The custom prices in exalts, their display names and base types. All three are keyed by
    // ToLower(display name): the lookups find no other key.
    std::unordered_map<std::string, float>&       Custom()      { return m_custom; }
    std::unordered_map<std::string, std::string>& CustomNames() { return m_customName; }
    std::unordered_map<std::string, std::string>& CustomBase()  { return m_customBase; }
    // How their file was read: unread, the maps lack what it holds.
    StoredFile CustomFile() const { return m_customFile; }
    void SetCustomFile(StoredFile file) { m_customFile = file; }
    // The maps hold a change the file does not have yet (Persistence.h).
    bool CustomUnsaved() const { return m_customUnsaved; }
    void SetCustomUnsaved(bool unsaved) { m_customUnsaved = unsaved; }

    static std::string ToLower(const std::string& s) {
        std::string r = s;
        std::transform(r.begin(), r.end(), r.begin(),
                       [](unsigned char c){ return (char)std::tolower(c); });
        return r;
    }

    // The categories whose prices are those of unique items. The host prices the name of a base type as
    // the cheapest unique on that base, so a price of these categories may be kept only for an item that
    // is unique (LootScanner::OwnsUniquePrice).
    static bool IsUniqueCategory(const std::string& category) {
        static const char* const kUnique[] = {
            "accessory", "armour", "flask", "jewel", "map", "weapon", "sanctum" };
        const std::string c = ToLower(category);
        for (const char* u : kUnique) if (c == u) return true;
        return false;
    }

private:
    // For custom prices, which are set in exalts: 1 while the rate is not known.
    float ExaltedInChaos() const {
        const float rate = CurrentRates().exalted;
        return rate > 0.f ? rate : 1.0f;
    }

    const PluginSDK::Context* m_ctx = nullptr;

    std::unordered_map<std::string, float>       m_custom;
    std::unordered_map<std::string, std::string> m_customName;
    std::unordered_map<std::string, std::string> m_customBase;
    StoredFile m_customFile = StoredFile::NotRead;
    bool m_customUnsaved = false;
};
