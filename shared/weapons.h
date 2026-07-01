#pragma once

namespace chrono_rift {

enum class WeaponId : unsigned char {
    None = 0,
    SolarCore,
    LunarBlade,
    IronHalberd,
    VenomDagger,
    Thunderstaff,
    ObsidianAxe,
    Frostbow,
    SplinterStick,
    EclipseRelic,
};

struct WeaponDefinition {
    WeaponId id {WeaponId::None};
    const char* name {"None"};
    int slot_size {0};
    int damage {0};
    bool is_artifact {false};
};

const int kWeaponDefinitionCount = 9;

const WeaponDefinition kWeaponDefinitions[kWeaponDefinitionCount] = {
    {WeaponId::SolarCore, "Solar Core", 10, 95, true},
    {WeaponId::LunarBlade, "Lunar Blade", 10, 90, true},
    {WeaponId::IronHalberd, "Iron Halberd", 7, 55, false},
    {WeaponId::VenomDagger, "Venom Dagger", 4, 30, false},
    {WeaponId::Thunderstaff, "Thunderstaff", 6, 50, false},
    {WeaponId::ObsidianAxe, "Obsidian Axe", 5, 45, false},
    {WeaponId::Frostbow, "Frostbow", 6, 48, false},
    {WeaponId::SplinterStick, "Splinter Stick", 2, 12, false},
    {WeaponId::EclipseRelic, "Eclipse Relic", 3, 0, true},
};

struct InventoryItem {
    WeaponId id {WeaponId::None};
    int owner_id {-1};
    int occupied_slots {0};
};

}
