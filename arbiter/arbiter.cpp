#include "../shared/common.h"

#include <SFML/Audio.hpp>
#include <SFML/Graphics.hpp>

#include <chrono>
#include <csignal>
#include <iostream>
#include <string>
#include <cstdio>
#include <pthread.h>
#include <sys/wait.h>


#define CLR_RESET   "\033[0m"
#define CLR_RED     "\033[31m"
#define CLR_GREEN   "\033[32m"
#define CLR_YELLOW  "\033[33m"
#define CLR_BLUE    "\033[34m"
#define CLR_MAGENTA "\033[35m"
#define CLR_CYAN    "\033[36m"
#define CLR_WHITE   "\033[37m"
#define CLR_BOLD    "\033[1m"
#define CLR_DIM     "\033[2m"

#define ARBITER_LOG(tag, color, fmt, ...) \
    fprintf(stderr, color CLR_BOLD "[ARBITER|" tag "]" CLR_RESET " " fmt "\n", ##__VA_ARGS__)

namespace chrono_rift {
namespace {

volatile sig_atomic_t g_running = 1;
volatile sig_atomic_t g_resume_asp = 0;
bool g_credits_open = false;

const float kBattleZoneTop    = 215.0f;
const float kBattleZoneBottom = 700.0f;
const float kLogPanelY        = 752.0f;
const float kLogPanelH        = 132.0f;
const float kMenuButtonX      = 520.0f;
const float kMenuButtonW      = 400.0f;
const float kMenuButtonH      = 62.0f;
const float kMenuNewGameY     = 410.0f;
const float kMenuContinueY    = 490.0f;
const float kMenuOptionsY     = 570.0f;
const float kPartyButtonX     = 460.0f;
const float kPartyButtonW     = 120.0f;
const float kPartyButtonH     = 62.0f;
const float kPartyButtonY     = 440.0f;
const float kPartyButtonGap   = 140.0f;

struct GuiSnapshot {
    GamePhase phase {GamePhase::Boot};
    int player_count {0};
    int enemy_count {0};
    int selected_party_size {0};
    int kill_count {0};
    int active_entity_id {-1};
    int p2_active_entity_id {-1};
    int controlled_player_id {0};
    int focus_player_id {0};
    int selected_enemy_id {0};
    bool input_running {false};
    bool use_interior_background {false};
    bool multiplayer_mode {false};
    int player2_controlled_id {1};
    bool asp_paused {false};
    bool ultimate_active {false};
    bool deadlock_detected {false};
    int last_stunned_entity_id {-1};
    int last_hit_actor_id {-1};
    int last_hit_target_id {-1};
    int last_hit_weapon_id {-1};
    int last_hit_damage {0};
    long long last_hit_epoch_ms {0};
    int last_ui_event {kUiEventNone};
    long long last_ui_event_epoch_ms {0};
    unsigned long long scheduler_tick {0};
    EntityRuntime players[kMaxPlayers] {};
    EntityRuntime enemies[kMaxEnemies] {};
    ArtifactRecord artifacts[kArtifactCount] {};
    WeaponDrop pending_drops[kMaxPendingDrops] {};
    char status_text[kActionLogWidth] {};
    char logs[kActionLogCapacity][kActionLogWidth] {};
    bool swap_ui_open {false};
    int swap_ui_phase {0};
    int swap_ui_cursor {0};
    int swap_ui_selected_storage_index {-1};
    bool p2_swap_ui_open {false};
    int p2_swap_ui_phase {0};
    int p2_swap_ui_cursor {0};
    int p2_swap_ui_selected_storage_index {-1};
};

struct SheetDesc {
    sf::Texture texture {};
    bool loaded {false};
    int frame_count {1};
    int frame_w {0};
    int frame_h {0};
};

struct AnimatedEnemySet {
    SheetDesc idle_front {};
    SheetDesc idle_back  {};
    SheetDesc idle_left  {};
    SheetDesc walk_front {};
    SheetDesc walk_back  {};
    SheetDesc walk_left  {};
    SheetDesc attack_front {};
    SheetDesc attack_back  {};
    SheetDesc attack_left  {};
    SheetDesc arms_up_front {};
    SheetDesc arms_up_back  {};
    SheetDesc arms_up_left  {};
    SheetDesc sing   {};
    SheetDesc hit    {};
    SheetDesc ring  {};
    SheetDesc down  {};
    SheetDesc clap_front {};
    SheetDesc clap_back  {};
};

struct AnimatedPlayerSet {
    SheetDesc idle_front {};
    SheetDesc idle_back  {};
    SheetDesc idle_left  {};
    SheetDesc walk_front {};
    SheetDesc walk_back  {};
    SheetDesc walk_left  {};
    SheetDesc run_front  {};
    SheetDesc run_back   {};
    SheetDesc run_left   {};
};

struct AssetPack {
    sf::Texture title_screen {};
    sf::Texture background {};
    sf::Texture fallback_background {};
    sf::Texture title {};
    bool title_screen_loaded {false};
    bool background_loaded {false};
    bool fallback_background_loaded {false};
    bool title_loaded      {false};
    sf::Font hud_font {};
    sf::Font title_font {};
    bool hud_font_loaded   {false};
    bool title_font_loaded {false};

    AnimatedPlayerSet player_sets[kMaxPlayers] {};
    AnimatedEnemySet  enemy_sets[kMaxEnemies]  {};
    sf::Texture       weapon_icons[kWeaponDefinitionCount] {};
    bool              weapon_icon_loaded[kWeaponDefinitionCount] {};
    SheetDesc         weapon_effects[kWeaponDefinitionCount] {};
    sf::Texture       ui_attack {};
    sf::Texture       ui_defeat {};
    sf::Texture       ui_stunned {};
    sf::Texture       ui_ultimate {};
    sf::Texture       ui_heal {};
    sf::Texture       ui_victory {};
    bool              ui_attack_loaded {false};
    bool              ui_defeat_loaded {false};
    bool              ui_stunned_loaded {false};
    bool              ui_ultimate_loaded {false};
    bool              ui_heal_loaded {false};
    bool              ui_victory_loaded {false};
};


void handle_shutdown_signal(int sig) {
    g_running = 0;
    fprintf(stderr, CLR_RED CLR_BOLD "[ARBITER|SIGNAL]" CLR_RESET " Received signal %d (shutdown) - PID %d\n", sig, getpid());
}
void handle_alarm_signal(int sig) {
    g_resume_asp = 1;
    fprintf(stderr, CLR_YELLOW CLR_BOLD "[ARBITER|SIGNAL]" CLR_RESET " Received SIGALRM (%d) - will resume ASP (PID %d)\n", sig, getpid());
}

void copy_text(char* dst, int cap, const char* src) {
    int i = 0;
    while (i + 1 < cap && src[i] != '\0') { dst[i] = src[i]; ++i; }
    dst[i] = '\0';
}

void append_log(SharedState& state, const char* text) {
    pthread_mutex_lock(&state.log_mutex);
    copy_text(state.action_log[state.action_log_head], kActionLogWidth, text);
    state.action_log_head = (state.action_log_head + 1) % kActionLogLines;
    pthread_mutex_unlock(&state.log_mutex);
}
void append_log(SharedState& state, const std::string& text) { append_log(state, text.c_str()); }

float absolute_float(float v) { return v < 0.0f ? -v : v; }
long long now_epoch_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

int first_living_player(const SharedState& state) {
    for (int i = 0; i < state.player_count; ++i)
        if (state.players[i].alive) return i;
    return -1;
}

int living_enemy_count(const SharedState& state) {
    int total = 0;
    for (int i = 0; i < state.enemy_count; ++i)
        if (state.enemies[i].alive) ++total;
    return total;
}

int count_living_entities(const SharedState& state) {
    int total = 0;
    for (int i = 0; i < state.player_count; ++i)
        if (state.players[i].alive) ++total;
    for (int i = 0; i < state.enemy_count; ++i)
        if (state.enemies[i].alive) ++total;
    return total;
}

const char* entity_name_for_state(const SharedState& state, int id) {
    if (id >= 0 && id < state.player_count) return state.players[id].debug_name;
    if (id >= state.player_count) {
        const int ei = id - state.player_count;
        if (ei >= 0 && ei < state.enemy_count) return state.enemies[ei].debug_name;
    }
    return "None";
}
const char* entity_name_for_snapshot(const GuiSnapshot& snap, int id) {
    if (id >= 0 && id < snap.player_count) return snap.players[id].debug_name;
    if (id >= snap.player_count) {
        const int ei = id - snap.player_count;
        if (ei >= 0 && ei < snap.enemy_count) return snap.enemies[ei].debug_name;
    }
    return "None";
}

void set_status_text(SharedState& state, const char* text) {
    copy_text(state.status_text, kActionLogWidth, text);
}
void set_status_text(SharedState& state, const std::string& text) { set_status_text(state, text.c_str()); }

const WeaponDefinition* weapon_definition_for(WeaponId id) {
    for (int i = 0; i < kWeaponDefinitionCount; ++i)
        if (kWeaponDefinitions[i].id == id) return &kWeaponDefinitions[i];
    return nullptr;
}

int weapon_asset_index(WeaponId id) {
    for (int i = 0; i < kWeaponDefinitionCount; ++i)
        if (kWeaponDefinitions[i].id == id) return i;
    return -1;
}

const char* weapon_icon_path(WeaponId id) {
    switch (id) {
        case WeaponId::SolarCore: return "assets/sprites/weapons/solar_core.png";
        case WeaponId::LunarBlade: return "assets/sprites/weapons/lunar_blade.png";
        case WeaponId::IronHalberd: return "assets/sprites/weapons/iron_halberd.png";
        case WeaponId::VenomDagger: return "assets/sprites/weapons/venom_dagger.png";
        case WeaponId::Thunderstaff: return "assets/sprites/weapons/thunderstaff.png";
        case WeaponId::ObsidianAxe: return "assets/sprites/weapons/obsidian_axe.png";
        case WeaponId::Frostbow: return "assets/sprites/weapons/frostbow.png";
        case WeaponId::SplinterStick: return "assets/sprites/weapons/splinter_stick.png";
        default: return "";
    }
}

const char* weapon_effect_path(WeaponId id) {
    switch (id) {
        case WeaponId::SolarCore: return "assets/effects/effect_solar_core.png";
        case WeaponId::LunarBlade: return "assets/effects/effect_lunar_blade.png";
        case WeaponId::IronHalberd: return "assets/effects/effect_iron_halberd.png";
        case WeaponId::VenomDagger: return "assets/effects/effect_venom_dagger.png";
        case WeaponId::Thunderstaff: return "assets/effects/effect_thunderstaff.png";
        case WeaponId::ObsidianAxe: return "assets/effects/effect_obsidian_axe.png";
        case WeaponId::Frostbow: return "assets/effects/effect_frostbow.png";
        case WeaponId::SplinterStick: return "assets/effects/effect_splinter_stick.png";
        default: return "";
    }
}

int artifact_index_from_weapon(WeaponId id) {
    if (id == WeaponId::SolarCore) return 0;
    if (id == WeaponId::LunarBlade) return 1;
    if (id == WeaponId::EclipseRelic) return 2;
    return -1;
}

EntityRuntime* entity_by_global_id(SharedState& state, int global_id) {
    if (global_id >= 0 && global_id < state.player_count) return &state.players[global_id];
    if (global_id >= state.player_count) {
        const int enemy_index = global_id - state.player_count;
        if (enemy_index >= 0 && enemy_index < state.enemy_count) return &state.enemies[enemy_index];
    }
    return nullptr;
}

bool inventory_contains(const EntityRuntime& entity, WeaponId id) {
    for (int i = 0; i < kInventorySlots; ++i)
        if (entity.inventory[i].id == id && entity.inventory[i].occupied_slots > 0) return true;
    return false;
}

int inventory_used_slots(const EntityRuntime& entity) {
    int used = 0;
    for (int i = 0; i < kInventorySlots; ++i)
        if (entity.inventory[i].id != WeaponId::None && entity.inventory[i].occupied_slots > 0)
            used += entity.inventory[i].occupied_slots;
    return used;
}

int first_empty_storage_index(const EntityRuntime& entity) {
    for (int i = 0; i < kStorageCapacity; ++i)
        if (entity.long_term_storage[i].id == WeaponId::None) return i;
    return -1;
}

int count_storage_items(const EntityRuntime& entity) {
    int count = 0;
    for (int i = 0; i < kStorageCapacity; ++i)
        if (entity.long_term_storage[i].id != WeaponId::None) ++count;
    return count;
}

int storage_index_for_cursor(const EntityRuntime& entity, int cursor) {
    int seen = 0;
    for (int i = 0; i < kStorageCapacity; ++i) {
        if (entity.long_term_storage[i].id != WeaponId::None) {
            if (seen == cursor) return i;
            ++seen;
        }
    }
    return -1;
}

int count_inventory_items(const EntityRuntime& entity) {
    int count = 0;
    for (int i = 0; i < kInventorySlots; ++i)
        if (entity.inventory[i].id != WeaponId::None && entity.inventory[i].occupied_slots > 0) ++count;
    return count;
}

int inventory_index_for_cursor(const EntityRuntime& entity, int cursor) {
    int seen = 0;
    for (int i = 0; i < kInventorySlots; ++i) {
        if (entity.inventory[i].id != WeaponId::None && entity.inventory[i].occupied_slots > 0) {
            if (seen == cursor) return i;
            ++seen;
        }
    }
    return -1;
}

void clear_inventory_item(InventoryItem& item) { item = InventoryItem {}; }

bool inventory_range_is_free(const EntityRuntime& entity, int start_slot, int needed_slots, int ignore_index = -1) {
    if (start_slot < 0 || needed_slots <= 0 || start_slot + needed_slots > kInventorySlots)
        return false;

    const int end_slot = start_slot + needed_slots;
    for (int i = 0; i < kInventorySlots; ++i) {
        if (i == ignore_index) continue;
        const InventoryItem& item = entity.inventory[i];
        if (item.id == WeaponId::None || item.occupied_slots <= 0) continue;

        const int item_start = i;
        const int item_end = i + item.occupied_slots;
        if (start_slot < item_end && end_slot > item_start)
            return false;
    }
    return true;
}

int find_inventory_placement(const EntityRuntime& entity, int needed_slots, int ignore_index = -1) {
    for (int start = 0; start + needed_slots <= kInventorySlots; ++start) {
        if (inventory_range_is_free(entity, start, needed_slots, ignore_index))
            return start;
    }
    return -1;
}

void sync_entity_artifacts(EntityRuntime& entity) {
    for (int i = 0; i < kArtifactCount; ++i) entity.held_artifacts[i] = false;
    if (inventory_contains(entity, WeaponId::SolarCore)) entity.held_artifacts[0] = true;
    if (inventory_contains(entity, WeaponId::LunarBlade)) entity.held_artifacts[1] = true;
    if (inventory_contains(entity, WeaponId::EclipseRelic)) entity.held_artifacts[2] = true;
}

void sync_artifact_owners(SharedState& state) {
    for (int i = 0; i < state.player_count; ++i) sync_entity_artifacts(state.players[i]);
    for (int i = 0; i < state.enemy_count; ++i) sync_entity_artifacts(state.enemies[i]);
    for (int i = 0; i < kArtifactCount; ++i) state.artifacts[i].owner_id = -1;
    for (int i = 0; i < state.player_count; ++i) {
        if (state.players[i].held_artifacts[0]) state.artifacts[0].owner_id = i;
        if (state.players[i].held_artifacts[1]) state.artifacts[1].owner_id = i;
        if (state.players[i].held_artifacts[2]) state.artifacts[2].owner_id = i;
    }
}

bool move_inventory_item_to_storage(EntityRuntime& entity, int inventory_index) {
    if (inventory_index < 0 || inventory_index >= kInventorySlots) return false;
    if (entity.inventory[inventory_index].id == WeaponId::None) return false;
    const int storage_index = first_empty_storage_index(entity);
    if (storage_index < 0) return false;
    entity.long_term_storage[storage_index] = entity.inventory[inventory_index];
    clear_inventory_item(entity.inventory[inventory_index]);
    return true;
}

bool add_weapon_to_inventory(EntityRuntime& entity, WeaponId id, int owner_id) {
    const WeaponDefinition* def = weapon_definition_for(id);
    if (def == nullptr) return false;
    const int start_index = find_inventory_placement(entity, def->slot_size);
    if (start_index < 0) return false;

    entity.inventory[start_index].id = id;
    entity.inventory[start_index].owner_id = owner_id;
    entity.inventory[start_index].occupied_slots = def->slot_size;
    return true;
}

bool add_weapon_to_storage(EntityRuntime& entity, WeaponId id, int owner_id) {
    const WeaponDefinition* def = weapon_definition_for(id);
    if (def == nullptr) return false;
    const int storage_index = first_empty_storage_index(entity);
    if (storage_index < 0) return false;
    entity.long_term_storage[storage_index].id = id;
    entity.long_term_storage[storage_index].owner_id = owner_id;
    entity.long_term_storage[storage_index].occupied_slots = def->slot_size;
    return true;
}

bool remove_weapon_from_entity(EntityRuntime& entity, WeaponId id) {
    for (int i = 0; i < kInventorySlots; ++i) {
        if (entity.inventory[i].id == id && entity.inventory[i].occupied_slots > 0) {
            clear_inventory_item(entity.inventory[i]);
            return true;
        }
    }
    for (int i = 0; i < kStorageCapacity; ++i) {
        if (entity.long_term_storage[i].id == id) {
            clear_inventory_item(entity.long_term_storage[i]);
            return true;
        }
    }
    return false;
}

void compact_inventory(EntityRuntime& entity) {
    InventoryItem temp[kInventorySlots] {};
    int write_pos = 0;
    for (int i = 0; i < kInventorySlots; ++i) {
        if (entity.inventory[i].id != WeaponId::None && entity.inventory[i].occupied_slots > 0) {
            temp[write_pos] = entity.inventory[i];
            write_pos += entity.inventory[i].occupied_slots;
        }
    }
    for (int i = 0; i < kInventorySlots; ++i) entity.inventory[i] = InventoryItem {};
    for (int i = 0; i < kInventorySlots; ++i) {
        if (temp[i].id != WeaponId::None && temp[i].occupied_slots > 0)
            entity.inventory[i] = temp[i];
    }
}

bool ensure_inventory_space(EntityRuntime& entity, int needed_slots) {
    compact_inventory(entity);
    while (find_inventory_placement(entity, needed_slots) < 0) {
        int best_index = -1;
        int best_slots = 1000;
        for (int i = 0; i < kInventorySlots; ++i) {
            if (entity.inventory[i].id == WeaponId::None || entity.inventory[i].occupied_slots <= 0) continue;
            const WeaponDefinition* def = weapon_definition_for(entity.inventory[i].id);
            if (def != nullptr && !def->is_artifact && entity.inventory[i].occupied_slots < best_slots) {
                best_slots = entity.inventory[i].occupied_slots;
                best_index = i;
            }
        }
        if (best_index < 0 || !move_inventory_item_to_storage(entity, best_index))
            return false;
    }
    return true;
}

void lock_artifact(SharedState& state, int artifact_index, int owner_id) {
    if (artifact_index < 0 || artifact_index >= kArtifactCount) return;
    // Acquires lock to safely mutate shared artifact state.
    pthread_mutex_lock(&state.artifact_mutex);
    ArtifactRecord& record = state.artifacts[artifact_index];
    record.locked = true;
    record.owner_id = owner_id;
    ARBITER_LOG("ARTIFACT", CLR_CYAN,
        "lock_artifact(%d, owner=%d) - %s locked  [artifact_mutex held]",
        artifact_index, owner_id, kArtifactNames[artifact_index]);
    pthread_mutex_unlock(&state.artifact_mutex);
}

void unlock_artifact(SharedState& state, int artifact_index) {
    if (artifact_index < 0 || artifact_index >= kArtifactCount) return;
    // Acquires lock to safely mutate shared artifact state.
    pthread_mutex_lock(&state.artifact_mutex);
    ArtifactRecord& record = state.artifacts[artifact_index];
    record.locked = false;
    record.waiting_entity_id = -1;
    ARBITER_LOG("ARTIFACT", CLR_CYAN,
        "unlock_artifact(%d) - %s unlocked  [artifact_mutex held]",
        artifact_index, kArtifactNames[artifact_index]);
    pthread_mutex_unlock(&state.artifact_mutex);
}

// Deadlock avoidance: checks for cyclic wait conditions.
bool artifact_wait_cycle_detected(const SharedState& state) {
    for (int wanted = 0; wanted < kArtifactCount; ++wanted) {
        const int waiter = state.artifacts[wanted].waiting_entity_id;
        const int owner = state.artifacts[wanted].owner_id;
        if (waiter < 0 || owner < 0 || waiter == owner) continue;

        for (int held = 0; held < kArtifactCount; ++held) {
            if (held == wanted) continue;
            if (state.artifacts[held].owner_id == waiter &&
                state.artifacts[held].waiting_entity_id == owner)
                return true;
        }
    }
    return false;
}

// Deadlock recovery: resolves cycle via resource preemption.
bool resolve_artifact_wait_cycle(SharedState& state) {
    for (int wanted = 0; wanted < kArtifactCount; ++wanted) {
        const int waiter = state.artifacts[wanted].waiting_entity_id;
        const int owner = state.artifacts[wanted].owner_id;
        if (waiter < 0 || owner < 0 || waiter == owner) continue;

        for (int held = 0; held < kArtifactCount; ++held) {
            if (held == wanted) continue;
            if (state.artifacts[held].owner_id != waiter ||
                state.artifacts[held].waiting_entity_id != owner)
                continue;

            EntityRuntime* owner_entity = entity_by_global_id(state, owner);
            EntityRuntime* waiter_entity = entity_by_global_id(state, waiter);
            if (owner_entity == nullptr || waiter_entity == nullptr)
                return false;

            const WeaponId artifact_weapons[kArtifactCount] = {
                WeaponId::SolarCore, WeaponId::LunarBlade, WeaponId::EclipseRelic
            };
            const WeaponId released = artifact_weapons[wanted];
            if (!remove_weapon_from_entity(*owner_entity, released))
                return false;
            if (!add_weapon_to_storage(*waiter_entity, released, waiter_entity->id))
                return false;

            state.artifacts[wanted].owner_id = waiter;
            state.artifacts[wanted].waiting_entity_id = -1;
            state.artifacts[held].waiting_entity_id = -1;
            unlock_artifact(state, wanted);
            unlock_artifact(state, held);
            state.deadlock_detected = true;
            append_log(state, "Arbiter broke an artifact deadlock.");
            set_status_text(state, "Deadlock resolved by arbiter.");
            sync_artifact_owners(state);
            return true;
        }
    }
    return false;
}

bool swap_in_storage_item(EntityRuntime& entity, int storage_index) {
    if (storage_index < 0 || storage_index >= kStorageCapacity) return false;
    if (entity.long_term_storage[storage_index].id == WeaponId::None) return false;
    const InventoryItem item = entity.long_term_storage[storage_index];
    if (!ensure_inventory_space(entity, item.occupied_slots)) return false;
    if (!add_weapon_to_inventory(entity, item.id, item.owner_id)) return false;
    clear_inventory_item(entity.long_term_storage[storage_index]);
    return true;
}

void apply_damage(EntityRuntime& target, int amount) {
    target.hp -= amount;
    if (target.hp < 0) target.hp = 0;
    if (target.hp == 0) {
        target.alive = false;
        target.state = EntityState::Defeated;
    }
}

void record_hit_effect(SharedState& state, int actor_id, int target_id, WeaponId weapon_id, int damage) {
    state.last_hit_actor_id = actor_id;
    state.last_hit_target_id = target_id;
    state.last_hit_weapon_id = static_cast<int>(weapon_id);
    state.last_hit_damage = damage;
    state.last_hit_epoch_ms = now_epoch_ms();
}

void record_ui_event(SharedState& state, int event_id) {
    state.last_ui_event = event_id;
    state.last_ui_event_epoch_ms = now_epoch_ms();
}

void consume_turn(EntityRuntime& actor, ActionType type) {
    actor.stamina = (type == ActionType::Skip) ? (actor.max_stamina * kSkipStaminaPercent / 100) : 0;
    if (actor.stamina < 0) actor.stamina = 0;
}

[[maybe_unused]] void set_entity_stunned(SharedState& state, int global_id) {
    EntityRuntime* entity = entity_by_global_id(state, global_id);
    if (entity == nullptr || !entity->alive) return;
    entity->stunned = true;
    entity->stun_end_epoch_ms = now_epoch_ms() + (static_cast<long long>(kStunSeconds) * 1000LL);
    entity->state = EntityState::Stunned;
    state.last_stunned_entity_id = global_id;
    state.last_stun_epoch_ms = now_epoch_ms();
    ARBITER_LOG("SIGNAL", CLR_MAGENTA,
        "Sending SIGUSR1 to PID %d to stun entity '%s' (global_id=%d) for %ds",
        entity->owner_pid, entity->debug_name, global_id, kStunSeconds);
    // Sends SIGUSR1 signal to trigger a stun effect.
    kill(entity->owner_pid, SIGUSR1);
}

void refresh_effects(SharedState& state) {
    const long long now_ms = now_epoch_ms();
    if (state.ultimate_active && now_ms >= state.ultimate_end_epoch_ms)
        state.ultimate_active = false;
}

[[maybe_unused]] int find_ready_entity(const SharedState& state) {
    const int total_entities = state.player_count + state.enemy_count;
    if (total_entities <= 0) return -1;

    for (int offset = 1; offset <= total_entities; ++offset) {
        const int candidate = (state.last_activated_entity_id + offset + total_entities) % total_entities;
        if (candidate < state.player_count) {
            const EntityRuntime& player = state.players[candidate];
            if (player.alive && !player.stunned && player.stamina >= player.max_stamina)
                return candidate;
        } else {
            const int enemy_index = candidate - state.player_count;
            const EntityRuntime& enemy = state.enemies[enemy_index];
            if (enemy.alive && !enemy.stunned && enemy.stamina >= enemy.max_stamina)
                return candidate;
        }
    }
    return -1;
}

void accumulate_stamina(SharedState& state) {
    const long long now_ms = now_epoch_ms();
    const long long delta_ms = (state.last_stamina_epoch_ms > 0)
                               ? (now_ms - state.last_stamina_epoch_ms) : 0;
    state.last_stamina_epoch_ms = now_ms;
    if (delta_ms <= 0) return;
    const float elapsed_seconds = static_cast<float>(delta_ms) / 1000.0f;

    for (int i = 0; i < state.player_count; ++i) {
        if (!state.players[i].alive || state.players[i].stunned) continue;
        if (state.active_entity_id == i || (state.multiplayer_mode && state.p2_active_entity_id == i)) continue;
        state.players[i].stamina += static_cast<int>(static_cast<float>(state.players[i].speed) * elapsed_seconds);
        if (state.players[i].stamina > state.players[i].max_stamina)
            state.players[i].stamina = state.players[i].max_stamina;
    }
    for (int i = 0; i < state.enemy_count; ++i) {
        const int global_id = state.player_count + i;
        if (!state.enemies[i].alive || state.enemies[i].stunned) continue;
        if (state.active_entity_id == global_id) continue;
        state.enemies[i].stamina += static_cast<int>(static_cast<float>(state.enemies[i].speed) * elapsed_seconds);
        if (state.enemies[i].stamina > state.enemies[i].max_stamina)
            state.enemies[i].stamina = state.enemies[i].max_stamina;
    }
}

void respawn_enemy_wave(SharedState& state) {
    const float spawn_x[kMaxEnemies] = {360.0f, 710.0f, 1020.0f, 500.0f, 850.0f, 400.0f, 780.0f, 950.0f, 600.0f};
    const float spawn_y[kMaxEnemies] = {300.0f, 320.0f, 310.0f, 290.0f, 330.0f, 305.0f, 315.0f, 295.0f, 325.0f};
    for (int i = 0; i < state.enemy_count; ++i) {
        EntityRuntime& enemy = state.enemies[i];
        enemy.hp = enemy.max_hp;
        enemy.alive = true;
        enemy.stunned = false;
        enemy.stamina = 0;
        enemy.state = EntityState::WaitingForTurn;
        enemy.anim_state = AnimState::Idle;
        enemy.anim_frame = 0;
        enemy.anim_timer = 0.0f;
        enemy.position_x = spawn_x[i % kMaxEnemies];
        enemy.position_y = spawn_y[i % kMaxEnemies];
        enemy.velocity_x = 0.0f;
        enemy.velocity_y = 0.0f;
        for (int inv = 0; inv < kInventorySlots; ++inv) clear_inventory_item(enemy.inventory[inv]);
        const WeaponId drop_id = static_cast<WeaponId>(3 + (i % 6));
        add_weapon_to_inventory(enemy, drop_id, enemy.id);
    }
    const int wave_num = (state.enemy_count > 0) ? (state.kill_count / state.enemy_count + 1) : 1;
    append_log(state, "A new wave of enemies appears! (Wave " + std::to_string(wave_num) + ")");
    set_status_text(state, "New enemy wave incoming!");
}

void update_win_conditions(SharedState& state) {
    if (state.phase != GamePhase::Running) return;
    if (state.player_count > 0 && first_living_player(state) == -1) {
        state.phase = GamePhase::Defeat;
        record_ui_event(state, kUiEventDefeat);
        append_log(state, "The party has fallen.");
    }
    if (state.kill_count >= kWinKillTarget) {
        state.phase = GamePhase::Victory;
        record_ui_event(state, kUiEventVictory);
        append_log(state, "Victory! " + std::to_string(kWinKillTarget) + " enemies defeated!");
        ARBITER_LOG("GAME", CLR_GREEN, "* VICTORY - %d/%d kills reached!", state.kill_count, kWinKillTarget);
    } else if (state.enemy_count > 0 && living_enemy_count(state) == 0) {
        ARBITER_LOG("GAME", CLR_YELLOW, "All enemies dead. Kills %d/%d - spawning next wave via shared memory...",
            state.kill_count, kWinKillTarget);
        respawn_enemy_wave(state);
    }
}

bool request_artifact_transfer(SharedState& state, EntityRuntime& actor, WeaponId artifact_id) {
    const int artifact_index = artifact_index_from_weapon(artifact_id);
    if (artifact_index < 0 || artifact_index >= kArtifactCount) return false;
    ArtifactRecord& record = state.artifacts[artifact_index];
    if (record.owner_id == actor.id) return true;
    if (record.owner_id == -1) {
        const bool placed = add_weapon_to_inventory(actor, artifact_id, actor.id) || add_weapon_to_storage(actor, artifact_id, actor.id);
        if (placed) {
            lock_artifact(state, artifact_index, actor.id);
            record.waiting_entity_id = -1;
            unlock_artifact(state, artifact_index);
        }
        return placed;
    }
    record.waiting_entity_id = actor.id;
    lock_artifact(state, artifact_index, record.owner_id);
    append_log(state, std::string(actor.debug_name) + " is waiting for " + kArtifactNames[artifact_index] + ".");
    set_status_text(state, "Artifact contention detected.");
    return false;
}

void resolve_player_action(SharedState& state, ActionRequest& action) {
    EntityRuntime* actor = entity_by_global_id(state, action.actor_id);
    EntityRuntime* target = entity_by_global_id(state, action.target_id);
    if (actor == nullptr || !actor->alive) {
        action.status = ActionStatus::Rejected;
        return;
    }

    const int damage = actor->damage;
    switch (action.type) {
        case ActionType::AttackStrike:
            if (target != nullptr && target->alive) {
                apply_damage(*target, damage);
                record_hit_effect(state, actor->id, action.target_id, WeaponId::SplinterStick, damage);
                record_ui_event(state, kUiEventAttack);
                append_log(state, std::string(actor->debug_name) + " strikes " + target->debug_name +
                           " for " + std::to_string(damage) + " damage.");
            }
            consume_turn(*actor, action.type);
            break;
        case ActionType::AttackExhaust:
            if (target != nullptr && target->alive) {
                const int drain = actor->damage;
                target->stamina -= drain;
                if (target->stamina < 0) target->stamina = 0;
                record_hit_effect(state, actor->id, action.target_id, WeaponId::Thunderstaff, drain);
                record_ui_event(state, kUiEventStunned);
                append_log(state, std::string(actor->debug_name) + " exhausts " + target->debug_name +
                           "'s stamina by " + std::to_string(drain) + ".");
            }
            consume_turn(*actor, action.type);
            break;
        case ActionType::UseWeapon: {
            const WeaponId weapon_id = static_cast<WeaponId>(action.weapon_id);
            const int artifact_index = artifact_index_from_weapon(weapon_id);
            if (artifact_index >= 0 && artifact_index < 2 && !inventory_contains(*actor, weapon_id)) {
                request_artifact_transfer(state, *actor, weapon_id);
                consume_turn(*actor, ActionType::Skip);
                break;
            }
            const WeaponDefinition* def = weapon_definition_for(weapon_id);
            if (def != nullptr && !def->is_artifact && !inventory_contains(*actor, weapon_id)) {
                append_log(state, std::string(actor->debug_name) + " reached for a weapon that is not equipped.");
                consume_turn(*actor, ActionType::Skip);
                break;
            }
            if (def != nullptr && target != nullptr && target->alive) {
                const int total_damage = actor->damage + def->damage;
                apply_damage(*target, total_damage);
                record_hit_effect(state, actor->id, action.target_id, weapon_id, total_damage);
                record_ui_event(state, kUiEventAttack);
                append_log(state, std::string(actor->debug_name) + " uses " + def->name + " on " +
                           target->debug_name + " for " + std::to_string(total_damage) + " damage.");
            }
            consume_turn(*actor, action.type);
            break;
        }
        case ActionType::SwapIn:
            if (swap_in_storage_item(*actor, action.storage_index))
                append_log(state, std::string(actor->debug_name) + " swaps in a reserve weapon.");
            else
                append_log(state, std::string(actor->debug_name) + " failed to swap inventory cleanly.");
            consume_turn(*actor, action.type);
            break;
        case ActionType::SwapOut: {
            const int inv_idx = action.storage_index;
            if (inv_idx >= 0 && inv_idx < kInventorySlots &&
                actor->inventory[inv_idx].id != WeaponId::None &&
                actor->inventory[inv_idx].occupied_slots > 0) {
                const WeaponDefinition* def = weapon_definition_for(actor->inventory[inv_idx].id);
                if (move_inventory_item_to_storage(*actor, inv_idx))
                    append_log(state, std::string(actor->debug_name) + " stows " + (def ? def->name : "weapon") + " into reserve.");
                else
                    append_log(state, std::string(actor->debug_name) + " failed to stow - reserve full.");
            } else {
                append_log(state, std::string(actor->debug_name) + " has nothing to stow at that slot.");
            }
            consume_turn(*actor, action.type);
            break;
        }
        case ActionType::Heal: {
            const int heal_amount = actor->held_artifacts[2]
                                    ? (actor->max_hp * 15 / 100)
                                    : (actor->max_hp / 10);
            actor->hp += heal_amount;
            if (actor->hp > actor->max_hp) actor->hp = actor->max_hp;
            record_ui_event(state, kUiEventHeal);
            if (actor->held_artifacts[2])
                append_log(state, std::string(actor->debug_name) + " heals (Eclipse Relic boost).");
            else
                append_log(state, std::string(actor->debug_name) + " stabilizes and heals.");
            consume_turn(*actor, action.type);
            break;
        }
        case ActionType::Skip:
            append_log(state, std::string(actor->debug_name) + " skips to recover stamina.");
            consume_turn(*actor, action.type);
            break;
        case ActionType::Ultimate:
            if (inventory_contains(*actor, WeaponId::SolarCore) && inventory_contains(*actor, WeaponId::LunarBlade)) {
                for (int i = 0; i < state.enemy_count; ++i)
                    if (state.enemies[i].alive) apply_damage(state.enemies[i], 65);
                record_hit_effect(state, actor->id, state.player_count, WeaponId::SolarCore, 65);
                record_ui_event(state, kUiEventUltimate);
                append_log(state, std::string(actor->debug_name) + " unleashes a dual-tech ultimate.");
                state.asp_paused = true;
                state.ultimate_active = true;
                state.ultimate_end_epoch_ms = now_epoch_ms() + (static_cast<long long>(kUltimatePauseSeconds) * 1000LL);
                set_status_text(state, "Ultimate active: ASP paused by signal.");
                if (state.asp_pid > 0) {
                    ARBITER_LOG("SIGNAL", CLR_RED,
                        "Sending SIGSTOP to ASP (PID %d) - freezing enemy process for %ds!",
                        state.asp_pid, kUltimatePauseSeconds);
                    // Sends SIGSTOP signal to pause the process.
                    kill(state.asp_pid, SIGSTOP);
                    ARBITER_LOG("SIGNAL", CLR_YELLOW,
                        "alarm(%d) set - SIGALRM will fire in %ds to resume ASP",
                        kUltimatePauseSeconds, kUltimatePauseSeconds);
                    alarm(kUltimatePauseSeconds);
                }
            } else {
                append_log(state, std::string(actor->debug_name) + " tried to ultimate without both artifacts.");
            }
            consume_turn(*actor, action.type);
            break;
        default:
            consume_turn(*actor, ActionType::Skip);
            break;
    }

    if (target != nullptr && !target->alive) {
        append_log(state, std::string(target->debug_name) + " falls in battle.");
        record_ui_event(state, kUiEventDefeat);
        if (target->kind == EntityKind::Enemy) {
            ++state.kill_count;
            append_log(state, "Kills: " + std::to_string(state.kill_count) + "/" + std::to_string(kWinKillTarget));
            for (int inv = 0; inv < kInventorySlots; ++inv) {
                if (target->inventory[inv].id != WeaponId::None &&
                    target->inventory[inv].occupied_slots > 0) {
                    const WeaponDefinition* def = weapon_definition_for(target->inventory[inv].id);
                    if (def != nullptr && !def->is_artifact) {
                        for (int d = 0; d < kMaxPendingDrops; ++d) {
                            if (!state.pending_drops[d].active ||
                                now_epoch_ms() - state.pending_drops[d].drop_epoch_ms > kDropVisibleMs) {
                                state.pending_drops[d].active = true;
                                state.pending_drops[d].weapon_id = target->inventory[inv].id;
                                state.pending_drops[d].recipient_id = -1;
                                state.pending_drops[d].position_x = target->position_x;
                                state.pending_drops[d].position_y = target->position_y;
                                state.pending_drops[d].drop_epoch_ms = now_epoch_ms();
                                append_log(state, std::string(def->name) + " dropped! Press P to pick up.");
                                break;
                            }
                        }
                    }
                    clear_inventory_item(target->inventory[inv]);
                }
            }
        }
    }
    action.status = ActionStatus::Resolved;
    if (state.active_entity_id == action.actor_id) {
        state.active_entity_id = -1;
        state.player_action = ActionRequest {};
    } else if (state.multiplayer_mode && state.p2_active_entity_id == action.actor_id) {
        state.p2_active_entity_id = -1;
        state.p2_action = ActionRequest {};
    }
    sync_artifact_owners(state);
    ARBITER_LOG("ACTION", CLR_CYAN,
        "Resolved player action: actor=%d type=%d -> wrote result to shared memory  [tick=%llu]",
        action.actor_id, static_cast<int>(action.type), state.scheduler_tick);
    update_win_conditions(state);
}

void resolve_enemy_action(SharedState& state, ActionRequest& action) {
    if (action.actor_id < 0 || action.actor_id >= state.enemy_count) {
        action.status = ActionStatus::Rejected;
        return;
    }
    EntityRuntime& actor = state.enemies[action.actor_id];
    EntityRuntime* target = entity_by_global_id(state, action.target_id);
    if (!actor.alive) {
        action.status = ActionStatus::Rejected;
        return;
    }

    if (action.type == ActionType::AttackStrike && target != nullptr && target->alive) {
        apply_damage(*target, actor.damage);
        record_hit_effect(state, state.player_count + actor.id, action.target_id, WeaponId::ObsidianAxe, actor.damage);
        record_ui_event(state, kUiEventAttack);
        append_log(state, std::string(actor.debug_name) + " hits " + target->debug_name +
                   " for " + std::to_string(actor.damage) + " damage.");
        if (!target->alive) {
            record_ui_event(state, kUiEventDefeat);
            append_log(state, std::string(target->debug_name) + " falls in battle.");
        }
        consume_turn(actor, action.type);
    } else {
        append_log(state, std::string(actor.debug_name) + " skips while regrouping.");
        consume_turn(actor, ActionType::Skip);
    }

    action.status = ActionStatus::Resolved;
    state.active_entity_id = -1;
    state.enemy_action = ActionRequest {};
    ARBITER_LOG("ACTION", CLR_CYAN,
        "Resolved enemy action: actor=%d type=%d -> result written to shared memory  [tick=%llu]",
        action.actor_id, static_cast<int>(action.type), state.scheduler_tick);
    update_win_conditions(state);
}

void try_activate_next_turn(SharedState& state) {
    if (state.active_entity_id == -1) {
        int next_id = -1;
        const int total_entities = state.player_count + state.enemy_count;
        if (total_entities > 0) {
            for (int offset = 1; offset <= total_entities; ++offset) {
                const int candidate = (state.last_activated_entity_id + offset + total_entities) % total_entities;
                if (state.multiplayer_mode && candidate == state.player2_controlled_id) continue;
                
                if (candidate < state.player_count) {
                    const EntityRuntime& player = state.players[candidate];
                    if (player.alive && !player.stunned && player.stamina >= player.max_stamina) {
                        next_id = candidate; break;
                    }
                } else {
                    const int enemy_index = candidate - state.player_count;
                    const EntityRuntime& enemy = state.enemies[enemy_index];
                    if (enemy.alive && !enemy.stunned && enemy.stamina >= enemy.max_stamina) {
                        next_id = candidate; break;
                    }
                }
            }
        }
        if (next_id >= 0) {
            state.active_entity_id = next_id;
            state.last_activated_entity_id = next_id;
            state.active_since_tick = state.scheduler_tick;
            state.active_since_epoch_ms = now_epoch_ms();
            if (next_id < state.player_count) {
                state.focus_player_id = next_id;
                state.controlled_player_id = next_id;
                state.players[next_id].state = EntityState::Ready;
            }
            append_log(state, std::string(entity_name_for_state(state, next_id)) + " is ready to act.");

            if (next_id < state.player_count) {
                ARBITER_LOG("SCHED", CLR_GREEN,
                    ">>> TURN GRANTED: '%s' (Player id=%d, speed=%d, stamina=%d/%d)",
                    state.players[next_id].debug_name, next_id,
                    state.players[next_id].speed,
                    state.players[next_id].stamina, state.players[next_id].max_stamina);
            } else {
                const int ei = next_id - state.player_count;
                ARBITER_LOG("SCHED", CLR_YELLOW,
                    ">>> TURN GRANTED: '%s' (Enemy id=%d, speed=%d, stamina=%d/%d)",
                    state.enemies[ei].debug_name, ei,
                    state.enemies[ei].speed,
                    state.enemies[ei].stamina, state.enemies[ei].max_stamina);
            }
        }
    }

    if (state.multiplayer_mode && state.p2_active_entity_id == -1) {
        int p2_id = state.player2_controlled_id;
        if (p2_id >= 0 && p2_id < state.player_count) {
            EntityRuntime& p2 = state.players[p2_id];
            if (p2.alive && !p2.stunned && p2.stamina >= p2.max_stamina) {
                state.p2_active_entity_id = p2_id;
                p2.state = EntityState::Ready;
                append_log(state, std::string(p2.debug_name) + " is ready to act (P2).");
                ARBITER_LOG("SCHED", CLR_GREEN, ">>> P2 TURN GRANTED: '%s' (Player id=%d)", p2.debug_name, p2_id);
            }
        }
    }
}

void advance_scheduler(SharedState& state) {
    refresh_effects(state);
    sync_artifact_owners(state);
    accumulate_stamina(state);
    try_activate_next_turn(state);
    update_win_conditions(state);
}

void resolve_pending_actions(SharedState& state) {
    if (state.active_entity_id >= 0 && state.active_entity_id < state.player_count &&
        state.player_action.status == ActionStatus::Pending) {
        ARBITER_LOG("IPC", CLR_CYAN,
            "Arbiter read player action from shared memory (HIP->Arbiter): actor=%d type=%d  [Resolving]",
            state.player_action.actor_id, static_cast<int>(state.player_action.type));
        state.player_action.status = ActionStatus::Claimed;
        resolve_player_action(state, state.player_action);
    } else if (state.p2_active_entity_id >= 0 && state.p2_active_entity_id < state.player_count &&
               state.p2_action.status == ActionStatus::Pending) {
        ARBITER_LOG("IPC", CLR_CYAN,
            "Arbiter read P2 action from shared memory (HIP->Arbiter): actor=%d type=%d  [Resolving]",
            state.p2_action.actor_id, static_cast<int>(state.p2_action.type));
        state.p2_action.status = ActionStatus::Claimed;
        resolve_player_action(state, state.p2_action);
    } else if (state.active_entity_id >= 0 && state.active_entity_id < state.player_count &&
               state.active_since_epoch_ms > 0 &&
               now_epoch_ms() > state.active_since_epoch_ms + static_cast<long long>(kPlayerTurnTimeoutSeconds) * 1000LL) {
        ActionRequest timeout_action {};
        timeout_action.type = ActionType::Skip;
        timeout_action.owner_kind = ActionOwner::Player;
        timeout_action.actor_id = state.active_entity_id;
        timeout_action.target_id = state.active_entity_id;
        timeout_action.status = ActionStatus::Claimed;
        ARBITER_LOG("SCHED", CLR_YELLOW,
            "TIMEOUT PREEMPTION: Player '%s' exceeded %ds turn limit - forced skip",
            entity_name_for_state(state, state.active_entity_id), kPlayerTurnTimeoutSeconds);
        append_log(state, "Player timeout fallback forced a skip.");
        resolve_player_action(state, timeout_action);
    } else if (state.active_entity_id >= state.player_count &&
               state.enemy_action.status == ActionStatus::Pending) {
        ARBITER_LOG("IPC", CLR_CYAN,
            "Arbiter read enemy action from shared memory (ASP->Arbiter): actor=%d type=%d  [Resolving]",
            state.enemy_action.actor_id, static_cast<int>(state.enemy_action.type));
        state.enemy_action.status = ActionStatus::Claimed;
        resolve_enemy_action(state, state.enemy_action);
    } else if (state.active_entity_id >= state.player_count &&
               state.active_since_epoch_ms > 0 &&
               now_epoch_ms() > state.active_since_epoch_ms + static_cast<long long>(kNpcTurnTimeoutSeconds) * 1000LL) {
        ActionRequest timeout_action {};
        timeout_action.type = ActionType::Skip;
        timeout_action.owner_kind = ActionOwner::Enemy;
        timeout_action.actor_id = state.active_entity_id - state.player_count;
        timeout_action.target_id = first_living_player(state);
        timeout_action.status = ActionStatus::Claimed;
        ARBITER_LOG("SCHED", CLR_YELLOW,
            "TIMEOUT PREEMPTION: Enemy '%s' exceeded %ds turn limit - forced skip",
            entity_name_for_state(state, state.active_entity_id), kNpcTurnTimeoutSeconds);
        append_log(state, "Enemy timeout fallback forced a skip.");
        resolve_enemy_action(state, timeout_action);
    }
}

void* deadlock_monitor_loop(void* raw_state) {
    SharedState* state = static_cast<SharedState*>(raw_state);
    ARBITER_LOG("THREAD", CLR_MAGENTA,
        "Deadlock monitor thread started  [TID=0x%lx, PID=%d]",
        (unsigned long)pthread_self(), getpid());
    while (g_running) {
        // Acquires mutex to synchronize shared state access.
        pthread_mutex_lock(&state->state_mutex);
        if (artifact_wait_cycle_detected(*state)) {
            ARBITER_LOG("DEADLOCK", CLR_RED,
                " Artifact deadlock detected! Resolving via arbiter...");
            resolve_artifact_wait_cycle(*state);
        }
        pthread_mutex_unlock(&state->state_mutex);
        usleep(150000);
    }
    ARBITER_LOG("THREAD", CLR_YELLOW, "Deadlock monitor thread exiting");
    return nullptr;
}

bool run_self_test_inventory() {
    EntityRuntime entity {};
    add_weapon_to_inventory(entity, WeaponId::SolarCore, 0);
    add_weapon_to_inventory(entity, WeaponId::VenomDagger, 0);
    if (!add_weapon_to_storage(entity, WeaponId::LunarBlade, 0))
        return false;
    if (find_inventory_placement(entity, 10) >= 0)
        return false;
    if (!swap_in_storage_item(entity, 0))
        return false;
    if (!inventory_contains(entity, WeaponId::LunarBlade) ||
        inventory_used_slots(entity) > kInventorySlots)
        return false;
    EntityRuntime frag {};
    frag.inventory[0]  = {WeaponId::SplinterStick, 0, 2};
    frag.inventory[5]  = {WeaponId::VenomDagger, 0, 4};
    frag.inventory[13] = {WeaponId::Frostbow, 0, 6};
    compact_inventory(frag);
    if (frag.inventory[0].id != WeaponId::SplinterStick) return false;
    if (frag.inventory[2].id != WeaponId::VenomDagger) return false;
    if (frag.inventory[6].id != WeaponId::Frostbow) return false;
    if (frag.inventory[5].id != WeaponId::None) return false;
    if (frag.inventory[13].id != WeaponId::None) return false;
    return true;
}

bool run_self_test_deadlock() {
    SharedState state {};
    initialize_shared_state_layout(state);
    state.player_count = 2;
    state.enemy_count = 0;
    state.players[0].id = 0;
    state.players[1].id = 1;
    copy_text(state.players[0].debug_name, kSpriteLabelWidth, "Crono");
    copy_text(state.players[1].debug_name, kSpriteLabelWidth, "Ayla");
    add_weapon_to_inventory(state.players[0], WeaponId::SolarCore, 0);
    add_weapon_to_inventory(state.players[1], WeaponId::LunarBlade, 1);
    state.artifacts[0].owner_id = 0;
    state.artifacts[0].waiting_entity_id = 1;
    state.artifacts[1].owner_id = 1;
    state.artifacts[1].waiting_entity_id = 0;
    state.artifacts[0].locked = true;
    state.artifacts[1].locked = true;

    if (!artifact_wait_cycle_detected(state))
        return false;
    if (!resolve_artifact_wait_cycle(state))
        return false;
    return state.deadlock_detected && state.artifacts[0].waiting_entity_id == -1 &&
           state.artifacts[1].waiting_entity_id == -1;
}

bool run_self_test_scheduler() {
    SharedState state {};
    initialize_shared_state_layout(state);
    state.player_count = 1;
    state.enemy_count = 1;
    state.phase = GamePhase::Running;
    state.players[0].id = 0;
    state.players[0].alive = true;
    state.players[0].speed = 25;
    state.players[0].max_stamina = kPlayerMaxStamina;
    state.players[0].stamina = 96;
    state.enemies[0].id = 0;
    state.enemies[0].alive = true;
    state.enemies[0].speed = 20;
    state.enemies[0].max_stamina = kEnemyMaxStamina;
    state.enemies[0].stamina = 20;
    state.last_activated_entity_id = state.player_count;
    state.last_stamina_epoch_ms = now_epoch_ms() - 1000;

    advance_scheduler(state);
    return state.active_entity_id == 0 && state.players[0].stamina >= kPlayerMaxStamina;
}

int run_self_tests() {
    const bool inventory_ok = run_self_test_inventory();
    const bool deadlock_ok = run_self_test_deadlock();
    const bool scheduler_ok = run_self_test_scheduler();

    std::cout << "[self-test] inventory: " << (inventory_ok ? "pass" : "fail") << '\n';
    std::cout << "[self-test] deadlock: " << (deadlock_ok ? "pass" : "fail") << '\n';
    std::cout << "[self-test] scheduler: " << (scheduler_ok ? "pass" : "fail") << '\n';

    return (inventory_ok && deadlock_ok && scheduler_ok) ? 0 : 1;
}



void load_texture(sf::Texture& tex, bool& flag, const char* path) {
    flag = tex.loadFromFile(path);
    if (flag) tex.setSmooth(false);
}

void load_sheet(SheetDesc& sd, const char* path, int frames, int frame_w, int frame_h) {
    sd.loaded = sd.texture.loadFromFile(path);
    if (sd.loaded) {
        sd.texture.setSmooth(false);
        sd.frame_count  = frames;
        sd.frame_w      = frame_w;
        sd.frame_h      = frame_h;
    }
}

void load_assets(AssetPack& assets) {
    load_texture(assets.title_screen, assets.title_screen_loaded, "assets/backgrounds/Titlescreen.png");
    load_texture(assets.background, assets.background_loaded,
        "assets/backgrounds/giants_claw/boss_room_map.png");
    load_texture(assets.fallback_background, assets.fallback_background_loaded,
        "assets/backgrounds/giants_claw/15_Lower_Interior_Chamber.png");
    load_texture(assets.title, assets.title_loaded, "ChronoTriggerTitle.png");
    load_texture(assets.ui_attack, assets.ui_attack_loaded, "assets/ui/attack.png");
    load_texture(assets.ui_defeat, assets.ui_defeat_loaded, "assets/ui/defeat.png");
    load_texture(assets.ui_stunned, assets.ui_stunned_loaded, "assets/ui/stunned.png");
    load_texture(assets.ui_ultimate, assets.ui_ultimate_loaded, "assets/ui/ultimate.png");
    load_texture(assets.ui_heal, assets.ui_heal_loaded, "assets/ui/heal.png");
    load_texture(assets.ui_victory, assets.ui_victory_loaded, "assets/ui/victory.png");
    assets.hud_font_loaded   = assets.hud_font.loadFromFile("assets/fonts/static/Orbitron-Bold.ttf");
    assets.title_font_loaded = assets.title_font.loadFromFile("assets/fonts/chickweed titling.ttf");

    for (int i = 0; i < kWeaponDefinitionCount; ++i) {
        const WeaponId id = kWeaponDefinitions[i].id;
        if (id == WeaponId::None) continue;
        load_texture(assets.weapon_icons[i], assets.weapon_icon_loaded[i], weapon_icon_path(id));
        load_sheet(assets.weapon_effects[i], weapon_effect_path(id), 4, 137, 72);
    }

    load_sheet(assets.player_sets[0].idle_front, "assets/sprites/players/crono/Crono__Front_.png", 1, 32, 70);
    load_sheet(assets.player_sets[0].idle_back,  "assets/sprites/players/crono/Crono__Back_.png",  1, 32, 66);
    load_sheet(assets.player_sets[0].idle_left,  "assets/sprites/players/crono/Crono__Left_.png",  1, 28, 68);
    load_sheet(assets.player_sets[0].walk_front, "assets/sprites/players/crono/Crono_-_Walk__Front_.png", 6, 43, 70);
    load_sheet(assets.player_sets[0].walk_back,  "assets/sprites/players/crono/Crono_-_Walk__Back_.png",  6, 39, 70);
    load_sheet(assets.player_sets[0].walk_left,  "assets/sprites/players/crono/Crono_-_Walk__Left_.png",  6, 47, 68);
    load_sheet(assets.player_sets[0].run_front,  "assets/sprites/players/crono/Crono_-_Run__Front_.png",  6, 43, 72);
    load_sheet(assets.player_sets[0].run_back,   "assets/sprites/players/crono/Crono_-_Run__Back_.png",   6, 43, 76);
    load_sheet(assets.player_sets[0].run_left,   "assets/sprites/players/crono/Crono_-_Run__Left_.png",   6, 59, 68);

    load_sheet(assets.player_sets[1].idle_front, "assets/sprites/players/ayla/Ayla__Front_.png", 1, 38, 72);
    load_sheet(assets.player_sets[1].idle_back,  "assets/sprites/players/ayla/Ayla__Back_.png",  1, 40, 72);
    load_sheet(assets.player_sets[1].idle_left,  "assets/sprites/players/ayla/Ayla__Left_.png",  1, 40, 72);
    load_sheet(assets.player_sets[1].walk_front, "assets/sprites/players/ayla/Ayla_-_Walk__Front_.png", 6, 36, 74);
    load_sheet(assets.player_sets[1].walk_back,  "assets/sprites/players/ayla/Ayla_-_Walk__Back_.png",  6, 36, 74);
    load_sheet(assets.player_sets[1].walk_left,  "assets/sprites/players/ayla/Ayla_-_Walk__Left_.png",  6, 44, 72);
    load_sheet(assets.player_sets[1].run_front,  "assets/sprites/players/ayla/Ayla_-_Run__Front_.png",  4, 55, 74);
    load_sheet(assets.player_sets[1].run_back,   "assets/sprites/players/ayla/Ayla_-_Run__Back_.png",   4, 59, 72);
    load_sheet(assets.player_sets[1].run_left,   "assets/sprites/players/ayla/Ayla_-_Run__Left_.png",   4, 69, 64);

    load_sheet(assets.player_sets[2].idle_front, "assets/sprites/players/frog/Frog__Front_.png", 1, 40, 56);
    load_sheet(assets.player_sets[2].idle_back,  "assets/sprites/players/frog/Frog__Back_.png",  1, 38, 56);
    load_sheet(assets.player_sets[2].idle_left,  "assets/sprites/players/frog/Frog__Left_.png",  1, 34, 56);
    load_sheet(assets.player_sets[2].walk_front, "assets/sprites/players/frog/Frog_-_Walk__Front_.png", 6, 44, 56);
    load_sheet(assets.player_sets[2].walk_back,  "assets/sprites/players/frog/Frog_-_Walk__Back_.png",  6, 40, 56);
    load_sheet(assets.player_sets[2].walk_left,  "assets/sprites/players/frog/Frog_-_Walk__Left_.png",  6, 46, 56);
    load_sheet(assets.player_sets[2].run_front,  "assets/sprites/players/frog/Frog_-_Walk__Front_.png", 6, 44, 56);
    load_sheet(assets.player_sets[2].run_back,   "assets/sprites/players/frog/Frog_-_Walk__Back_.png",  6, 40, 56);
    load_sheet(assets.player_sets[2].run_left,   "assets/sprites/players/frog/Frog_-_Walk__Left_.png",  6, 46, 56);

    load_sheet(assets.player_sets[3].idle_front, "assets/sprites/players/robo/Robo__Front_.png", 1, 56, 72);
    load_sheet(assets.player_sets[3].idle_back,  "assets/sprites/players/robo/Robo__Back_.png",  1, 56, 72);
    load_sheet(assets.player_sets[3].idle_left,  "assets/sprites/players/robo/Robo__Left_.png",  1, 52, 72);
    load_sheet(assets.player_sets[3].walk_front, "assets/sprites/players/robo/Robo_-_Walk__Front_.png", 6, 56, 72);
    load_sheet(assets.player_sets[3].walk_back,  "assets/sprites/players/robo/Robo_-_Walk__Back_.png",  6, 52, 72);
    load_sheet(assets.player_sets[3].walk_left,  "assets/sprites/players/robo/Robo_-_Walk__Left_.png",  6, 60, 70);
    load_sheet(assets.player_sets[3].run_front,  "assets/sprites/players/robo/Robo_-_Walk__Front_.png", 6, 56, 72);
    load_sheet(assets.player_sets[3].run_back,   "assets/sprites/players/robo/Robo_-_Walk__Back_.png",  6, 52, 72);
    load_sheet(assets.player_sets[3].run_left,   "assets/sprites/players/robo/Robo_-_Walk__Left_.png",  6, 60, 70);

    load_sheet(assets.enemy_sets[0].idle_front,
               "assets/sprites/enemies/proto4/Proto_4__Front_.png", 1, 60, 60);
    load_sheet(assets.enemy_sets[0].idle_back,
               "assets/sprites/enemies/proto4/Proto_4__Back_.png", 1, 64, 56);
    load_sheet(assets.enemy_sets[0].idle_left,
               "assets/sprites/enemies/proto4/Proto_4__Left_.png", 1, 54, 58);
    load_sheet(assets.enemy_sets[0].attack_front,
               "assets/sprites/enemies/proto4/Proto_4_-_Attack1.png", 1, 64, 64);
    load_sheet(assets.enemy_sets[0].attack_back,
               "assets/sprites/enemies/proto4/Proto_4_-_Attack1.png", 1, 64, 64);
    load_sheet(assets.enemy_sets[0].attack_left,
               "assets/sprites/enemies/proto4/Proto_4_-_Attack2.png", 1, 64, 62);
    load_sheet(assets.enemy_sets[0].ring,
               "assets/sprites/enemies/proto4/Proto_4_-_Walk__Front_.png", 4, 63, 62);
    load_sheet(assets.enemy_sets[0].down,
               "assets/sprites/enemies/proto4/Proto_4_-_Walk__Back_.png", 4, 67, 58);
    load_sheet(assets.enemy_sets[0].hit,
               "assets/sprites/enemies/proto4/Proto_4_-_Hit.png", 1, 60, 64);

    load_sheet(assets.enemy_sets[1].idle_front,
               "assets/sprites/enemies/nu/Nu__Front_.png", 1, 62, 62);
    load_sheet(assets.enemy_sets[1].idle_back,
               "assets/sprites/enemies/nu/Nu__Back_.png", 1, 62, 64);
    load_sheet(assets.enemy_sets[1].idle_left,
               "assets/sprites/enemies/nu/Nu__Left_.png", 1, 48, 64);
    load_sheet(assets.enemy_sets[1].attack_front,
               "assets/sprites/enemies/nu/Nu_-_Attack__Front_.png", 2, 64, 64);
    load_sheet(assets.enemy_sets[1].attack_back,
               "assets/sprites/enemies/nu/Nu_-_Attack__Back_.png", 2, 64, 64);
    load_sheet(assets.enemy_sets[1].attack_left,
               "assets/sprites/enemies/nu/Nu_-_Attack__Left_.png", 2, 60, 64);
    load_sheet(assets.enemy_sets[1].arms_up_front,
               "assets/sprites/enemies/nu/Nu_-_Up__Front_.png", 1, 62, 62);
    load_sheet(assets.enemy_sets[1].arms_up_left,
               "assets/sprites/enemies/nu/Nu_-_Up__Left_.png", 1, 48, 62);
    load_sheet(assets.enemy_sets[1].clap_front,
               "assets/sprites/enemies/nu/Nu_-_Walk__Front_.png", 4, 65, 66);
    load_sheet(assets.enemy_sets[1].clap_back,
               "assets/sprites/enemies/nu/Nu_-_Walk__Back_.png", 4, 65, 66);
    load_sheet(assets.enemy_sets[1].hit,
               "assets/sprites/enemies/nu/Nu_-_Hit.png", 1, 62, 64);

    load_sheet(assets.enemy_sets[2].idle_front,
               "assets/sprites/enemies/gato/Gato__Front_.png",  1, 118, 120);
    load_sheet(assets.enemy_sets[2].idle_back,
               "assets/sprites/enemies/gato/Gato__Back_.png",   1, 114, 116);
    load_sheet(assets.enemy_sets[2].idle_left,
               "assets/sprites/enemies/gato/Gato__Left_.png",   1,  80, 120);
    load_sheet(assets.enemy_sets[2].attack_front,
               "assets/sprites/enemies/gato/Gato_-_Attack__Front_.png", 5, 107, 144);
    load_sheet(assets.enemy_sets[2].attack_back,
               "assets/sprites/enemies/gato/Gato_-_Attack__Back_.png",  4, 107, 132);
    load_sheet(assets.enemy_sets[2].attack_left,
               "assets/sprites/enemies/gato/Gato_-_Attack__Left_.png",  8,  78, 128);
    load_sheet(assets.enemy_sets[2].arms_up_front,
               "assets/sprites/enemies/gato/Gato_-_Arms_Up__Front_.png", 2, 55, 128);
    load_sheet(assets.enemy_sets[2].arms_up_back,
               "assets/sprites/enemies/gato/Gato_-_Arms_Up__Back_.png",  2, 55, 124);
    load_sheet(assets.enemy_sets[2].arms_up_left,
               "assets/sprites/enemies/gato/Gato_-_Arms_Up__Left_.png",  1, 80, 128);
    load_sheet(assets.enemy_sets[2].sing,
               "assets/sprites/enemies/gato/Gato_-_Sing.png", 4, 115, 122);
    load_sheet(assets.enemy_sets[2].hit,
               "assets/sprites/enemies/gato/Gato_-_Hit.png",  2,  65, 118);

    load_sheet(assets.enemy_sets[0].walk_front, "assets/sprites/enemies/proto4/Proto_4_-_Walk__Front_.png", 4, 63, 62);
    load_sheet(assets.enemy_sets[0].walk_back, "assets/sprites/enemies/proto4/Proto_4_-_Walk__Back_.png", 4, 67, 58);
    load_sheet(assets.enemy_sets[0].walk_left, "assets/sprites/enemies/proto4/Proto_4_-_Walk__Left_.png", 4, 57, 60);
    load_sheet(assets.enemy_sets[1].walk_front, "assets/sprites/enemies/nu/Nu_-_Walk__Front_.png", 4, 65, 66);
    load_sheet(assets.enemy_sets[1].walk_back, "assets/sprites/enemies/nu/Nu_-_Walk__Back_.png", 4, 65, 66);
    load_sheet(assets.enemy_sets[1].walk_left, "assets/sprites/enemies/nu/Nu_-_Walk__Left_.png", 4, 59, 66);
    load_sheet(assets.enemy_sets[1].arms_up_back, "assets/sprites/enemies/nu/Nu_-_Up__Back_.png", 1, 62, 60);
    load_sheet(assets.enemy_sets[1].sing, "assets/sprites/enemies/nu/Nu_-_Scared.png", 1, 64, 54);
}


void sync_snapshot(SharedState& state, GuiSnapshot& snap) {
    pthread_mutex_lock(&state.state_mutex);
    snap.phase             = state.phase;
    snap.player_count      = state.player_count;
    snap.enemy_count       = state.enemy_count;
    snap.selected_party_size = state.selected_party_size;
    snap.kill_count        = state.kill_count;
    snap.active_entity_id  = state.active_entity_id;
    snap.p2_active_entity_id = state.p2_active_entity_id;
    snap.controlled_player_id = state.controlled_player_id;
    snap.focus_player_id   = state.focus_player_id;
    snap.selected_enemy_id = state.selected_enemy_id;
    snap.input_running     = state.input_running;
    snap.use_interior_background = state.use_interior_background;
    snap.multiplayer_mode  = state.multiplayer_mode;
    snap.player2_controlled_id = state.player2_controlled_id;
    snap.asp_paused        = state.asp_paused;
    snap.ultimate_active   = state.ultimate_active;
    snap.deadlock_detected = state.deadlock_detected;
    snap.last_stunned_entity_id = state.last_stunned_entity_id;
    snap.last_hit_actor_id = state.last_hit_actor_id;
    snap.last_hit_target_id = state.last_hit_target_id;
    snap.last_hit_weapon_id = state.last_hit_weapon_id;
    snap.last_hit_damage = state.last_hit_damage;
    snap.last_hit_epoch_ms = state.last_hit_epoch_ms;
    snap.last_ui_event = state.last_ui_event;
    snap.last_ui_event_epoch_ms = state.last_ui_event_epoch_ms;
    snap.scheduler_tick    = state.scheduler_tick;
    for (int i = 0; i < kMaxPlayers; ++i) snap.players[i] = state.players[i];
    for (int i = 0; i < kMaxEnemies; ++i) snap.enemies[i] = state.enemies[i];
    for (int i = 0; i < kArtifactCount; ++i) snap.artifacts[i] = state.artifacts[i];
    for (int i = 0; i < kMaxPendingDrops; ++i) snap.pending_drops[i] = state.pending_drops[i];
    snap.swap_ui_open       = state.swap_ui_open;
    snap.swap_ui_phase       = state.swap_ui_phase;
    snap.swap_ui_cursor      = state.swap_ui_cursor;
    snap.swap_ui_selected_storage_index = state.swap_ui_selected_storage_index;
    snap.p2_swap_ui_open       = state.p2_swap_ui_open;
    snap.p2_swap_ui_phase       = state.p2_swap_ui_phase;
    snap.p2_swap_ui_cursor      = state.p2_swap_ui_cursor;
    snap.p2_swap_ui_selected_storage_index = state.p2_swap_ui_selected_storage_index;
    copy_text(snap.status_text, kActionLogWidth, state.status_text);
    pthread_mutex_unlock(&state.state_mutex);

    pthread_mutex_lock(&state.log_mutex);
    for (int i = 0; i < kActionLogCapacity; ++i) {
        const int src = (state.action_log_head - 1 - i + kActionLogLines) % kActionLogLines;
        copy_text(snap.logs[i], kActionLogWidth, state.action_log[src]);
    }
    pthread_mutex_unlock(&state.log_mutex);
}


void set_text_style(sf::Text& t, sf::Font& f, unsigned int sz, const sf::Color& c) {
    t.setFont(f); t.setCharacterSize(sz); t.setFillColor(c);
}

void draw_panel(sf::RenderWindow& w, float x, float y, float wd, float ht, const sf::Color& fill) {
    sf::RectangleShape p(sf::Vector2f(wd, ht));
    p.setPosition(x, y);
    p.setFillColor(fill);
    p.setOutlineThickness(2.0f);
    p.setOutlineColor(sf::Color(247, 216, 143, 200));
    w.draw(p);
}

void draw_bar(sf::RenderWindow& w, float x, float y, float wd, float ht,
              int cur, int max, const sf::Color& fill) {
    sf::RectangleShape bg(sf::Vector2f(wd, ht));
    bg.setPosition(x, y);
    bg.setFillColor(sf::Color(18, 24, 38, 220));
    bg.setOutlineThickness(1.0f);
    bg.setOutlineColor(sf::Color(241, 215, 165, 180));
    w.draw(bg);
    if (max <= 0) return;
    float ratio = static_cast<float>(cur) / static_cast<float>(max);
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;
    sf::RectangleShape fg(sf::Vector2f(wd * ratio, ht));
    fg.setPosition(x, y);
    fg.setFillColor(fill);
    w.draw(fg);
}

bool point_in_rect(float px, float py, float x, float y, float w, float h) {
    return px >= x && px <= x + w && py >= y && py <= y + h;
}

void draw_menu_button(sf::RenderWindow& window, sf::Font& font, const char* text,
                      float x, float y, float w, float h, bool hovered) {
    const sf::Color fill = hovered ? sf::Color(201, 163, 85, 240) : sf::Color(27, 39, 68, 228);
    const sf::Color edge = hovered ? sf::Color(255, 236, 191, 255) : sf::Color(214, 183, 118, 210);
    sf::RectangleShape button(sf::Vector2f(w, h));
    button.setPosition(x, y);
    button.setFillColor(fill);
    button.setOutlineThickness(2.0f);
    button.setOutlineColor(edge);
    window.draw(button);

    sf::Text label; set_text_style(label, font, 24, hovered ? sf::Color(26, 20, 16) : sf::Color(248, 237, 210));
    label.setString(text);
    const sf::FloatRect bounds = label.getLocalBounds();
    label.setOrigin(bounds.left + bounds.width * 0.5f, bounds.top + bounds.height * 0.5f);
    label.setPosition(x + w * 0.5f, y + h * 0.5f - 1.0f);
    window.draw(label);
}

void draw_sheet_frame(sf::RenderWindow& window,
                      const SheetDesc& sd,
                      int frame,
                      float px, float py,
                      float scale,
                      bool mirror,
                      bool highlighted) {
    if (!sd.loaded) return;
    if (frame < 0) frame = 0;
    if (frame >= sd.frame_count) frame = sd.frame_count - 1;

    sf::IntRect rect(frame * sd.frame_w, 0, sd.frame_w, sd.frame_h);
    sf::Sprite sprite(sd.texture, rect);
    sprite.setOrigin(static_cast<float>(sd.frame_w) * 0.5f,
                     static_cast<float>(sd.frame_h) * 0.5f);
    sprite.setPosition(px, py);
    sprite.setScale(mirror ? -scale : scale, scale);

    sf::CircleShape shadow(18.0f);
    shadow.setOrigin(18.0f, 10.0f);
    shadow.setScale(1.4f, 0.4f);
    shadow.setPosition(px, py + static_cast<float>(sd.frame_h) * 0.45f * scale);
    shadow.setFillColor(sf::Color(0, 0, 0, 80));
    window.draw(shadow);

    window.draw(sprite);

    if (highlighted) {
        sf::CircleShape ring(26.0f);
        ring.setOrigin(26.0f, 26.0f);
        ring.setPosition(px, py + 8.0f);
        ring.setFillColor(sf::Color::Transparent);
        ring.setOutlineThickness(2.5f);
        ring.setOutlineColor(sf::Color(255, 231, 142, 230));
        window.draw(ring);
    }
}


void draw_enemy_sprite(sf::RenderWindow& window,
                       const EntityRuntime& e,
                       const AnimatedEnemySet& set,
                       bool highlighted) {
    const bool moving_up   = absolute_float(e.velocity_y) > absolute_float(e.velocity_x) && e.velocity_y < -1.0f;
    const bool moving_down = absolute_float(e.velocity_y) > absolute_float(e.velocity_x) && e.velocity_y >  1.0f;

    const SheetDesc* sd = nullptr;
    bool mirror = false;

    auto pick_directional = [&](const SheetDesc& front,
                                const SheetDesc& back,
                                const SheetDesc& left) {
        if (moving_up && back.loaded)        { sd = &back;  mirror = false; }
        else if (moving_down && front.loaded){ sd = &front; mirror = false; }
        else if (left.loaded)                { sd = &left;  mirror = !e.facing_left; }
        else if (front.loaded)               { sd = &front; mirror = false; }
    };

    switch (e.anim_state) {
        case AnimState::Attack:
            pick_directional(set.attack_front, set.attack_back, set.attack_left);
            break;
        case AnimState::ArmsUp:
            pick_directional(set.arms_up_front, set.arms_up_back, set.arms_up_left);
            break;
        case AnimState::Sing:
            if (set.sing.loaded) {
                sd = &set.sing; mirror = !e.facing_left;
            } else if (moving_up && set.clap_back.loaded) {
                sd = &set.clap_back;  mirror = false;
            } else if (set.clap_front.loaded) {
                sd = &set.clap_front; mirror = !e.facing_left;
            } else {
                pick_directional(set.idle_front, set.idle_back, set.idle_left);
            }
            break;
        case AnimState::Hit:
            if (set.hit.loaded) { sd = &set.hit; mirror = !e.facing_left; }
            else pick_directional(set.idle_front, set.idle_back, set.idle_left);
            break;
        case AnimState::Walk:
            if (set.walk_front.loaded || set.walk_back.loaded || set.walk_left.loaded)
                pick_directional(set.walk_front, set.walk_back, set.walk_left);
            else if (set.ring.loaded) { sd = &set.ring; mirror = !e.facing_left; }
            else pick_directional(set.idle_front, set.idle_back, set.idle_left);
            break;
        default:
            pick_directional(set.idle_front, set.idle_back, set.idle_left);
            break;
    }

    if (sd && sd->loaded && sd->frame_w == 0) {
        sf::Sprite sprite(sd->texture);
        const sf::Vector2u sz = sd->texture.getSize();
        sprite.setOrigin(static_cast<float>(sz.x) * 0.5f, static_cast<float>(sz.y) * 0.5f);
        sprite.setPosition(e.position_x, e.position_y);
        const float sc = e.airborne ? 1.45f : 1.55f;
        sprite.setScale(mirror ? -sc : sc, sc);

        sf::CircleShape shadow(20.0f);
        shadow.setOrigin(20.0f, 11.0f);
        shadow.setScale(1.4f, 0.4f);
        shadow.setPosition(e.position_x, e.position_y + 22.0f);
        shadow.setFillColor(sf::Color(0, 0, 0, 80));
        window.draw(shadow);
        window.draw(sprite);

        if (highlighted) {
            sf::CircleShape ring(26.0f);
            ring.setOrigin(26.0f, 26.0f);
            ring.setPosition(e.position_x, e.position_y + 8.0f);
            ring.setFillColor(sf::Color::Transparent);
            ring.setOutlineThickness(2.0f);
            ring.setOutlineColor(sf::Color(255, 231, 142, 220));
            window.draw(ring);
        }
        return;
    }

    if (sd == nullptr || !sd->loaded) {
        sf::CircleShape fb(28.0f);
        fb.setOrigin(28.0f, 28.0f);
        fb.setPosition(e.position_x, e.position_y);
        fb.setFillColor(highlighted ? sf::Color(255, 219, 109) : sf::Color(220, 80, 80));
        window.draw(fb);
        return;
    }

    const float sc = (e.airborne ? 1.45f : 1.55f) + (highlighted ? 0.12f : 0.0f);
    draw_sheet_frame(window, *sd, e.anim_frame, e.position_x, e.position_y, sc, mirror, highlighted);
}


void draw_player_sprite(sf::RenderWindow& window,
                        const EntityRuntime& e,
                        const AnimatedPlayerSet& textures,
                        bool highlighted) {
    const bool moving_up = absolute_float(e.velocity_y) > absolute_float(e.velocity_x) && e.velocity_y < -1.0f;
    const bool moving_down = absolute_float(e.velocity_y) > absolute_float(e.velocity_x) && e.velocity_y > 1.0f;
    const bool moving = absolute_float(e.velocity_x) > 1.0f || absolute_float(e.velocity_y) > 1.0f;
    const bool running = moving && (absolute_float(e.velocity_x) + absolute_float(e.velocity_y)) > 210.0f;

    const SheetDesc* chosen = nullptr;
    bool mirror = false;

    auto pick_directional = [&](const SheetDesc& front, const SheetDesc& back, const SheetDesc& left) {
        if (moving_up && back.loaded) { chosen = &back; mirror = false; }
        else if (moving_down && front.loaded) { chosen = &front; mirror = false; }
        else if (left.loaded) { chosen = &left; mirror = !e.facing_left; }
        else if (front.loaded) { chosen = &front; mirror = false; }
    };

    if (moving && running && (textures.run_front.loaded || textures.run_back.loaded || textures.run_left.loaded))
        pick_directional(textures.run_front, textures.run_back, textures.run_left);
    else if (moving && (textures.walk_front.loaded || textures.walk_back.loaded || textures.walk_left.loaded))
        pick_directional(textures.walk_front, textures.walk_back, textures.walk_left);
    else
        pick_directional(textures.idle_front, textures.idle_back, textures.idle_left);

    if (chosen == nullptr || !chosen->loaded) {
        sf::CircleShape fb(28.0f);
        fb.setOrigin(28.0f, 28.0f);
        fb.setPosition(e.position_x, e.position_y);
        fb.setFillColor(highlighted ? sf::Color(255, 219, 109) : sf::Color(135, 188, 255));
        window.draw(fb);
        return;
    }

    const float sc = 1.75f + (highlighted ? 0.12f : 0.0f);
    draw_sheet_frame(window, *chosen, e.anim_frame, e.position_x, e.position_y, sc, mirror, highlighted);
}


void draw_entity_card(sf::RenderWindow& window, sf::Font& font,
                      float x, float y,
                      const EntityRuntime& e, bool selected, bool enemy_card) {
    draw_panel(window, x, y, 208.0f, 74.0f,
               selected ? sf::Color(33, 47, 78, 228) : sf::Color(15, 24, 43, 205));

    sf::Text name; set_text_style(name, font, 17, sf::Color(247, 235, 205));
    name.setString(e.debug_name); name.setPosition(x + 12.0f, y + 8.0f);
    window.draw(name);

    sf::Text label; set_text_style(label, font, 12, sf::Color(194, 206, 230));
    label.setString(enemy_card ? "Enemy" : "Player");
    label.setPosition(x + 12.0f, y + 30.0f);
    window.draw(label);

    sf::Text hp_text; set_text_style(hp_text, font, 11, sf::Color(239, 203, 196));
    hp_text.setString(std::to_string(e.hp) + "/" + std::to_string(e.max_hp));
    hp_text.setPosition(x + 12.0f, y + 40.0f);
    window.draw(hp_text);

    sf::Text stamina_text; set_text_style(stamina_text, font, 11, sf::Color(198, 236, 220));
    stamina_text.setString(std::to_string(e.stamina) + "/" + std::to_string(e.max_stamina));
    stamina_text.setPosition(x + 108.0f, y + 40.0f);
    window.draw(stamina_text);

    draw_bar(window, x + 12.0f,  y + 50.0f, 84.0f, 8.0f, e.hp,      e.max_hp,      sf::Color(224, 93, 85));
    draw_bar(window, x + 108.0f, y + 50.0f, 84.0f, 8.0f, e.stamina, e.max_stamina, sf::Color(86, 220, 177));
}

void draw_inventory_panel(sf::RenderWindow& window, sf::Font& font,
                          float x, float y, float w, float h,
                          const EntityRuntime& entity, const ArtifactRecord artifacts[kArtifactCount],
                          const char* status_text,
                          const sf::Texture weapon_icons[kWeaponDefinitionCount],
                          const bool weapon_icon_loaded[kWeaponDefinitionCount]) {
    draw_panel(window, x, y, w, h, sf::Color(9, 16, 31, 190));

    sf::Text title; set_text_style(title, font, 18, sf::Color(255, 232, 166));
    title.setString("Inventory / Storage");
    title.setPosition(x + 16.0f, y + 10.0f);
    window.draw(title);

    float row_y = y + 40.0f;
    for (int i = 0; i < kInventorySlots && i < 6; ++i) {
        if (entity.inventory[i].id == WeaponId::None) continue;
        const WeaponDefinition* def = weapon_definition_for(entity.inventory[i].id);
        const int icon_index = weapon_asset_index(entity.inventory[i].id);
        if (icon_index >= 0 && weapon_icon_loaded[icon_index]) {
            sf::Sprite icon(weapon_icons[icon_index]);
            const sf::Vector2u sz = weapon_icons[icon_index].getSize();
            if (sz.x > 0 && sz.y > 0) icon.setScale(14.0f / static_cast<float>(sz.x), 14.0f / static_cast<float>(sz.y));
            icon.setPosition(x + 16.0f, row_y + 1.0f);
            window.draw(icon);
        }
        sf::Text line; set_text_style(line, font, 14, sf::Color(200, 211, 233));
        line.setString(std::string("Bag: ") + (def ? def->name : "Unknown"));
        line.setPosition(x + 36.0f, row_y);
        window.draw(line);
        row_y += 18.0f;
    }
    for (int i = 0; i < kStorageCapacity && i < 4; ++i) {
        if (entity.long_term_storage[i].id == WeaponId::None) continue;
        const WeaponDefinition* def = weapon_definition_for(entity.long_term_storage[i].id);
        const int icon_index = weapon_asset_index(entity.long_term_storage[i].id);
        if (icon_index >= 0 && weapon_icon_loaded[icon_index]) {
            sf::Sprite icon(weapon_icons[icon_index]);
            const sf::Vector2u sz = weapon_icons[icon_index].getSize();
            if (sz.x > 0 && sz.y > 0) icon.setScale(14.0f / static_cast<float>(sz.x), 14.0f / static_cast<float>(sz.y));
            icon.setPosition(x + 16.0f, row_y + 1.0f);
            window.draw(icon);
        }
        sf::Text line; set_text_style(line, font, 14, sf::Color(174, 195, 238));
        line.setString(std::string("Store: ") + (def ? def->name : "Unknown"));
        line.setPosition(x + 36.0f, row_y);
        window.draw(line);
        row_y += 18.0f;
    }

    sf::Text artifact_title; set_text_style(artifact_title, font, 16, sf::Color(255, 226, 144));
    artifact_title.setString("Artifacts");
    artifact_title.setPosition(x + 16.0f, y + h - 92.0f);
    window.draw(artifact_title);

    for (int i = 0; i < kArtifactCount; ++i) {
        sf::Text line; set_text_style(line, font, 13, sf::Color(199, 208, 224));
        const std::string owner = (artifacts[i].owner_id >= 0) ? std::to_string(artifacts[i].owner_id + 1) : "None";
        line.setString(std::string(kArtifactNames[i]) + " -> " + owner);
        line.setPosition(x + 16.0f, y + h - 68.0f + static_cast<float>(i) * 16.0f);
        window.draw(line);
    }

    sf::Text status; set_text_style(status, font, 13, sf::Color(255, 201, 135));
    status.setString(status_text);
    status.setPosition(x + 16.0f, y + h - 18.0f);
    window.draw(status);
}

void draw_swap_ui(sf::RenderWindow& window, sf::Font& font,
                  const GuiSnapshot& snap, const AssetPack& assets, bool is_p2 = false) {
    const int pid = is_p2 ? snap.player2_controlled_id : snap.controlled_player_id;
    if (pid < 0 || pid >= snap.player_count) return;
    const EntityRuntime& player = snap.players[pid];
    const int cursor_idx = is_p2 ? snap.p2_swap_ui_cursor : snap.swap_ui_cursor;

    sf::RectangleShape veil(sf::Vector2f(static_cast<float>(kScreenWidth),
                                         static_cast<float>(kScreenHeight)));
    veil.setFillColor(sf::Color(5, 8, 16, 170));
    window.draw(veil);

    const float pw = 520.0f;
    const float ph = 420.0f;
    const float px = (static_cast<float>(kScreenWidth) - pw) * 0.5f;
    const float py = (static_cast<float>(kScreenHeight) - ph) * 0.5f;
    draw_panel(window, px, py, pw, ph, sf::Color(12, 18, 34, 230));

    sf::Text title; set_text_style(title, font, 20, sf::Color(255, 232, 166));
    title.setString("Long-Term Storage  -  Swap In");
    title.setPosition(px + 20.0f, py + 12.0f);
    window.draw(title);

    const int used_slots = inventory_used_slots(player);
    sf::Text inv_info; set_text_style(inv_info, font, 14, sf::Color(174, 195, 238));
    inv_info.setString("Inventory: " + std::to_string(used_slots) + " / " +
                       std::to_string(kInventorySlots) + " slots used  (" +
                       std::to_string(kInventorySlots - used_slots) + " free)");
    inv_info.setPosition(px + 20.0f, py + 40.0f);
    window.draw(inv_info);

    sf::RectangleShape divider(sf::Vector2f(pw - 40.0f, 1.0f));
    divider.setPosition(px + 20.0f, py + 62.0f);
    divider.setFillColor(sf::Color(247, 216, 143, 100));
    window.draw(divider);

    const float header_y = py + 70.0f;
    sf::Text h_name; set_text_style(h_name, font, 13, sf::Color(255, 226, 144));
    h_name.setString("Weapon"); h_name.setPosition(px + 44.0f, header_y);
    window.draw(h_name);
    sf::Text h_slots; set_text_style(h_slots, font, 13, sf::Color(255, 226, 144));
    h_slots.setString("Slots"); h_slots.setPosition(px + 260.0f, header_y);
    window.draw(h_slots);
    sf::Text h_dmg; set_text_style(h_dmg, font, 13, sf::Color(255, 226, 144));
    h_dmg.setString("Damage"); h_dmg.setPosition(px + 330.0f, header_y);
    window.draw(h_dmg);
    sf::Text h_type; set_text_style(h_type, font, 13, sf::Color(255, 226, 144));
    h_type.setString("Type"); h_type.setPosition(px + 410.0f, header_y);
    window.draw(h_type);

    float row_y = py + 92.0f;
    int visible_index = 0;
    for (int i = 0; i < kStorageCapacity; ++i) {
        if (player.long_term_storage[i].id == WeaponId::None) continue;
        const WeaponDefinition* def = weapon_definition_for(player.long_term_storage[i].id);
        const bool selected = (visible_index == cursor_idx);

        if (selected) {
            sf::RectangleShape highlight(sf::Vector2f(pw - 30.0f, 22.0f));
            highlight.setPosition(px + 15.0f, row_y - 2.0f);
            highlight.setFillColor(sf::Color(255, 226, 144, 40));
            highlight.setOutlineThickness(1.0f);
            highlight.setOutlineColor(sf::Color(255, 226, 144, 120));
            window.draw(highlight);
        }

        const sf::Color text_color = selected ? sf::Color(255, 245, 210) : sf::Color(200, 211, 233);

        const int icon_index = weapon_asset_index(player.long_term_storage[i].id);
        if (icon_index >= 0 && assets.weapon_icon_loaded[icon_index]) {
            sf::Sprite icon(assets.weapon_icons[icon_index]);
            const sf::Vector2u sz = assets.weapon_icons[icon_index].getSize();
            if (sz.x > 0 && sz.y > 0) icon.setScale(16.0f / static_cast<float>(sz.x), 16.0f / static_cast<float>(sz.y));
            icon.setPosition(px + 22.0f, row_y + 1.0f);
            window.draw(icon);
        }

        sf::Text name_text; set_text_style(name_text, font, 14, text_color);
        name_text.setString(def ? def->name : "Unknown");
        name_text.setPosition(px + 44.0f, row_y);
        window.draw(name_text);

        sf::Text slot_text; set_text_style(slot_text, font, 14, text_color);
        slot_text.setString(std::to_string(def ? def->slot_size : 0));
        slot_text.setPosition(px + 270.0f, row_y);
        window.draw(slot_text);

        sf::Text dmg_text; set_text_style(dmg_text, font, 14, text_color);
        dmg_text.setString(std::to_string(def ? def->damage : 0));
        dmg_text.setPosition(px + 345.0f, row_y);
        window.draw(dmg_text);

        sf::Text type_text; set_text_style(type_text, font, 14,
            (def && def->is_artifact) ? sf::Color(255, 200, 100) : text_color);
        type_text.setString(def && def->is_artifact ? "Artifact" : "Weapon");
        type_text.setPosition(px + 410.0f, row_y);
        window.draw(type_text);

        if (selected && def) {
            const bool fits = (def->slot_size <= (kInventorySlots - used_slots));
            sf::Text fit_text; set_text_style(fit_text, font, 13,
                fits ? sf::Color(100, 220, 160) : sf::Color(255, 120, 100));
            fit_text.setString(fits ? "Fits in inventory" : "Not enough space - will auto-stow smallest");
            fit_text.setPosition(px + 20.0f, py + ph - 70.0f);
            window.draw(fit_text);
        }

        row_y += 24.0f;
        ++visible_index;
        if (row_y > py + ph - 100.0f) break;
    }

    if (visible_index == 0) {
        sf::Text empty; set_text_style(empty, font, 16, sf::Color(180, 180, 200));
        empty.setString("Storage is empty - nothing to swap in.");
        empty.setPosition(px + 20.0f, py + 100.0f);
        window.draw(empty);
    }

    sf::RectangleShape bot_div(sf::Vector2f(pw - 40.0f, 1.0f));
    bot_div.setPosition(px + 20.0f, py + ph - 38.0f);
    bot_div.setFillColor(sf::Color(247, 216, 143, 100));
    window.draw(bot_div);

    sf::Text hint; set_text_style(hint, font, 13, sf::Color(189, 205, 231));
    hint.setString("W/S: Navigate  |  Enter: Confirm  |  Tab/Esc: Cancel");
    hint.setPosition(px + 20.0f, py + ph - 28.0f);
    window.draw(hint);
}

const EntityRuntime* snapshot_entity_by_id(const GuiSnapshot& snap, int global_id) {
    if (global_id >= 0 && global_id < snap.player_count) return &snap.players[global_id];
    if (global_id >= snap.player_count) {
        const int enemy_index = global_id - snap.player_count;
        if (enemy_index >= 0 && enemy_index < snap.enemy_count) return &snap.enemies[enemy_index];
    }
    return nullptr;
}

void draw_hit_effect(sf::RenderWindow& window, sf::Font& font,
                     const GuiSnapshot& snap, const AssetPack& assets) {
    if (snap.last_hit_epoch_ms <= 0) return;
    const long long elapsed = now_epoch_ms() - snap.last_hit_epoch_ms;
    if (elapsed < 0 || elapsed > kHitEffectVisibleMs) return;

    const EntityRuntime* target = snapshot_entity_by_id(snap, snap.last_hit_target_id);
    if (target == nullptr) return;

    const WeaponId weapon_id = static_cast<WeaponId>(snap.last_hit_weapon_id);
    const int effect_index = weapon_asset_index(weapon_id);
    const float alpha_ratio = 1.0f - (static_cast<float>(elapsed) / static_cast<float>(kHitEffectVisibleMs));
    const sf::Uint8 alpha = static_cast<sf::Uint8>(80 + 175 * alpha_ratio);

    if (effect_index >= 0 && assets.weapon_effects[effect_index].loaded) {
        const SheetDesc& effect_sheet = assets.weapon_effects[effect_index];
        const int frame = static_cast<int>((static_cast<float>(elapsed) / static_cast<float>(kHitEffectVisibleMs)) *
                                           static_cast<float>(effect_sheet.frame_count));
        const int clamped_frame = frame >= effect_sheet.frame_count ? (effect_sheet.frame_count - 1) : frame;
        sf::IntRect rect(clamped_frame * effect_sheet.frame_w, 0, effect_sheet.frame_w, effect_sheet.frame_h);
        sf::Sprite effect(effect_sheet.texture, rect);
        effect.setOrigin(static_cast<float>(effect_sheet.frame_w) * 0.5f, static_cast<float>(effect_sheet.frame_h) * 0.5f);
        const float scale = 112.0f / static_cast<float>(effect_sheet.frame_h);
        effect.setScale(scale, scale);
        effect.setColor(sf::Color(255, 255, 255, alpha));
        effect.setPosition(target->position_x, target->position_y - 44.0f);
        window.draw(effect);
    } else {
        sf::CircleShape flash(42.0f);
        flash.setOrigin(42.0f, 42.0f);
        flash.setPosition(target->position_x, target->position_y - 36.0f);
        flash.setFillColor(sf::Color(255, 230, 150, alpha));
        window.draw(flash);
    }

    if (snap.last_hit_damage > 0) {
        sf::Text dmg; set_text_style(dmg, font, 18, sf::Color(255, 238, 172, alpha));
        dmg.setString("-" + std::to_string(snap.last_hit_damage));
        dmg.setPosition(target->position_x + 30.0f, target->position_y - 96.0f -
                        static_cast<float>(elapsed) * 0.035f);
        window.draw(dmg);
    }
}


const sf::Texture* ui_texture_for_event(const AssetPack& assets, int event_id, bool& loaded) {
    loaded = false;
    switch (event_id) {
        case kUiEventAttack: loaded = assets.ui_attack_loaded; return &assets.ui_attack;
        case kUiEventDefeat: loaded = assets.ui_defeat_loaded; return &assets.ui_defeat;
        case kUiEventStunned: loaded = assets.ui_stunned_loaded; return &assets.ui_stunned;
        case kUiEventUltimate: loaded = assets.ui_ultimate_loaded; return &assets.ui_ultimate;
        case kUiEventHeal: loaded = assets.ui_heal_loaded; return &assets.ui_heal;
        case kUiEventVictory: loaded = assets.ui_victory_loaded; return &assets.ui_victory;
        default: return nullptr;
    }
}

const char* ui_text_for_event(int event_id) {
    switch (event_id) {
        case kUiEventAttack: return "Attack";
        case kUiEventDefeat: return "Defeat";
        case kUiEventStunned: return "Stunned";
        case kUiEventUltimate: return "Ultimate";
        case kUiEventHeal: return "Heal";
        case kUiEventVictory: return "Victory";
        default: return "";
    }
}

void draw_center_ui_banner(sf::RenderWindow& window, sf::Font& font,
                           const GuiSnapshot& snap, const AssetPack& assets) {
    int event_id = snap.last_ui_event;
    long long elapsed = now_epoch_ms() - snap.last_ui_event_epoch_ms;

    if (snap.phase == GamePhase::Victory) {
        event_id = kUiEventVictory;
        elapsed = 0;
    } else if (snap.phase == GamePhase::Defeat) {
        event_id = kUiEventDefeat;
        elapsed = 0;
    } else if (snap.ultimate_active) {
        event_id = kUiEventUltimate;
        elapsed = 0;
    }

    if (event_id == kUiEventNone) return;
    if (elapsed < 0 || elapsed > kUiBannerVisibleMs) return;

    bool loaded = false;
    const sf::Texture* texture = ui_texture_for_event(assets, event_id, loaded);
    const float center_x = static_cast<float>(kScreenWidth) * 0.5f;
    const float center_y = 330.0f;
    const float alpha_ratio = 1.0f - (static_cast<float>(elapsed) / static_cast<float>(kUiBannerVisibleMs));
    const sf::Uint8 alpha = static_cast<sf::Uint8>(110 + 145 * alpha_ratio);

    if (loaded && texture != nullptr) {
        sf::Sprite banner(*texture);
        const sf::Vector2u sz = texture->getSize();
        if (sz.x > 0 && sz.y > 0) {
            const float scale_x = 420.0f / static_cast<float>(sz.x);
            const float scale_y = 150.0f / static_cast<float>(sz.y);
            const float scale = scale_x < scale_y ? scale_x : scale_y;
            banner.setScale(scale, scale);
            banner.setOrigin(static_cast<float>(sz.x) * 0.5f, static_cast<float>(sz.y) * 0.5f);
        }
        banner.setColor(sf::Color(255, 255, 255, alpha));
        banner.setPosition(center_x, center_y);
        window.draw(banner);
        return;
    }

    draw_panel(window, center_x - 210.0f, center_y - 46.0f, 420.0f, 92.0f, sf::Color(14, 20, 34, alpha));
    sf::Text text; set_text_style(text, font, 36, sf::Color(255, 232, 166, alpha));
    text.setString(ui_text_for_event(event_id));
    const sf::FloatRect bounds = text.getLocalBounds();
    text.setOrigin(bounds.left + bounds.width * 0.5f, bounds.top + bounds.height * 0.5f);
    text.setPosition(center_x, center_y);
    window.draw(text);
}

void process_event(sf::RenderWindow& window, SharedState& state, const sf::Event& event) {
    if (event.type == sf::Event::Closed) {
        pthread_mutex_lock(&state.state_mutex);
        state.quit_requested = true;
        pthread_mutex_unlock(&state.state_mutex);
        g_running = false;
        window.close();
        return;
    }
    if (g_credits_open) {
        if (event.type == sf::Event::KeyPressed && event.key.code == sf::Keyboard::Escape) {
            g_credits_open = false;
        }
        return;
    }
    if (state.phase == GamePhase::Boot && event.type == sf::Event::MouseButtonPressed &&
        event.mouseButton.button == sf::Mouse::Left) {
        const float mx = static_cast<float>(event.mouseButton.x);
        const float my = static_cast<float>(event.mouseButton.y);
        pthread_mutex_lock(&state.state_mutex);
        if (point_in_rect(mx, my, kMenuButtonX, kMenuNewGameY, kMenuButtonW, kMenuButtonH)) {
            state.phase = GamePhase::PartySetup;
            state.selected_party_size = 0;
            set_status_text(state, "Select your party size (1-4).");
        } else if (point_in_rect(mx, my, kMenuButtonX, kMenuContinueY, kMenuButtonW, kMenuButtonH)) {
            g_credits_open = true;
        } else if (point_in_rect(mx, my, kMenuButtonX, kMenuOptionsY, kMenuButtonW, kMenuButtonH)) {
            state.multiplayer_mode = !state.multiplayer_mode;
            if (state.multiplayer_mode) {
                state.player2_controlled_id = 1;
                set_status_text(state, "Multiplayer ON. P2: Arrows + I/O/P/K/L/Enter.");
            } else {
                set_status_text(state, "Multiplayer OFF. Single player mode.");
            }
        }
        pthread_mutex_unlock(&state.state_mutex);
        return;
    }
    if (state.phase == GamePhase::PartySetup && state.selected_party_size == 0 &&
        event.type == sf::Event::MouseButtonPressed &&
        event.mouseButton.button == sf::Mouse::Left) {
        const float mx = static_cast<float>(event.mouseButton.x);
        const float my = static_cast<float>(event.mouseButton.y);
        pthread_mutex_lock(&state.state_mutex);
        for (int ps = 1; ps <= kMaxPlayers; ++ps) {
            const float bx = kPartyButtonX + static_cast<float>(ps - 1) * kPartyButtonGap;
            if (point_in_rect(mx, my, bx, kPartyButtonY, kPartyButtonW, kPartyButtonH)) {
                state.selected_party_size = ps;
                set_status_text(state, "Party of " + std::to_string(ps) + " selected. Waiting for HIP & ASP...");
                ARBITER_LOG("GAME", CLR_GREEN,
                    "Player selected party size = %d", ps);
                break;
            }
        }
        pthread_mutex_unlock(&state.state_mutex);
        return;
    }
    if (event.type == sf::Event::LostFocus) {
        pthread_mutex_lock(&state.state_mutex);
        state.window_focused = false;
        state.input_up = state.input_down = state.input_left = state.input_right = state.input_running = false;
        pthread_mutex_unlock(&state.state_mutex);
        return;
    }
    if (event.type == sf::Event::GainedFocus) {
        pthread_mutex_lock(&state.state_mutex);
        state.window_focused = true;
        pthread_mutex_unlock(&state.state_mutex);
        return;
    }
    if (event.type != sf::Event::KeyPressed && event.type != sf::Event::KeyReleased) return;

    const bool pressed = (event.type == sf::Event::KeyPressed);
    pthread_mutex_lock(&state.state_mutex);

    if (state.p2_swap_ui_open && pressed) {
        const int pid = state.player2_controlled_id;
        if (pid >= 0 && pid < state.player_count) {
            const EntityRuntime& pl = state.players[pid];

            if (state.p2_swap_ui_phase == 0) {
                const int item_count = count_storage_items(pl);
                if (event.key.code == sf::Keyboard::W || event.key.code == sf::Keyboard::Up) {
                    state.p2_swap_ui_cursor--;
                    if (state.p2_swap_ui_cursor < 0) state.p2_swap_ui_cursor = item_count > 0 ? item_count - 1 : 0;
                }
                else if (event.key.code == sf::Keyboard::S || event.key.code == sf::Keyboard::Down) {
                    state.p2_swap_ui_cursor++;
                    if (state.p2_swap_ui_cursor >= item_count) state.p2_swap_ui_cursor = 0;
                }
                else if (event.key.code == sf::Keyboard::Return && item_count > 0) {
                    const int real_index = storage_index_for_cursor(pl, state.p2_swap_ui_cursor);
                    if (real_index >= 0) {
                        const WeaponDefinition* def = weapon_definition_for(pl.long_term_storage[real_index].id);
                        const int needed = def ? def->slot_size : 0;
                        const int free_slots = kInventorySlots - inventory_used_slots(pl);
                        if (needed <= free_slots) {
                            state.p2_swap_ui_selected_storage_index = real_index;
                            state.p2_swap_ui_selected_inv_index = -1;
                            state.p2_command_swap = true;
                            state.p2_swap_ui_open = false;
                            state.p2_swap_ui_phase = 0;
                            state.p2_swap_ui_cursor = 0;
                        } else {
                            state.p2_swap_ui_selected_storage_index = real_index;
                            state.p2_swap_ui_phase = 1;
                            state.p2_swap_ui_cursor = 0;
                        }
                    }
                }
                else if (event.key.code == sf::Keyboard::Backspace || event.key.code == sf::Keyboard::Escape) {
                    state.p2_swap_ui_open = false;
                    state.p2_swap_ui_phase = 0;
                    state.p2_swap_ui_cursor = 0;
                    state.p2_swap_ui_selected_storage_index = -1;
                }
            }
            else if (state.p2_swap_ui_phase == 1) {
                const int inv_count = count_inventory_items(pl);
                if (event.key.code == sf::Keyboard::W || event.key.code == sf::Keyboard::Up) {
                    state.p2_swap_ui_cursor--;
                    if (state.p2_swap_ui_cursor < 0) state.p2_swap_ui_cursor = inv_count > 0 ? inv_count - 1 : 0;
                }
                else if (event.key.code == sf::Keyboard::S || event.key.code == sf::Keyboard::Down) {
                    state.p2_swap_ui_cursor++;
                    if (state.p2_swap_ui_cursor >= inv_count) state.p2_swap_ui_cursor = 0;
                }
                else if (event.key.code == sf::Keyboard::Return && inv_count > 0) {
                    const int inv_real = inventory_index_for_cursor(pl, state.p2_swap_ui_cursor);
                    if (inv_real >= 0) {
                        state.p2_swap_ui_selected_inv_index = inv_real;
                        state.p2_command_swap = true;
                        state.p2_swap_ui_open = false;
                        state.p2_swap_ui_phase = 0;
                        state.p2_swap_ui_cursor = 0;
                    }
                }
                else if (event.key.code == sf::Keyboard::L) {
                    state.p2_swap_ui_phase = 0;
                    state.p2_swap_ui_cursor = 0;
                    state.p2_swap_ui_selected_storage_index = -1;
                }
                else if (event.key.code == sf::Keyboard::Backspace || event.key.code == sf::Keyboard::Escape) {
                    state.p2_swap_ui_open = false;
                    state.p2_swap_ui_phase = 0;
                    state.p2_swap_ui_cursor = 0;
                    state.p2_swap_ui_selected_storage_index = -1;
                    state.p2_swap_ui_selected_inv_index = -1;
                }
            }
        }
        pthread_mutex_unlock(&state.state_mutex);
        return;
    }

    if (state.swap_ui_open && pressed) {
        const int pid = state.controlled_player_id;
        if (pid >= 0 && pid < state.player_count) {
            const EntityRuntime& pl = state.players[pid];

            if (state.swap_ui_phase == 0) {
                const int item_count = count_storage_items(pl);
                if (event.key.code == sf::Keyboard::W || event.key.code == sf::Keyboard::Up) {
                    state.swap_ui_cursor--;
                    if (state.swap_ui_cursor < 0) state.swap_ui_cursor = item_count > 0 ? item_count - 1 : 0;
                }
                else if (event.key.code == sf::Keyboard::S || event.key.code == sf::Keyboard::Down) {
                    state.swap_ui_cursor++;
                    if (state.swap_ui_cursor >= item_count) state.swap_ui_cursor = 0;
                }
                else if (event.key.code == sf::Keyboard::Return && item_count > 0) {
                    const int real_index = storage_index_for_cursor(pl, state.swap_ui_cursor);
                    if (real_index >= 0) {
                        const WeaponDefinition* def = weapon_definition_for(pl.long_term_storage[real_index].id);
                        const int needed = def ? def->slot_size : 0;
                        const int free_slots = kInventorySlots - inventory_used_slots(pl);
                        if (needed <= free_slots) {
                            state.swap_ui_selected_storage_index = real_index;
                            state.swap_ui_selected_inv_index = -1;
                            state.command_swap = true;
                            state.swap_ui_open = false;
                            state.swap_ui_phase = 0;
                            state.swap_ui_cursor = 0;
                        } else {
                            state.swap_ui_selected_storage_index = real_index;
                            state.swap_ui_phase = 1;
                            state.swap_ui_cursor = 0;
                        }
                    }
                }
                else if (event.key.code == sf::Keyboard::Tab || event.key.code == sf::Keyboard::Escape) {
                    state.swap_ui_open = false;
                    state.swap_ui_phase = 0;
                    state.swap_ui_cursor = 0;
                    state.swap_ui_selected_storage_index = -1;
                }
            }
            else if (state.swap_ui_phase == 1) {
                const int inv_count = count_inventory_items(pl);
                if (event.key.code == sf::Keyboard::W || event.key.code == sf::Keyboard::Up) {
                    state.swap_ui_cursor--;
                    if (state.swap_ui_cursor < 0) state.swap_ui_cursor = inv_count > 0 ? inv_count - 1 : 0;
                }
                else if (event.key.code == sf::Keyboard::S || event.key.code == sf::Keyboard::Down) {
                    state.swap_ui_cursor++;
                    if (state.swap_ui_cursor >= inv_count) state.swap_ui_cursor = 0;
                }
                else if (event.key.code == sf::Keyboard::Return && inv_count > 0) {
                    const int inv_real = inventory_index_for_cursor(pl, state.swap_ui_cursor);
                    if (inv_real >= 0) {
                        state.swap_ui_selected_inv_index = inv_real;
                        state.command_swap = true;
                        state.swap_ui_open = false;
                        state.swap_ui_phase = 0;
                        state.swap_ui_cursor = 0;
                    }
                }
                else if (event.key.code == sf::Keyboard::Backspace) {
                    state.swap_ui_phase = 0;
                    state.swap_ui_cursor = 0;
                    state.swap_ui_selected_storage_index = -1;
                }
                else if (event.key.code == sf::Keyboard::Tab || event.key.code == sf::Keyboard::Escape) {
                    state.swap_ui_open = false;
                    state.swap_ui_phase = 0;
                    state.swap_ui_cursor = 0;
                    state.swap_ui_selected_storage_index = -1;
                    state.swap_ui_selected_inv_index = -1;
                }
            }
        }
        pthread_mutex_unlock(&state.state_mutex);
        return;
    }

    if      (event.key.code == sf::Keyboard::W) state.input_up    = pressed;
    else if (event.key.code == sf::Keyboard::S) state.input_down  = pressed;
    else if (event.key.code == sf::Keyboard::A) state.input_left  = pressed;
    else if (event.key.code == sf::Keyboard::D) state.input_right = pressed;
    else if (event.key.code == sf::Keyboard::Up)    { if (state.multiplayer_mode) state.p2_input_up    = pressed; else state.input_up    = pressed; }
    else if (event.key.code == sf::Keyboard::Down)  { if (state.multiplayer_mode) state.p2_input_down  = pressed; else state.input_down  = pressed; }
    else if (event.key.code == sf::Keyboard::Left)  { if (state.multiplayer_mode) state.p2_input_left  = pressed; else state.input_left  = pressed; }
    else if (event.key.code == sf::Keyboard::Right) { if (state.multiplayer_mode) state.p2_input_right = pressed; else state.input_right = pressed; }
    else if (event.key.code == sf::Keyboard::LShift) state.input_running = pressed;
    else if (event.key.code == sf::Keyboard::RShift) { if (state.multiplayer_mode) state.p2_input_running = pressed; else state.input_running = pressed; }
    else if (pressed && event.key.code == sf::Keyboard::Num1) state.controlled_player_id = 0;
    else if (pressed && event.key.code == sf::Keyboard::Num2 && state.player_count > 1)  state.controlled_player_id = 1;
    else if (pressed && event.key.code == sf::Keyboard::Num3 && state.player_count > 2)  state.controlled_player_id = 2;
    else if (pressed && event.key.code == sf::Keyboard::Num4 && state.player_count > 3)  state.controlled_player_id = 3;
    else if (pressed && event.key.code == sf::Keyboard::Q) state.command_attack = true;
    else if (pressed && event.key.code == sf::Keyboard::E) state.command_exhaust = true;
    else if (pressed && event.key.code == sf::Keyboard::R) state.command_weapon = true;
    else if (pressed && event.key.code == sf::Keyboard::F) state.command_heal = true;
    else if (pressed && event.key.code == sf::Keyboard::Tab) {
        state.swap_ui_open = true;
        state.swap_ui_phase = 0;
        state.swap_ui_cursor = 0;
        state.swap_ui_selected_storage_index = -1;
        state.swap_ui_selected_inv_index = -1;
    }
    else if (pressed && event.key.code == sf::Keyboard::Space) state.command_skip = true;
    else if (pressed && event.key.code == sf::Keyboard::P) state.command_pick = true;
    else if (pressed && event.key.code == sf::Keyboard::O) state.command_drop = true;
    else if (pressed && event.key.code == sf::Keyboard::G) state.command_swap_out = true;
    else if (pressed && event.key.code == sf::Keyboard::J && state.multiplayer_mode) state.p2_command_attack = true;
    else if (pressed && event.key.code == sf::Keyboard::K && state.multiplayer_mode) state.p2_command_exhaust = true;
    else if (pressed && event.key.code == sf::Keyboard::L && state.multiplayer_mode) state.p2_command_weapon = true;
    else if (pressed && event.key.code == sf::Keyboard::Semicolon && state.multiplayer_mode) state.p2_command_heal = true;
    else if (pressed && event.key.code == sf::Keyboard::Return && state.multiplayer_mode) state.p2_command_skip = true;
    else if (pressed && event.key.code == sf::Keyboard::Backspace && state.multiplayer_mode) {
        state.p2_swap_ui_open = true;
        state.p2_swap_ui_phase = 0;
        state.p2_swap_ui_cursor = 0;
        state.p2_swap_ui_selected_storage_index = -1;
        state.p2_swap_ui_selected_inv_index = -1;
    }
    else if (pressed && event.key.code == sf::Keyboard::Escape) {
        state.quit_requested = true; g_running = false; window.close();
    }

    pthread_mutex_unlock(&state.state_mutex);
}


void* render_loop(void* raw_state) {
    SharedState* state = static_cast<SharedState*>(raw_state);
    sf::RenderWindow window(sf::VideoMode(kScreenWidth, kScreenHeight),
                            "Chrono Rift Battle Room", sf::Style::Close);
    window.setVerticalSyncEnabled(true);

    AssetPack assets {};
    load_assets(assets);
    GuiSnapshot snap {};

    sf::Music bg_music;
    if (bg_music.openFromFile("assets/music/BATTLE UNDER A BROKEN SKY.wav")) {
        bg_music.setLoop(true);
        bg_music.setVolume(60.f);
        bg_music.play();
    }

    while (g_running && window.isOpen()) {
        sf::Event event {};
        while (window.pollEvent(event)) process_event(window, *state, event);

        sync_snapshot(*state, snap);
        window.clear(sf::Color(16, 21, 33));

        if (snap.phase == GamePhase::Boot) {
            if (assets.title_screen_loaded) {
                sf::Sprite menu_bg(assets.title_screen);
                const sf::Vector2u sz = assets.title_screen.getSize();
                menu_bg.setScale(static_cast<float>(kScreenWidth) / static_cast<float>(sz.x),
                                 static_cast<float>(kScreenHeight) / static_cast<float>(sz.y));
                window.draw(menu_bg);
            } else {
                sf::RectangleShape fallback(sf::Vector2f(static_cast<float>(kScreenWidth),
                                                         static_cast<float>(kScreenHeight)));
                fallback.setFillColor(sf::Color(14, 20, 32));
                window.draw(fallback);
            }

            sf::RectangleShape veil(sf::Vector2f(static_cast<float>(kScreenWidth),
                                                 static_cast<float>(kScreenHeight)));
            veil.setFillColor(sf::Color(8, 12, 20, 112));
            window.draw(veil);

            if (g_credits_open) {
                if (assets.hud_font_loaded && assets.title_font_loaded) {
                    sf::Text t; set_text_style(t, assets.title_font, 48, sf::Color(250, 232, 192));
                    t.setString("Credits");
                    t.setPosition(540.0f, 150.0f);
                    window.draw(t);

                    sf::Text c1; set_text_style(c1, assets.hud_font, 20, sf::Color(231, 220, 198));
                    c1.setString("FAST - NUCES CS-4E Semester 4. OS PROJ");
                    c1.setPosition(420.0f, 250.0f);
                    window.draw(c1);

                    sf::Text c2; set_text_style(c2, assets.hud_font, 18, sf::Color(255, 255, 255));
                    c2.setString("Muhammad Abdullah Butt (24i-0764)");
                    c2.setPosition(420.0f, 320.0f);
                    window.draw(c2);

                    sf::Text c3; set_text_style(c3, assets.hud_font, 18, sf::Color(255, 255, 255));
                    c3.setString("Abdul Ahad (24i-0714)");
                    c3.setPosition(420.0f, 370.0f);
                    window.draw(c3);

                    sf::Text c4; set_text_style(c4, assets.hud_font, 16, sf::Color(150, 150, 150));
                    c4.setString("Press ESCAPE to return");
                    c4.setPosition(520.0f, 550.0f);
                    window.draw(c4);
                }
                window.display();
                continue;
            }

            if (assets.title_font_loaded) {
                sf::Text t; set_text_style(t, assets.title_font, 56, sf::Color(250, 232, 192));
                t.setString("Chrono Rift");
                t.setPosition(468.0f, 228.0f);
                window.draw(t);
            }
            if (assets.hud_font_loaded) {
                sf::Text subtitle; set_text_style(subtitle, assets.hud_font, 18, sf::Color(231, 220, 198));
                subtitle.setString("Shared-memory battle room with manual turn control.");
                subtitle.setPosition(446.0f, 305.0f);
                window.draw(subtitle);

                const sf::Vector2i mouse = sf::Mouse::getPosition(window);
                const float mx = static_cast<float>(mouse.x);
                const float my = static_cast<float>(mouse.y);
                draw_menu_button(window, assets.hud_font, "New Game",
                                 kMenuButtonX, kMenuNewGameY, kMenuButtonW, kMenuButtonH,
                                 point_in_rect(mx, my, kMenuButtonX, kMenuNewGameY, kMenuButtonW, kMenuButtonH));
                draw_menu_button(window, assets.hud_font, "Credits",
                                 kMenuButtonX, kMenuContinueY, kMenuButtonW, kMenuButtonH,
                                 point_in_rect(mx, my, kMenuButtonX, kMenuContinueY, kMenuButtonW, kMenuButtonH));
                draw_menu_button(window, assets.hud_font,
                                 snap.multiplayer_mode ? "Multiplayer: On" : "Multiplayer: Off",
                                 kMenuButtonX, kMenuOptionsY, kMenuButtonW, kMenuButtonH,
                                 point_in_rect(mx, my, kMenuButtonX, kMenuOptionsY, kMenuButtonW, kMenuButtonH));

                sf::Text status; set_text_style(status, assets.hud_font, 15, sf::Color(248, 234, 205));
                status.setString(snap.status_text[0] != '\0' ? snap.status_text : "Select New Game or Continue.");
                status.setPosition(486.0f, 662.0f);
                window.draw(status);
            }

            window.display();
            continue;
        }

        if (snap.phase == GamePhase::PartySetup && snap.selected_party_size == 0) {
            if (assets.title_screen_loaded) {
                sf::Sprite menu_bg(assets.title_screen);
                const sf::Vector2u sz = assets.title_screen.getSize();
                menu_bg.setScale(static_cast<float>(kScreenWidth) / static_cast<float>(sz.x),
                                 static_cast<float>(kScreenHeight) / static_cast<float>(sz.y));
                window.draw(menu_bg);
            }
            sf::RectangleShape veil(sf::Vector2f(static_cast<float>(kScreenWidth),
                                                 static_cast<float>(kScreenHeight)));
            veil.setFillColor(sf::Color(8, 12, 20, 160));
            window.draw(veil);

            if (assets.hud_font_loaded) {
                sf::Text prompt; set_text_style(prompt, assets.hud_font, 28, sf::Color(255, 232, 166));
                prompt.setString("Select Party Size");
                const sf::FloatRect pb = prompt.getLocalBounds();
                prompt.setOrigin(pb.left + pb.width * 0.5f, pb.top + pb.height * 0.5f);
                prompt.setPosition(static_cast<float>(kScreenWidth) * 0.5f, 360.0f);
                window.draw(prompt);

                const sf::Vector2i mouse = sf::Mouse::getPosition(window);
                const float mx = static_cast<float>(mouse.x);
                const float my = static_cast<float>(mouse.y);
                for (int ps = 1; ps <= kMaxPlayers; ++ps) {
                    const float bx = kPartyButtonX + static_cast<float>(ps - 1) * kPartyButtonGap;
                    char label[4];
                    label[0] = '0' + static_cast<char>(ps);
                    label[1] = '\0';
                    draw_menu_button(window, assets.hud_font, label,
                                     bx, kPartyButtonY, kPartyButtonW, kPartyButtonH,
                                     point_in_rect(mx, my, bx, kPartyButtonY, kPartyButtonW, kPartyButtonH));
                }

                sf::Text hint; set_text_style(hint, assets.hud_font, 16, sf::Color(200, 211, 233));
                hint.setString("Speed = 100 / party_size.  Larger parties are slower but stronger together.");
                const sf::FloatRect hb = hint.getLocalBounds();
                hint.setOrigin(hb.left + hb.width * 0.5f, hb.top + hb.height * 0.5f);
                hint.setPosition(static_cast<float>(kScreenWidth) * 0.5f, 540.0f);
                window.draw(hint);

                sf::Text status; set_text_style(status, assets.hud_font, 15, sf::Color(248, 234, 205));
                status.setString(snap.status_text[0] != '\0' ? snap.status_text : "Choose your party size.");
                status.setPosition(486.0f, 662.0f);
                window.draw(status);
            }
            window.display();
            continue;
        }

        if (snap.phase == GamePhase::PartySetup && snap.selected_party_size > 0) {
            if (assets.title_screen_loaded) {
                sf::Sprite menu_bg(assets.title_screen);
                const sf::Vector2u sz = assets.title_screen.getSize();
                menu_bg.setScale(static_cast<float>(kScreenWidth) / static_cast<float>(sz.x),
                                 static_cast<float>(kScreenHeight) / static_cast<float>(sz.y));
                window.draw(menu_bg);
            }
            sf::RectangleShape veil(sf::Vector2f(static_cast<float>(kScreenWidth),
                                                 static_cast<float>(kScreenHeight)));
            veil.setFillColor(sf::Color(8, 12, 20, 180));
            window.draw(veil);

            if (assets.hud_font_loaded) {
                sf::Text msg; set_text_style(msg, assets.hud_font, 24, sf::Color(255, 232, 166));
                msg.setString("Party of " + std::to_string(snap.selected_party_size) +
                              " - Waiting for HIP & ASP to connect...");
                const sf::FloatRect mb = msg.getLocalBounds();
                msg.setOrigin(mb.left + mb.width * 0.5f, mb.top + mb.height * 0.5f);
                msg.setPosition(static_cast<float>(kScreenWidth) * 0.5f, 430.0f);
                window.draw(msg);
            }
            window.display();
            continue;
        }

        if (assets.background_loaded || assets.fallback_background_loaded) {
            const sf::Texture& bg_texture = snap.use_interior_background ?
                (assets.fallback_background_loaded ? assets.fallback_background : assets.background) :
                (assets.background_loaded ? assets.background : assets.fallback_background);
            sf::Sprite bg(bg_texture);
            const sf::Vector2u sz = bg_texture.getSize();
            bg.setScale(static_cast<float>(kScreenWidth)  / static_cast<float>(sz.x),
                        static_cast<float>(kScreenHeight) / static_cast<float>(sz.y));
            window.draw(bg);
        } else {
            sf::RectangleShape fb(sf::Vector2f(static_cast<float>(kScreenWidth),
                                               static_cast<float>(kScreenHeight)));
            fb.setFillColor(sf::Color(35, 43, 57));
            window.draw(fb);
        }

        sf::RectangleShape overlay(sf::Vector2f(static_cast<float>(kScreenWidth),
                                                static_cast<float>(kScreenHeight)));
        overlay.setFillColor(sf::Color(7, 12, 24, 128));
        window.draw(overlay);

        draw_panel(window, 24.0f, 20.0f, 1392.0f, 96.0f, sf::Color(9, 16, 31, 190));

        if (assets.title_loaded) {
            sf::Sprite ts(assets.title);
            ts.setPosition(48.0f, 28.0f); ts.setScale(0.18f, 0.18f);
            window.draw(ts);
        } else if (assets.title_font_loaded) {
            sf::Text t; set_text_style(t, assets.title_font, 36, sf::Color(255, 234, 173));
            t.setString("Chrono Rift"); t.setPosition(48.0f, 40.0f);
            window.draw(t);
        }

        if (assets.hud_font_loaded) {
            sf::Text sub; set_text_style(sub, assets.hud_font, 20, sf::Color(214, 224, 243));
            sub.setString(snap.multiplayer_mode ?
                "P1: WASD+Q/E/R/F/Tab/Space/G | P2: Arrows+J attack|K stun|L weapon|; heal|Enter skip|Bksp swap" :
                "WASD | Q strike | E stun | R weapon | F heal | Tab in | G out | Space skip");
            sub.setPosition(snap.multiplayer_mode ? 310.0f : 400.0f, 36.0f); window.draw(sub);

            sf::Text turn; set_text_style(turn, assets.hud_font, 18, sf::Color(255, 226, 144));
            std::string turn_text = "Active: " + std::string(entity_name_for_snapshot(snap, snap.active_entity_id));
            if (snap.multiplayer_mode && snap.p2_active_entity_id >= 0) {
                turn_text += " | P2 Active: " + std::string(entity_name_for_snapshot(snap, snap.p2_active_entity_id));
            }
            turn.setString(turn_text);
            turn.setPosition(400.0f, 64.0f); window.draw(turn);

            sf::Text misc; set_text_style(misc, assets.hud_font, 16, sf::Color(189, 205, 231));
            misc.setString("Tick " + std::to_string(snap.scheduler_tick) +
                           " | P1: " + std::to_string(snap.controlled_player_id + 1) +
                           (snap.multiplayer_mode ? " | P2: " + std::to_string(snap.player2_controlled_id + 1) : "") +
                           (snap.asp_paused ? " | ASP Paused" : ""));
            misc.setPosition(400.0f, 86.0f); window.draw(misc);

            for (int i = 0; i < snap.player_count; ++i) {
                const float cx = 40.0f + static_cast<float>(i) * 218.0f;
                draw_entity_card(window, assets.hud_font, cx, 130.0f,
                                 snap.players[i], snap.focus_player_id == i, false);
            }
            for (int i = 0; i < snap.enemy_count; ++i) {
                const float cx = 760.0f + static_cast<float>(i) * 218.0f;
                draw_entity_card(window, assets.hud_font, cx, 130.0f,
                                 snap.enemies[i],
                                 snap.active_entity_id == (snap.player_count + i), true);
            }

            if (snap.controlled_player_id >= 0 && snap.controlled_player_id < snap.player_count) {
                draw_inventory_panel(window, assets.hud_font,
                                     1080.0f, 228.0f, 336.0f, 300.0f,
                                     snap.players[snap.controlled_player_id],
                                     snap.artifacts,
                                     snap.status_text,
                                     assets.weapon_icons,
                                     assets.weapon_icon_loaded);
            }

            draw_panel(window, 24.0f, kLogPanelY, 1392.0f, kLogPanelH, sf::Color(9, 16, 31, 185));

            sf::Text logt; set_text_style(logt, assets.hud_font, 18, sf::Color(255, 232, 166));
            logt.setString("Action Log"); logt.setPosition(44.0f, kLogPanelY + 10.0f);
            window.draw(logt);

            for (int i = 0; i < kActionLogCapacity; ++i) {
                sf::Text ll; set_text_style(ll, assets.hud_font, 14, sf::Color(200, 211, 233));
                ll.setString(snap.logs[i]);
                ll.setPosition(44.0f, kLogPanelY + 36.0f + static_cast<float>(i) * 16.0f);
                window.draw(ll);
            }

            if (snap.ultimate_active || snap.deadlock_detected) {
                draw_panel(window, 470.0f, 244.0f, 520.0f, 70.0f, sf::Color(23, 14, 30, 210));
                sf::Text overlay_text; set_text_style(overlay_text, assets.hud_font, 18, sf::Color(255, 231, 142));
                std::string msg = snap.status_text;
                if (snap.ultimate_active) msg = "Ultimate Pause Active";
                else if (snap.deadlock_detected) msg = "Deadlock Broken By Arbiter";
                overlay_text.setString(msg);
                overlay_text.setPosition(492.0f, 268.0f);
                window.draw(overlay_text);
            }
        }

        sf::RectangleShape rule(sf::Vector2f(1392.0f, 1.0f));
        rule.setPosition(24.0f, kBattleZoneTop);
        rule.setFillColor(sf::Color(247, 216, 143, 60));
        window.draw(rule);

        for (int i = 0; i < snap.enemy_count; ++i) {
            const bool hi = snap.active_entity_id == (snap.player_count + i);
            const int  vv = snap.enemies[i].visual_variant;
            if (vv >= 0 && vv < kMaxEnemies)
                draw_enemy_sprite(window, snap.enemies[i], assets.enemy_sets[vv], hi);
        }

        for (int i = 0; i < snap.player_count; ++i) {
            const bool hi = snap.controlled_player_id == i ||
                           (snap.multiplayer_mode && snap.player2_controlled_id == i);
            const int  vv = snap.players[i].visual_variant;
            if (vv >= 0 && vv < kMaxPlayers)
                draw_player_sprite(window, snap.players[i], assets.player_sets[vv], hi);
        }

        if (assets.hud_font_loaded)
            draw_hit_effect(window, assets.hud_font, snap, assets);
        if (assets.hud_font_loaded)
            draw_center_ui_banner(window, assets.hud_font, snap, assets);

        for (int di = 0; di < kMaxPendingDrops; ++di) {
            const WeaponDrop& wd = snap.pending_drops[di];
            if (!wd.active) continue;
            const long long drop_elapsed = now_epoch_ms() - wd.drop_epoch_ms;
            if (drop_elapsed < 0 || drop_elapsed > kDropVisibleMs) continue;
            const int wi = weapon_asset_index(wd.weapon_id);
            if (wi < 0 || !assets.weapon_icon_loaded[wi]) continue;
            const float ar = 1.0f - (static_cast<float>(drop_elapsed) / static_cast<float>(kDropVisibleMs));
            const sf::Uint8 da = static_cast<sf::Uint8>(120 + 135 * ar);

            const float pulse = 0.85f + 0.15f * static_cast<float>(
                (static_cast<int>(drop_elapsed / 80) % 20 < 10)
                    ? (drop_elapsed / 80) % 10
                    : 10 - (drop_elapsed / 80) % 10) / 10.0f;
            sf::CircleShape glow(22.0f * pulse);
            glow.setOrigin(22.0f * pulse, 22.0f * pulse);
            glow.setPosition(wd.position_x, wd.position_y);
            glow.setFillColor(sf::Color(255, 232, 140, static_cast<sf::Uint8>(50 * ar)));
            window.draw(glow);

            sf::Sprite dicon(assets.weapon_icons[wi]);
            const sf::Vector2u dsz = assets.weapon_icons[wi].getSize();
            if (dsz.x > 0 && dsz.y > 0) {
                const float ds = 40.0f / static_cast<float>(dsz.x > dsz.y ? dsz.x : dsz.y);
                dicon.setScale(ds, ds);
                dicon.setOrigin(static_cast<float>(dsz.x) * 0.5f, static_cast<float>(dsz.y) * 0.5f);
            }
            dicon.setColor(sf::Color(255, 255, 255, da));
            dicon.setPosition(wd.position_x, wd.position_y);
            window.draw(dicon);
            const WeaponDefinition* wdef = weapon_definition_for(wd.weapon_id);
            if (wdef != nullptr) {
                sf::Text dname; set_text_style(dname, assets.hud_font, 14, sf::Color(255, 232, 166, da));
                dname.setString(std::string("+") + wdef->name + " [P]");
                const sf::FloatRect db = dname.getLocalBounds();
                dname.setOrigin(db.left + db.width * 0.5f, db.top + db.height * 0.5f);
                dname.setPosition(wd.position_x, wd.position_y - 30.0f);
                window.draw(dname);
            }
        }

        if (snap.swap_ui_open && assets.hud_font_loaded)
            draw_swap_ui(window, assets.hud_font, snap, assets, false);
        if (snap.p2_swap_ui_open && assets.hud_font_loaded)
            draw_swap_ui(window, assets.hud_font, snap, assets, true);

        window.display();
    }

    // Acquires mutex to synchronize shared state access.
    pthread_mutex_lock(&state->state_mutex);
    state->quit_requested = true;
    pthread_mutex_unlock(&state->state_mutex);
    return nullptr;
}

}
}

int main(int argc, char** argv) {
    using namespace chrono_rift;

    if (argc > 1 && std::string(argv[1]) == "--self-test")
        return run_self_tests();

    // Registers an asynchronous signal handler.
    std::signal(SIGINT,  handle_shutdown_signal);
    // Registers an asynchronous signal handler.
    std::signal(SIGTERM, handle_shutdown_signal);
    // Registers an asynchronous signal handler.
    std::signal(SIGALRM, handle_alarm_signal);

    ARBITER_LOG("PROC", CLR_GREEN,
        "");
    ARBITER_LOG("PROC", CLR_GREEN,
        "  ARBITER PROCESS STARTED   PID = %d", getpid());
    ARBITER_LOG("PROC", CLR_GREEN,
        "");
    ARBITER_LOG("SIGNAL", CLR_YELLOW,
        "Registered signal handlers: SIGINT, SIGTERM -> shutdown; SIGALRM -> resume ASP");

    try {
        ARBITER_LOG("SHM", CLR_CYAN,
            "Creating POSIX shared memory segment for inter-process communication...");
        // Attaches the process to the shared memory segment.
        SharedMemoryHandle shm = attach_shared_memory(true);
        SharedState& state = *shm.state;

        ARBITER_LOG("MUTEX", CLR_MAGENTA,
            "pthread_mutex_lock(&state_mutex) - entering critical section [PID %d]", getpid());
        pthread_mutex_lock(&state.state_mutex);
        state.arbiter_pid          = getpid();
        state.phase                = GamePhase::Boot;
        state.scheduler_tick       = 0;
        state.active_since_tick    = 0;
        state.kill_count           = 0;
        state.quit_requested       = false;
        state.active_entity_id     = -1;
        state.last_activated_entity_id = -1;
        state.controlled_player_id = 0;
        state.focus_player_id      = 0;
        state.selected_enemy_id    = 0;
        state.command_attack       = false;
        state.command_exhaust      = false;
        state.command_weapon       = false;
        state.command_swap         = false;
        state.command_heal         = false;
        state.command_pick         = false;
        state.command_drop         = false;
        state.command_swap_out     = false;
        state.command_skip         = false;
        state.use_interior_background = false;
        state.asp_paused           = false;
        state.ultimate_active      = false;
        state.deadlock_detected    = false;
        state.last_stunned_entity_id = -1;
        state.last_hit_actor_id    = -1;
        state.last_hit_target_id   = -1;
        state.last_hit_weapon_id   = -1;
        state.last_hit_damage      = 0;
        state.last_hit_epoch_ms    = 0;
        state.last_ui_event        = kUiEventNone;
        state.last_ui_event_epoch_ms = 0;
        set_status_text(state, "Choose a menu option.");
        pthread_mutex_unlock(&state.state_mutex);
        ARBITER_LOG("MUTEX", CLR_MAGENTA,
            "pthread_mutex_unlock(&state_mutex) - left critical section [PID %d]", getpid());

        ARBITER_LOG("SHM", CLR_CYAN,
            "Shared memory initialized with arbiter state - waiting for HIP & ASP to attach");

        append_log(state, "Arbiter booted and opened the Chrono Rift battle room.");
        append_log(state, "Launch HIP and ASP alongside the arbiter to populate players and enemies.");

        pthread_t renderer {};
        ARBITER_LOG("THREAD", CLR_MAGENTA,
            // Spawns a new POSIX thread for concurrent execution.
            "Creating renderer thread with pthread_create()...");
        // Spawns a new POSIX thread for concurrent execution.
        const int renderer_started = pthread_create(&renderer, nullptr, render_loop, &state);
        if (renderer_started != 0) {
            // Detaches the shared memory segment.
            detach_shared_memory(shm, true);
            std::cerr << "Arbiter failed: pthread_create failed for renderer.\n";
            return 1;
        }
        ARBITER_LOG("THREAD", CLR_GREEN,
            "OK Renderer thread created  [TID=0x%lx]", (unsigned long)renderer);

        pthread_t deadlock_monitor {};
        ARBITER_LOG("THREAD", CLR_MAGENTA,
            // Spawns a new POSIX thread for concurrent execution.
            "Creating deadlock monitor thread with pthread_create()...");
        // Spawns a new POSIX thread for concurrent execution.
        if (pthread_create(&deadlock_monitor, nullptr, deadlock_monitor_loop, &state) != 0) {
            g_running = 0;
            // Blocks until the specified thread completes.
            pthread_join(renderer, nullptr);
            // Detaches the shared memory segment.
            detach_shared_memory(shm, true);
            std::cerr << "Arbiter failed: pthread_create failed for deadlock monitor.\n";
            return 1;
        }
        ARBITER_LOG("THREAD", CLR_GREEN,
            "OK Deadlock monitor thread created  [TID=0x%lx]", (unsigned long)deadlock_monitor);
        ARBITER_LOG("PROC", CLR_GREEN,
            "Arbiter has %d threads: main, renderer, deadlock-monitor", 3);
        auto last_schedule_advance = std::chrono::steady_clock::now();
        auto last_dashboard_print = std::chrono::steady_clock::now();
        unsigned long long dashboard_count = 0;

        while (g_running) {
            pthread_mutex_lock(&state.state_mutex);
            ++state.scheduler_tick;
            if (state.phase == GamePhase::PartySetup &&
                (state.player_count == 0 || state.enemy_count == 0) &&
                (state.scheduler_tick % 30ULL) == 0ULL) {
                set_status_text(state, "Waiting for HIP and ASP to attach.");
                ARBITER_LOG("IPC", CLR_DIM,
                    "Polling shared memory for HIP/ASP registration... [tick=%llu]",
                    state.scheduler_tick);
            }
            if (state.player_count > 0 && state.enemy_count > 0 &&
                state.selected_party_size > 0 && state.phase == GamePhase::PartySetup) {
                state.phase = GamePhase::Running;
                for (int i = 0; i < state.enemy_count; ++i) {
                    EntityRuntime& enemy = state.enemies[i];
                    for (int inv = 0; inv < kInventorySlots; ++inv) clear_inventory_item(enemy.inventory[inv]);
                    const WeaponId drop_id = static_cast<WeaponId>(3 + (i % 6));
                    add_weapon_to_inventory(enemy, drop_id, enemy.id);
                }
                state.battle_start_epoch_ms = now_epoch_ms();
                state.eclipse_relic_spawned = false;
                set_status_text(state, "Battle scene is live.");
                append_log(state, "Party and enemy squads linked. Battle scene is live.");
                ARBITER_LOG("IPC", CLR_GREEN,
                    "\u2713 HIP (PID %d) registered %d players via shared memory",
                    state.hip_pid, state.player_count);
                ARBITER_LOG("IPC", CLR_GREEN,
                    "\u2713 ASP (PID %d) registered %d enemies via shared memory",
                    state.asp_pid, state.enemy_count);
                if (state.hip2_pid > 0)
                    ARBITER_LOG("PROC", CLR_GREEN,
                        "All processes communicating: Arbiter(PID %d) \u2194 HIP(PID %d) \u2194 HIP2(PID %d) \u2194 ASP(PID %d)",
                        getpid(), state.hip_pid, state.hip2_pid, state.asp_pid);
                else
                    ARBITER_LOG("PROC", CLR_GREEN,
                        "All 3 unique processes communicating: Arbiter(PID %d) \u2194 HIP(PID %d) \u2194 ASP(PID %d)",
                        getpid(), state.hip_pid, state.asp_pid);
                ARBITER_LOG("GAME", CLR_GREEN,
                    "Battle phase is LIVE \u2014 scheduler running, tick=%llu", state.scheduler_tick);
            }
            if (g_resume_asp) {
                ARBITER_LOG("SIGNAL", CLR_YELLOW,
                    "Sending SIGCONT to ASP (PID %d) \u2014 resuming after ultimate pause",
                    state.asp_pid);
                if (state.asp_pid > 0) kill(state.asp_pid, SIGCONT);
                state.asp_paused = false;
                state.ultimate_active = false;
                g_resume_asp = 0;
                set_status_text(state, "ASP resumed after ultimate pause.");
                append_log(state, "Strategic process resumed after signal pause.");
            }
            if (state.phase == GamePhase::Running) {
                if (!state.eclipse_relic_spawned && state.battle_start_epoch_ms > 0 &&
                    now_epoch_ms() > state.battle_start_epoch_ms + 10000LL) {
                    state.eclipse_relic_spawned = true;
                    state.artifacts[2].present = true;
                    state.artifacts[2].owner_id = -1;
                    for (int d = 0; d < kMaxPendingDrops; ++d) {
                        if (!state.pending_drops[d].active ||
                            now_epoch_ms() - state.pending_drops[d].drop_epoch_ms > kDropVisibleMs) {
                            state.pending_drops[d].active = true;
                            state.pending_drops[d].weapon_id = WeaponId::EclipseRelic;
                            state.pending_drops[d].recipient_id = -1;
                            state.pending_drops[d].position_x = 720.0f;
                            state.pending_drops[d].position_y = 480.0f;
                            state.pending_drops[d].drop_epoch_ms = now_epoch_ms();
                            break;
                        }
                    }
                    append_log(state, "An Eclipse Relic materializes on the battlefield! Press P to pick up.");
                    ARBITER_LOG("GAME", CLR_GREEN,
                        "Eclipse Relic spawned dynamically at (720, 480)");
                }
                resolve_pending_actions(state);
                if (state.command_pick) {
                    state.command_pick = false;
                    const int pid = state.controlled_player_id;
                    if (pid >= 0 && pid < state.player_count && state.players[pid].alive) {
                        EntityRuntime& player = state.players[pid];
                        int best_drop = -1;
                        float best_dist = 150.0f;
                        for (int d = 0; d < kMaxPendingDrops; ++d) {
                            if (!state.pending_drops[d].active) continue;
                            const float dx = player.position_x - state.pending_drops[d].position_x;
                            const float dy = player.position_y - state.pending_drops[d].position_y;
                            const float dist = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
                            if (dist < best_dist) {
                                best_dist = dist;
                                best_drop = d;
                            }
                        }
                        if (best_drop >= 0) {
                            WeaponDrop& wd = state.pending_drops[best_drop];
                            bool picked = add_weapon_to_inventory(player, wd.weapon_id, player.id);
                            if (!picked) picked = add_weapon_to_storage(player, wd.weapon_id, player.id);
                            if (picked) {
                                const WeaponDefinition* def = weapon_definition_for(wd.weapon_id);
                                append_log(state, std::string(player.debug_name) + " picks up " +
                                           (def ? def->name : "weapon") + ".");
                                wd.active = false;
                                sync_artifact_owners(state);
                            } else {
                                append_log(state, "No inventory space to pick up weapon.");
                            }
                        } else {
                            append_log(state, "No weapon drops nearby to pick up.");
                        }
                    }
                }
                if (state.command_drop) {
                    state.command_drop = false;
                    const int pid = state.controlled_player_id;
                    if (pid >= 0 && pid < state.player_count && state.players[pid].alive) {
                        EntityRuntime& player = state.players[pid];
                        int drop_inv = -1;
                        for (int i = 0; i < kInventorySlots; ++i) {
                            if (player.inventory[i].id != WeaponId::None &&
                                player.inventory[i].occupied_slots > 0) {
                                const WeaponDefinition* def = weapon_definition_for(player.inventory[i].id);
                                if (def != nullptr && !def->is_artifact) {
                                    drop_inv = i;
                                    break;
                                }
                            }
                        }
                        if (drop_inv >= 0) {
                            const WeaponId wid = player.inventory[drop_inv].id;
                            const WeaponDefinition* def = weapon_definition_for(wid);
                            clear_inventory_item(player.inventory[drop_inv]);
                            for (int d = 0; d < kMaxPendingDrops; ++d) {
                                if (!state.pending_drops[d].active ||
                                    now_epoch_ms() - state.pending_drops[d].drop_epoch_ms > kDropVisibleMs) {
                                    state.pending_drops[d].active = true;
                                    state.pending_drops[d].weapon_id = wid;
                                    state.pending_drops[d].recipient_id = -1;
                                    state.pending_drops[d].position_x = player.position_x;
                                    state.pending_drops[d].position_y = player.position_y;
                                    state.pending_drops[d].drop_epoch_ms = now_epoch_ms();
                                    break;
                                }
                            }
                            append_log(state, std::string(player.debug_name) + " drops " +
                                       (def ? def->name : "weapon") + ".");
                            sync_artifact_owners(state);
                        } else {
                            append_log(state, "No droppable weapon in inventory.");
                        }
                    }
                }
            }
            if (state.quit_requested) { state.phase = GamePhase::Quit; g_running = 0; }
            if (state.hip_pid > 0 && waitpid(state.hip_pid, nullptr, WNOHANG) == state.hip_pid) {
                ARBITER_LOG("PROC", CLR_YELLOW,
                    "HIP process (PID %d) exited unexpectedly - initiating shutdown", state.hip_pid);
                state.hip_pid = 0;
                g_running = 0;
            }
            if (state.hip2_pid > 0 && waitpid(state.hip2_pid, nullptr, WNOHANG) == state.hip2_pid) {
                ARBITER_LOG("PROC", CLR_YELLOW,
                    "HIP2 process (PID %d) exited - clearing pid", state.hip2_pid);
                state.hip2_pid = 0;
            }
            if (state.asp_pid > 0 && waitpid(state.asp_pid, nullptr, WNOHANG) == state.asp_pid) {
                ARBITER_LOG("PROC", CLR_YELLOW,
                    "ASP process (PID %d) exited unexpectedly - initiating shutdown", state.asp_pid);
                state.asp_pid = 0;
                g_running = 0;
            }
            pthread_mutex_unlock(&state.state_mutex);

            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_schedule_advance).count() >= 250) {
                pthread_mutex_lock(&state.state_mutex);
                if (state.phase == GamePhase::Running && count_living_entities(state) > 0)
                    advance_scheduler(state);
                pthread_mutex_unlock(&state.state_mutex);
                last_schedule_advance = now;
            }

            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_dashboard_print).count() >= 8000) {
                last_dashboard_print = now;
                pthread_mutex_lock(&state.state_mutex);
                if (state.phase == GamePhase::Running) {
                    ++dashboard_count;
                    fprintf(stderr,
                        "\n" CLR_BOLD CLR_CYAN
                        " OS CONCEPT STATUS [tick=%llu] \n"
                        CLR_RESET, state.scheduler_tick);
                    fprintf(stderr, CLR_CYAN "" CLR_RESET CLR_BOLD " PROCESSES: " CLR_RESET
                        "Arbiter(PID %d) + HIP(PID %d) + ASP(PID %d)%s\n",
                        state.arbiter_pid, state.hip_pid, state.asp_pid,
                        state.asp_paused ? " [ASP FROZEN by SIGSTOP]" : "");
                    fprintf(stderr, CLR_CYAN "" CLR_RESET CLR_BOLD " THREADS:   " CLR_RESET
                        "Arbiter=3, HIP=%d+1, ASP=%d+1 -> %d total active threads\n",
                        state.player_count, state.enemy_count,
                        3 + state.player_count + 1 + state.enemy_count + 1);
                    fprintf(stderr, CLR_CYAN "" CLR_RESET CLR_BOLD " IPC:       " CLR_RESET
                        "Shared memory at %p (%zu bytes, 3 mutexes held cross-process)\n",
                        (void*)&state, sizeof(SharedState));
                    fprintf(stderr, CLR_CYAN "" CLR_RESET CLR_BOLD " SCHEDULER: " CLR_RESET
                        "Active='%s' (id=%d) | Speed-priority scheduling | tick=%llu\n",
                        entity_name_for_state(state, state.active_entity_id),
                        state.active_entity_id, state.scheduler_tick);
                    fprintf(stderr, CLR_CYAN "" CLR_RESET CLR_BOLD " STAMINA:   " CLR_RESET);
                    for (int i = 0; i < state.player_count; ++i)
                        fprintf(stderr, "%s=%d/%d ", state.players[i].debug_name,
                            state.players[i].stamina, state.players[i].max_stamina);
                    fprintf(stderr, "| ");
                    for (int i = 0; i < state.enemy_count && i < 4; ++i)
                        fprintf(stderr, "%s=%d/%d ", state.enemies[i].debug_name,
                            state.enemies[i].stamina, state.enemies[i].max_stamina);
                    fprintf(stderr, "\n");
                    fprintf(stderr, CLR_CYAN "" CLR_RESET CLR_BOLD " SIGNALS:   " CLR_RESET
                        "Last stun target=%d | Ultimate(SIGSTOP)=%s | Kills=%d/%d\n",
                        state.last_stunned_entity_id,
                        state.ultimate_active ? "ACTIVE" : "inactive",
                        state.kill_count, kWinKillTarget);
                    fprintf(stderr, CLR_CYAN "" CLR_RESET CLR_BOLD " DEADLOCK:  " CLR_RESET
                        "Artifacts=[%s:%s, %s:%s, %s:%s] detected=%s\n",
                        kArtifactNames[0], state.artifacts[0].owner_id >= 0 ?
                            entity_name_for_state(state, state.artifacts[0].owner_id) : "free",
                        kArtifactNames[1], state.artifacts[1].owner_id >= 0 ?
                            entity_name_for_state(state, state.artifacts[1].owner_id) : "free",
                        kArtifactNames[2], state.artifacts[2].owner_id >= 0 ?
                            entity_name_for_state(state, state.artifacts[2].owner_id) : "free",
                        state.deadlock_detected ? "YES (resolved)" : "no");
                    fprintf(stderr, CLR_CYAN "" CLR_RESET CLR_BOLD " MEMORY:    " CLR_RESET
                        "Inventory=20 slots (first-fit alloc) | Storage=16 slots (swap space)\n");
                    fprintf(stderr, CLR_BOLD CLR_CYAN
                        "\n"
                        CLR_RESET "\n");
                }
                pthread_mutex_unlock(&state.state_mutex);
            }

            usleep(33000);
        }

        pthread_mutex_lock(&state.state_mutex);
        if (state.hip_pid > 0) {
            ARBITER_LOG("SIGNAL", CLR_RED,
                "Sending SIGTERM -> HIP (PID %d) for graceful shutdown", state.hip_pid);
            // Sends SIGTERM signal to gracefully terminate the process.
            kill(state.hip_pid, SIGTERM);
        }
        if (state.hip2_pid > 0) {
            ARBITER_LOG("SIGNAL", CLR_RED,
                "Sending SIGTERM -> HIP2 (PID %d) for graceful shutdown", state.hip2_pid);
            // Sends SIGTERM signal to gracefully terminate the process.
            kill(state.hip2_pid, SIGTERM);
        }
        if (state.asp_pid > 0) {
            ARBITER_LOG("SIGNAL", CLR_RED,
                "Sending SIGTERM -> ASP (PID %d) for graceful shutdown", state.asp_pid);
            // Sends SIGTERM signal to gracefully terminate the process.
            kill(state.asp_pid, SIGTERM);
        }
        pthread_mutex_unlock(&state.state_mutex);
        alarm(0);
        ARBITER_LOG("THREAD", CLR_YELLOW, "Joining renderer thread (pthread_join)...");
        // Blocks until the specified thread completes.
        pthread_join(renderer, nullptr);
        ARBITER_LOG("THREAD", CLR_YELLOW, "Joining deadlock monitor thread (pthread_join)...");
        // Blocks until the specified thread completes.
        pthread_join(deadlock_monitor, nullptr);
        ARBITER_LOG("THREAD", CLR_GREEN, "OK All threads joined");

        append_log(state, "Arbiter shutting down.");
        ARBITER_LOG("SHM", CLR_YELLOW, "Detaching and unlinking shared memory...");
        // Detaches the shared memory segment.
        detach_shared_memory(shm, true);
        ARBITER_LOG("PROC", CLR_GREEN,
            "");
        ARBITER_LOG("PROC", CLR_GREEN,
            "  ARBITER EXITED CLEANLY   PID = %d", getpid());
        ARBITER_LOG("PROC", CLR_GREEN,
            "");
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Arbiter failed: " << ex.what() << '\n';
        return 1;
    }
}
