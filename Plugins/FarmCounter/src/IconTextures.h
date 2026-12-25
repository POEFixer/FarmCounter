#pragma once
// The D3D11 textures of the currency icons, the item icons (the host's iconPath) and the radar's
// monster icons.
#include <imgui.h>
#include <d3d11.h>
#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>
#include "AtlasReload.h"

struct IconTex { ImTextureID srv = 0; int w = 0, h = 0; bool valid = false; };

// A sub-rect of the radar atlas (Resources/radar/icons.png, 64 px grid), the sheet the host's radar draws from.
struct AtlasIcon { ImTextureID tex = 0; ImVec2 uv0{0, 0}, uv1{0, 0}; bool valid = false; };

class IconTextures {
public:
    ~IconTextures() { Release(); }
    void SetDevice(ID3D11Device* dev) { m_device = dev; }
    void LoadCurrencyIcons();
    // Loads the radar atlas whenever AtlasReload.h says so. Called once per frame and at enable, with the
    // host's game-data revision of the radar icons and a millisecond clock.
    void PumpRadarAtlas(uint64_t revision, uint64_t nowMs);
    const IconTex& Currency(int overlayCurrencyIdx) const;  // 0=ex,1=div,2=chaos
    // By rarity (0=Normal 1=Magic 2=Rare 3=Unique). Not valid while the atlas is missing, as RogueExile():
    // the callers draw colored dots then.
    const AtlasIcon& Monster(int rarity) const;
    const AtlasIcon& RogueExile() const { return m_rogue; }
    // Cached by path, misses too. A run of the history keeps the icon's full path from when it was
    // recorded; when the program's folder was moved since, the same file is taken from the current one.
    IconTex Item(const std::string& localPngPath);
    void Release();

private:
    static IconTex LoadPngFile(ID3D11Device*, const std::wstring& widePath);
    static IconTex LoadPngBytes(ID3D11Device*, const unsigned char* bytes, int len);
    bool LoadRadarAtlas();                          // true: a new atlas replaced the held one

    struct Retired { ImTextureID srv = 0; int frames = 0; };

    ID3D11Device* m_device = nullptr;
    FcAtlas::ReloadPolicy m_atlasPolicy;
    std::vector<Retired> m_retired;     // replaced atlas views, released after kRetireFrames pumps
    IconTex m_ex, m_div, m_chaos;
    IconTex m_atlas;                    // owns the view; the AtlasIcons only name it
    AtlasIcon m_monster[4];
    AtlasIcon m_rogue;
    AtlasIcon m_atlasEmpty;
    std::unordered_map<std::string, IconTex> m_items;
    std::filesystem::path m_priceIcons;                // <program>/Resources/images/prices, the host's icon cache
};
