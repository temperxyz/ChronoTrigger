#include "../shared/common.h"

#include <chrono>
#include <csignal>
#include <iostream>
#include <random>
#include <cstdio>
#include <pthread.h>
#include <cstdlib>
#include <cstring>

#define HIP_CLR_RESET   "\033[0m"
#define HIP_CLR_RED     "\033[31m"
#define HIP_CLR_GREEN   "\033[32m"
#define HIP_CLR_YELLOW  "\033[33m"
#define HIP_CLR_BLUE    "\033[34m"
#define HIP_CLR_MAGENTA "\033[35m"
#define HIP_CLR_CYAN    "\033[36m"
#define HIP_CLR_BOLD    "\033[1m"
#define HIP_CLR_DIM     "\033[2m"

#define HIP_LOG(tag, color, fmt, ...) \
    fprintf(stderr, color HIP_CLR_BOLD "[HIP|" tag "]" HIP_CLR_RESET " " fmt "\n", ##__VA_ARGS__)

namespace chrono_rift {
namespace {

volatile sig_atomic_t g_running = 1;
volatile sig_atomic_t g_signal_pulse = 0;
volatile sig_atomic_t g_quit_sent = 0;

struct PlayerThreadContext {
    SharedState* state {nullptr};
    int player_index {0};
};

const float kPlayerPatrolMinX = 80.0f;
const float kPlayerPatrolMaxX = 1320.0f;
const float kPlayerPatrolMinY = 215.0f;
const float kPlayerPatrolMaxY = 700.0f;
const float kWalkSpeed = 120.0f;
const float kRunSpeed = 210.0f;
const float kIdleBobDistance = 4.0f;
const float kResponseRate = 7.5f;
const float kActiveLeadDistance = 20.0f;
const float kFocusDriftDistance = 12.0f;
const float kAnimFrameRate = 0.14f;

void copy_label(char* dst, int cap, const char* src) {
    int i = 0;
    while (i + 1 < cap && src[i] != '\0') { dst[i] = src[i]; ++i; }
    dst[i] = '\0';
}

float absolute_float(float v) {
    return v < 0.0f ? -v : v;
}

float clamp_float(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

float approach_float(float cur, float tgt, float delta) {
    if (cur < tgt) {
        cur += delta;
        if (cur > tgt) cur = tgt;
    } else if (cur > tgt) {
        cur -= delta;
        if (cur < tgt) cur = tgt;
    }
    return cur;
}

void handle_shutdown_signal(int sig) {
    g_running = 0;
    fprintf(stderr, HIP_CLR_RED HIP_CLR_BOLD "[HIP|SIGNAL]" HIP_CLR_RESET " Received signal %d (shutdown) - PID %d\n", sig, getpid());
}
void handle_stun_signal(int sig) {
    g_signal_pulse = 1;
    fprintf(stderr, HIP_CLR_YELLOW HIP_CLR_BOLD "[HIP|SIGNAL]" HIP_CLR_RESET " Received SIGUSR1 (%d) - stun pulse from Arbiter! PID %d\n", sig, getpid());
}

void tick_anim(EntityRuntime& e, float dt, int frame_count) {
    e.anim_timer += dt;
    if (e.anim_timer >= e.anim_frame_duration) {
        e.anim_timer = 0.0f;
        e.anim_frame = (e.anim_frame + 1) % frame_count;
    }
}

int player_anim_frame_count(int player_index, bool moving, bool running, bool /*moving_up*/, bool /*moving_down*/) {
    if (!moving) return 1;

    switch (player_index) {
        case 0: return 6;
        case 1: return running ? 4 : 6;
        case 2: return 6;
        case 3: return 6;
        default: return 6;
    }
}

bool inventory_contains(const EntityRuntime& entity, WeaponId id) {
    for (int i = 0; i < kInventorySlots; ++i)
        if (entity.inventory[i].id == id) return true;
    return false;
}

[[maybe_unused]] int find_storage_index(const EntityRuntime& entity, WeaponId id) {
    for (int i = 0; i < kStorageCapacity; ++i)
        if (entity.long_term_storage[i].id == id) return i;
    return -1;
}

WeaponId first_inventory_weapon(const EntityRuntime& entity) {
    for (int i = 0; i < kInventorySlots; ++i)
        if (entity.inventory[i].id != WeaponId::None) return entity.inventory[i].id;
    return WeaponId::None;
}

int first_living_enemy(const SharedState& state) {
    for (int i = 0; i < state.enemy_count; ++i)
        if (state.enemies[i].alive) return i;
    return -1;
}

void post_player_action(SharedState& state, const EntityRuntime& player, ActionType type,
                        int target_id, WeaponId weapon_id, int storage_index) {
    const bool is_p2 = state.multiplayer_mode && player.id == state.player2_controlled_id;
    ActionRequest& action = is_p2 ? state.p2_action : state.player_action;
    action.type = type;
    action.owner_kind = ActionOwner::Player;
    action.actor_id = player.id;
    action.target_id = target_id;
    action.weapon_id = static_cast<int>(weapon_id);
    action.storage_index = storage_index;
    action.issued_tick = state.scheduler_tick;
    action.status = ActionStatus::Pending;
    HIP_LOG("IPC", HIP_CLR_CYAN,
        "Player '%s'(id=%d) posted action type=%d target=%d -> shared memory %s [PID %d, tick=%llu]",
        player.debug_name, player.id, static_cast<int>(type), target_id, is_p2 ? "(P2)" : "", getpid(), state.scheduler_tick);
}

void clear_turn_commands(SharedState& state) {
    state.command_attack = false;
    state.command_exhaust = false;
    state.command_weapon = false;
    state.command_swap = false;
    state.command_heal = false;
    state.command_pick = false;
    state.command_drop = false;
    state.command_swap_out = false;
    state.command_skip = false;
}

void clear_p2_turn_commands(SharedState& state) {
    state.p2_command_attack = false;
    state.p2_command_exhaust = false;
    state.p2_command_weapon = false;
    state.p2_command_swap = false;
    state.p2_command_heal = false;
    state.p2_command_skip = false;
}

void maybe_submit_player_action(SharedState& state, EntityRuntime& player) {
    if (state.phase != GamePhase::Running) return;
    if (!player.alive || player.stunned) return;

    const bool is_p2 = state.multiplayer_mode && player.id == state.player2_controlled_id;
    if (is_p2) {
        if (state.p2_active_entity_id != player.id) return;
    } else {
        if (state.active_entity_id != player.id) return;
    }

    if (player.stamina < player.max_stamina) return;

    ActionRequest& my_action = is_p2 ? state.p2_action : state.player_action;
    if (my_action.status == ActionStatus::Pending ||
        my_action.status == ActionStatus::Claimed) return;

    const int enemy_index = first_living_enemy(state);
    if (enemy_index < 0) return;
    const int target_id = state.player_count + enemy_index;


    const bool cmd_attack  = is_p2 ? state.p2_command_attack  : state.command_attack;
    const bool cmd_exhaust = is_p2 ? state.p2_command_exhaust : state.command_exhaust;
    const bool cmd_weapon  = is_p2 ? state.p2_command_weapon  : state.command_weapon;
    const bool cmd_swap    = is_p2 ? state.p2_command_swap    : state.command_swap;
    const bool cmd_heal    = is_p2 ? state.p2_command_heal    : state.command_heal;
    const bool cmd_swap_out = is_p2 ? false : state.command_swap_out;
    const bool cmd_skip    = is_p2 ? state.p2_command_skip    : state.command_skip;
    const bool command_entered = cmd_attack || cmd_exhaust || cmd_weapon ||
                                 cmd_swap || cmd_swap_out || cmd_heal || cmd_skip;

    if (!command_entered) return;

    const bool has_solar = inventory_contains(player, WeaponId::SolarCore);
    const bool has_lunar = inventory_contains(player, WeaponId::LunarBlade);

    if (cmd_skip) {
        post_player_action(state, player, ActionType::Skip, player.id, WeaponId::None, -1);
        is_p2 ? clear_p2_turn_commands(state) : clear_turn_commands(state);
        player.buffered_action = is_p2 ? state.p2_action : state.player_action;
        return;
    }

    if (cmd_heal) {
        post_player_action(state, player, ActionType::Heal, player.id, WeaponId::None, -1);
        is_p2 ? clear_p2_turn_commands(state) : clear_turn_commands(state);
        player.buffered_action = is_p2 ? state.p2_action : state.player_action;
        return;
    }

    if (cmd_exhaust) {
        post_player_action(state, player, ActionType::AttackExhaust, target_id, WeaponId::None, -1);
        is_p2 ? clear_p2_turn_commands(state) : clear_turn_commands(state);
        player.buffered_action = is_p2 ? state.p2_action : state.player_action;
        return;
    }

    if (cmd_attack) {
        post_player_action(state, player, ActionType::AttackStrike, target_id, WeaponId::None, -1);
        is_p2 ? clear_p2_turn_commands(state) : clear_turn_commands(state);
        player.buffered_action = is_p2 ? state.p2_action : state.player_action;
        return;
    }

    if (cmd_swap && state.swap_ui_selected_storage_index >= 0) {
        post_player_action(state, player, ActionType::SwapIn, player.id,
                           WeaponId::None, state.swap_ui_selected_storage_index);
        state.swap_ui_selected_storage_index = -1;
        is_p2 ? clear_p2_turn_commands(state) : clear_turn_commands(state);
        player.buffered_action = is_p2 ? state.p2_action : state.player_action;
        return;
    }

    if (cmd_swap_out) {
        int stow_idx = -1;
        for (int i = 0; i < kInventorySlots; ++i) {
            if (player.inventory[i].id != WeaponId::None && player.inventory[i].occupied_slots > 0) {
                const bool is_artifact = (player.inventory[i].id == WeaponId::SolarCore ||
                                          player.inventory[i].id == WeaponId::LunarBlade ||
                                          player.inventory[i].id == WeaponId::EclipseRelic);
                if (!is_artifact) { stow_idx = i; break; }
            }
        }
        if (stow_idx >= 0) {
            post_player_action(state, player, ActionType::SwapOut, player.id, WeaponId::None, stow_idx);
        } else {
            post_player_action(state, player, ActionType::Skip, player.id, WeaponId::None, -1);
        }
        is_p2 ? clear_p2_turn_commands(state) : clear_turn_commands(state);
        player.buffered_action = is_p2 ? state.p2_action : state.player_action;
        return;
    }

    const WeaponId equipped = first_inventory_weapon(player);
    if (cmd_weapon && has_solar && has_lunar) {
        post_player_action(state, player, ActionType::Ultimate, target_id, WeaponId::SolarCore, -1);
        is_p2 ? clear_p2_turn_commands(state) : clear_turn_commands(state);
        player.buffered_action = is_p2 ? state.p2_action : state.player_action;
        return;
    }
    if (cmd_weapon && equipped != WeaponId::None) {
        post_player_action(state, player, ActionType::UseWeapon, target_id, equipped, -1);
        is_p2 ? clear_p2_turn_commands(state) : clear_turn_commands(state);
        player.buffered_action = is_p2 ? state.p2_action : state.player_action;
        return;
    }

    is_p2 ? clear_p2_turn_commands(state) : clear_turn_commands(state);
}

void seed_slot(InventoryItem* slots, int count, int index, WeaponId id, int owner_id, int occupied_slots) {
    if (index < 0 || index >= count) return;
    slots[index].id = id;
    slots[index].owner_id = owner_id;
    slots[index].occupied_slots = occupied_slots;
}

void clear_inventory_blocks(EntityRuntime& player) {
    for (int i = 0; i < kInventorySlots; ++i) player.inventory[i] = InventoryItem {};
    for (int i = 0; i < kStorageCapacity; ++i) player.long_term_storage[i] = InventoryItem {};
    for (int i = 0; i < kArtifactCount; ++i) player.held_artifacts[i] = false;
}

void seed_player_loadout(SharedState& state, EntityRuntime& player) {
    clear_inventory_blocks(player);

    if (player.id == 0) {
        seed_slot(player.inventory, kInventorySlots, 0, WeaponId::SolarCore, player.id, 10);
        seed_slot(player.inventory, kInventorySlots, 10, WeaponId::IronHalberd, player.id, 7);
        seed_slot(player.inventory, kInventorySlots, 17, WeaponId::SplinterStick, player.id, 2);
        seed_slot(player.long_term_storage, kStorageCapacity, 0, WeaponId::LunarBlade, player.id, 10);
        player.held_artifacts[0] = true;
        state.artifacts[0].owner_id = player.id;
    } else if (player.id == 1) {
        seed_slot(player.inventory, kInventorySlots, 0, WeaponId::LunarBlade, player.id, 10);
        seed_slot(player.inventory, kInventorySlots, 10, WeaponId::VenomDagger, player.id, 4);
        seed_slot(player.inventory, kInventorySlots, 14, WeaponId::SplinterStick, player.id, 2);
        seed_slot(player.long_term_storage, kStorageCapacity, 0, WeaponId::SolarCore, player.id, 10);
        player.held_artifacts[1] = true;
        state.artifacts[1].owner_id = player.id;
    } else if (player.id == 2) {
        seed_slot(player.inventory, kInventorySlots, 0, WeaponId::Frostbow, player.id, 6);
        seed_slot(player.inventory, kInventorySlots, 6, WeaponId::SplinterStick, player.id, 2);
        seed_slot(player.long_term_storage, kStorageCapacity, 0, WeaponId::ObsidianAxe, player.id, 5);
        seed_slot(player.long_term_storage, kStorageCapacity, 1, WeaponId::Thunderstaff, player.id, 6);
    } else {
        seed_slot(player.inventory, kInventorySlots, 0, WeaponId::Thunderstaff, player.id, 6);
        seed_slot(player.inventory, kInventorySlots, 6, WeaponId::SplinterStick, player.id, 2);
        seed_slot(player.long_term_storage, kStorageCapacity, 0, WeaponId::IronHalberd, player.id, 7);
    }
}

void* player_thread_loop(void* raw_context) {
    PlayerThreadContext* context = static_cast<PlayerThreadContext*>(raw_context);
    SharedState* state = context->state;
    const int player_index = context->player_index;
    auto prev_tick = std::chrono::steady_clock::now();

    bool prev_moving   = false;
    bool prev_running  = false;
    bool prev_move_up  = false;
    bool prev_move_dn  = false;

    while (g_running) {
        // Acquires mutex to synchronize shared state access.
        pthread_mutex_lock(&state->state_mutex);
        const bool enabled = player_index < state->player_count;
        if (enabled && state->players[player_index].alive) {
            EntityRuntime& player = state->players[player_index];
            const auto cur_tick = std::chrono::steady_clock::now();
            const float dt =
                std::chrono::duration_cast<std::chrono::milliseconds>(cur_tick - prev_tick).count() / 1000.0f;
            prev_tick = cur_tick;

            if (player.stunned && g_signal_pulse &&
                player.id == state->last_stunned_entity_id) {
                g_signal_pulse = 0;
                player.state = EntityState::Stunned;
                player.velocity_x = 0.0f;
                player.velocity_y = 0.0f;
                player.anim_state = AnimState::Hit;
                player.anim_frame = 0;
                player.anim_timer = 0.0f;
                HIP_LOG("SIGNAL", HIP_CLR_YELLOW,
                    "Player '%s'(id=%d) stunned via SIGUSR1! Thread sleeping %ds  [TID=0x%lx]",
                    player.debug_name, player.id, kStunSeconds, (unsigned long)pthread_self());
                pthread_mutex_unlock(&state->state_mutex);

                sleep(kStunSeconds);

                // Acquires mutex to synchronize shared state access.
                pthread_mutex_lock(&state->state_mutex);
                if (player_index < state->player_count) {
                    state->players[player_index].stunned = false;
                    state->players[player_index].state = EntityState::WaitingForTurn;
                    state->players[player_index].anim_state = AnimState::Idle;
                    state->players[player_index].anim_frame = 0;
                    state->players[player_index].anim_timer = 0.0f;
                    HIP_LOG("SIGNAL", HIP_CLR_GREEN,
                        "Player '%s' stun expired - resuming thread  [TID=0x%lx]",
                        state->players[player_index].debug_name, (unsigned long)pthread_self());
                }
                pthread_mutex_unlock(&state->state_mutex);
                prev_tick = std::chrono::steady_clock::now();
                prev_moving = prev_running = prev_move_up = prev_move_dn = false;
                usleep(16000);
                continue;
            } else if (player.stunned) {
                if (g_signal_pulse) g_signal_pulse = 0;
                player.state = EntityState::Stunned;
                player.velocity_x = 0.0f;
                player.velocity_y = 0.0f;
                player.anim_state = AnimState::Hit;
            } else if (player_index == state->controlled_player_id ||
                       (state->multiplayer_mode && player_index == state->player2_controlled_id)) {
                const bool is_p2_char = state->multiplayer_mode && player_index == state->player2_controlled_id;
                float mx = 0.0f;
                float my = 0.0f;
                if (state->window_focused) {
                    if (is_p2_char) {
                        if (state->p2_input_left)  mx -= 1.0f;
                        if (state->p2_input_right) mx += 1.0f;
                        if (state->p2_input_up)    my -= 1.0f;
                        if (state->p2_input_down)  my += 1.0f;
                    } else {
                        if (state->input_left)  mx -= 1.0f;
                        if (state->input_right) mx += 1.0f;
                        if (state->input_up)    my -= 1.0f;
                        if (state->input_down)  my += 1.0f;
                    }
                }

                const float spd = (is_p2_char ? state->p2_input_running : state->input_running) ? kRunSpeed : kWalkSpeed;
                float tvx = 0.0f;
                float tvy = 0.0f;
                if (mx != 0.0f || my != 0.0f) {
                    const float diag = (mx != 0.0f && my != 0.0f) ? 0.7071f : 1.0f;
                    tvx = mx * spd * diag;
                    tvy = my * spd * diag;
                }

                const float vstep = spd * kResponseRate * dt;
                player.velocity_x = approach_float(player.velocity_x, tvx, vstep);
                player.velocity_y = approach_float(player.velocity_y, tvy, vstep);
                player.position_x += player.velocity_x * dt;
                player.position_y += player.velocity_y * dt;
                player.position_x = clamp_float(player.position_x, kPlayerPatrolMinX, kPlayerPatrolMaxX);
                player.position_y = clamp_float(player.position_y, kPlayerPatrolMinY, kPlayerPatrolMaxY);

                if (player.velocity_x != 0.0f || player.velocity_y != 0.0f) {
                    player.facing_left = (mx < 0.0f);
                    player.anim_state = AnimState::Walk;
                    player.state = (state->active_entity_id == player.id) ? EntityState::Ready : EntityState::Idle;
                } else {
                    player.anim_state = AnimState::Idle;
                    player.state = (state->active_entity_id == player.id) ? EntityState::Ready : EntityState::Idle;
                }
            } else {
                ++player.step_counter;
                const int wave_phase = (player.step_counter / 18) % 2;
                player.velocity_x = approach_float(player.velocity_x, 0.0f, 220.0f * dt);
                player.velocity_y = approach_float(player.velocity_y, 0.0f, 220.0f * dt);
                player.position_x = approach_float(player.position_x, player.home_x, 140.0f * dt);
                player.position_y = approach_float(player.position_y,
                                                   player.home_y + (wave_phase == 0 ? 0.0f : kIdleBobDistance),
                                                   120.0f * dt);
                if (state->focus_player_id == player_index) {
                    player.position_y = approach_float(player.position_y, player.home_y - kActiveLeadDistance, 160.0f * dt);
                } else if (state->controlled_player_id == player_index) {
                    player.position_y = approach_float(player.position_y, player.home_y - kFocusDriftDistance, 120.0f * dt);
                }
                player.state = (state->active_entity_id == player.id) ? EntityState::Ready : EntityState::WaitingForTurn;
                player.anim_state = AnimState::Idle;
            }

            player.position_y = clamp_float(player.position_y, kPlayerPatrolMinY, kPlayerPatrolMaxY);
            {
                const bool is_p2_for_action = state->multiplayer_mode &&
                                              player.id == state->player2_controlled_id;
                const bool my_turn = is_p2_for_action
                    ? (state->p2_active_entity_id == player.id)
                    : (state->active_entity_id    == player.id);
                if (my_turn)
                    maybe_submit_player_action(*state, player);
            }

            const bool moving  = absolute_float(player.velocity_x) > 1.0f || absolute_float(player.velocity_y) > 1.0f;
            const bool running = moving && (absolute_float(player.velocity_x) + absolute_float(player.velocity_y)) > 210.0f;
            const bool move_up = absolute_float(player.velocity_y) > absolute_float(player.velocity_x) && player.velocity_y < -1.0f;
            const bool move_dn = absolute_float(player.velocity_y) > absolute_float(player.velocity_x) && player.velocity_y >  1.0f;

            if (moving  != prev_moving  ||
                running != prev_running ||
                move_up != prev_move_up ||
                move_dn != prev_move_dn) {
                player.anim_frame = 0;
                player.anim_timer = 0.0f;
            }
            prev_moving  = moving;
            prev_running = running;
            prev_move_up = move_up;
            prev_move_dn = move_dn;

            tick_anim(player, dt, player_anim_frame_count(player_index, moving, running, move_up, move_dn));
        }
        pthread_mutex_unlock(&state->state_mutex);
        usleep(16000);
    }
    return nullptr;
}

void seed_players(SharedState& state) {
    const unsigned int kRollSeed = 240764u;
    const int kRollNumber = static_cast<int>(kRollSeed % 1000);
    const int kLastDigit = kRollNumber % 10;

    const int party_size = (state.selected_party_size > 0 && state.selected_party_size <= kMaxPlayers)
                            ? state.selected_party_size : 4;
    const int player_speed = 100 / party_size;
    const int player_damage = kLastDigit + 10;
    const char* player_names[kMaxPlayers] = {"Crono", "Ayla", "Frog", "Robo"};
    const float spawn_x[kMaxPlayers] = {340.0f, 520.0f, 700.0f, 880.0f};
    const float spawn_y[kMaxPlayers] = {600.0f, 570.0f, 590.0f, 610.0f};

    std::mt19937 rng(static_cast<std::mt19937::result_type>(kRollSeed));
    std::uniform_int_distribution<int> hp_dist(100, 1000);

    state.player_count = party_size;
    state.random_seed = kRollSeed;
    state.active_entity_id = -1;
    state.controlled_player_id = 0;
    state.focus_player_id = 0;
    state.selected_enemy_id = 0;

    for (int i = 0; i < kArtifactCount; ++i) {
        state.artifacts[i].present = true;
        state.artifacts[i].owner_id = -1;
        state.artifacts[i].waiting_entity_id = -1;
        state.artifacts[i].locked = false;
    }
    state.artifacts[2].present = true;

    HIP_LOG("STATS", HIP_CLR_GREEN,
        "Roll number 24i-0764 -> seed=%u, roll=%d, last_digit=%d",
        kRollSeed, kRollNumber, kLastDigit);
    HIP_LOG("STATS", HIP_CLR_GREEN,
        "Player formulas: HP = %d + random(100,1000), Damage = %d + 10 = %d, Speed = 100/%d = %d",
        kRollNumber, kLastDigit, player_damage, party_size, player_speed);

    for (int i = 0; i < party_size; ++i) {
        EntityRuntime& player = state.players[i];
        player.id = i;
        player.kind = EntityKind::Player;
        player.owner_pid = getpid();
        player.hp = kRollNumber + hp_dist(rng);
        player.max_hp = player.hp;
        player.damage = player_damage;
        player.speed = player_speed;
        player.stamina = 0;
        player.max_stamina = kPlayerMaxStamina;
        player.alive = true;
        player.stunned = false;
        player.state = EntityState::WaitingForTurn;
        player.anim_state = AnimState::Idle;
        player.anim_frame = 0;
        player.anim_timer = 0.0f;
        player.anim_frame_duration = kAnimFrameRate;
        player.home_x = spawn_x[i];
        player.home_y = spawn_y[i];
        player.position_x = spawn_x[i];
        player.position_y = spawn_y[i];
        player.patrol_min_x = kPlayerPatrolMinX;
        player.patrol_max_x = kPlayerPatrolMaxX;
        player.patrol_min_y = kPlayerPatrolMinY;
        player.patrol_max_y = kPlayerPatrolMaxY;
        player.target_x = player.home_x;
        player.target_y = player.home_y;
        player.intent_timer = 0.0f;
        player.airborne = false;
        player.facing_left = false;
        player.visual_variant = i;
        player.step_counter = i * 8;
        player.buffered_action = ActionRequest {};
        copy_label(player.debug_name, kSpriteLabelWidth, player_names[i]);
        seed_player_loadout(state, player);

        HIP_LOG("STATS", HIP_CLR_CYAN,
            "Player '%s' -> HP=%d, Damage=%d, Speed=%d (roll-seeded)",
            player_names[i], player.hp, player.damage, player.speed);
    }
}

}
}

int main(int argc, char** argv) {
    using namespace chrono_rift;

    int assigned_player_mode = 0;
    for (int i = 1; i < argc; ++i) {
        if ((std::strcmp(argv[i], "--player") == 0) && i + 1 < argc) {
            assigned_player_mode = std::atoi(argv[i + 1]);
            ++i;
        }
    }

    // Registers an asynchronous signal handler.
    std::signal(SIGINT, handle_shutdown_signal);
    // Registers an asynchronous signal handler.
    std::signal(SIGTERM, handle_shutdown_signal);
    // Registers an asynchronous signal handler.
    std::signal(SIGUSR1, handle_stun_signal);

    HIP_LOG("PROC", HIP_CLR_BLUE,
        "");
    HIP_LOG("PROC", HIP_CLR_BLUE,
        "  HIP (Human Input Process) STARTED   PID = %d   mode = %s",
        getpid(),
        assigned_player_mode == 2 ? "Player-2 (separate process)" :
        assigned_player_mode == 1 ? "Player-1 (separate process)" : "default (all players)");
    HIP_LOG("PROC", HIP_CLR_BLUE,
        "");
    HIP_LOG("SIGNAL", HIP_CLR_YELLOW,
        "Registered: SIGINT,SIGTERM -> shutdown; SIGUSR1 -> stun pulse from Arbiter");

    try {
        HIP_LOG("SHM", HIP_CLR_CYAN,
            "Attaching to Arbiter's POSIX shared memory segment...");
        // Attaches the process to the shared memory segment.
        SharedMemoryHandle shm = attach_shared_memory(false);
        SharedState& state = *shm.state;

        HIP_LOG("MUTEX", HIP_CLR_MAGENTA,
            "pthread_mutex_lock(&state_mutex) - writing hip_pid into shared memory");
        pthread_mutex_lock(&state.state_mutex);
        if (assigned_player_mode == 2)
            state.hip2_pid = getpid();
        else
            state.hip_pid = getpid();
        pthread_mutex_unlock(&state.state_mutex);

        if (assigned_player_mode == 2) {
            HIP_LOG("SHM", HIP_CLR_CYAN,
                "P2 mode: waiting for player data to be seeded by HIP-1...");
            while (g_running) {
                pthread_mutex_lock(&state.state_mutex);
                const bool ready = state.player_count > 0;
                pthread_mutex_unlock(&state.state_mutex);
                if (ready) break;
                usleep(100000);
            }
            pthread_mutex_lock(&state.state_mutex);
            const int p2_id = state.player2_controlled_id;
            if (p2_id >= 0 && p2_id < state.player_count) {
                state.players[p2_id].owner_pid = getpid();
                HIP_LOG("SHM", HIP_CLR_GREEN,
                    "P2 mode: took ownership of player %d (owner_pid=%d)",
                    p2_id, getpid());
            }
            pthread_mutex_unlock(&state.state_mutex);
        } else {
            HIP_LOG("SHM", HIP_CLR_CYAN,
                "Waiting for arbiter to set selected_party_size...");
            while (g_running) {
                pthread_mutex_lock(&state.state_mutex);
                const int ps = state.selected_party_size;
                const bool already_seeded = state.player_count > 0;
                pthread_mutex_unlock(&state.state_mutex);
                if (already_seeded || ps > 0) break;
                usleep(100000);
            }

            pthread_mutex_lock(&state.state_mutex);
            if (state.player_count == 0 && state.selected_party_size > 0) {
                HIP_LOG("SHM", HIP_CLR_CYAN,
                    "Seeding %d players into shared memory...", state.selected_party_size);
                seed_players(state);
                HIP_LOG("SHM", HIP_CLR_GREEN,
                    "OK %d players written to shared memory by HIP (PID %d)",
                    state.player_count, getpid());
            }
            pthread_mutex_unlock(&state.state_mutex);
            HIP_LOG("MUTEX", HIP_CLR_MAGENTA,
                "pthread_mutex_unlock(&state_mutex) - released lock");
        }

        HIP_LOG("IPC", HIP_CLR_CYAN,
            "HIP (PID %d)  Arbiter (PID %d) connected via shared memory at %p",
            getpid(), state.arbiter_pid, (void*)&state);

        pthread_mutex_lock(&state.state_mutex);
        const int total_players = state.player_count;
        const int p2_controlled = state.player2_controlled_id;
        pthread_mutex_unlock(&state.state_mutex);

        int thread_indices[kMaxPlayers] {};
        int thread_count = 0;

        if (assigned_player_mode == 2) {
            if (p2_controlled >= 0 && p2_controlled < total_players) {
                thread_indices[0] = p2_controlled;
                thread_count = 1;
            }
        } else if (assigned_player_mode == 1) {
            for (int i = 0; i < total_players; ++i) {
                if (i != p2_controlled) {
                    thread_indices[thread_count++] = i;
                }
            }
        } else {
            for (int i = 0; i < total_players; ++i) {
                thread_indices[thread_count] = i;
                ++thread_count;
            }
        }

        pthread_t player_threads[kMaxPlayers] {};
        PlayerThreadContext player_contexts[kMaxPlayers] {};
        for (int t = 0; t < thread_count; ++t) {
            const int pi = thread_indices[t];
            player_contexts[t].state = &state;
            player_contexts[t].player_index = pi;
            HIP_LOG("THREAD", HIP_CLR_MAGENTA,
                // Spawns a new POSIX thread for concurrent execution.
                "Creating player thread for player %d with pthread_create()...", pi);
            // Spawns a new POSIX thread for concurrent execution.
            if (pthread_create(&player_threads[t], nullptr, player_thread_loop, &player_contexts[t]) != 0) {
                g_running = 0;
                for (int joined = 0; joined < t; ++joined)
                    // Blocks until the specified thread completes.
                    pthread_join(player_threads[joined], nullptr);
                // Detaches the shared memory segment.
                detach_shared_memory(shm, false);
                std::cerr << "HIP failed: pthread_create failed for player thread.\n";
                return 1;
            }
            HIP_LOG("THREAD", HIP_CLR_GREEN,
                "OK Player thread for player %d created  [TID=0x%lx]", pi, (unsigned long)player_threads[t]);
        }
        HIP_LOG("PROC", HIP_CLR_BLUE,
            "HIP running with %d player threads + main thread = %d total threads",
            thread_count, thread_count + 1);

        while (g_running) {
            sleep(1);
            pthread_mutex_lock(&state.state_mutex);
            const GamePhase cur_phase = state.phase;
            const pid_t arbiter_pid = state.arbiter_pid;
            pthread_mutex_unlock(&state.state_mutex);
            if ((cur_phase == GamePhase::Quit ||
                 cur_phase == GamePhase::Victory ||
                 cur_phase == GamePhase::Defeat) && !g_quit_sent) {
                g_quit_sent = 1;
                if (cur_phase == GamePhase::Victory || cur_phase == GamePhase::Defeat) {
                    HIP_LOG("PROC", HIP_CLR_YELLOW, "Game concluded! Delaying shutdown to show UI...");
                    sleep(4);
                }
                if (arbiter_pid > 0 && assigned_player_mode != 2) {
                    HIP_LOG("SIGNAL", HIP_CLR_YELLOW,
                        "Sending SIGTERM to Arbiter (PID %d) - quit condition met", arbiter_pid);
                    // Sends SIGTERM signal to gracefully terminate the process.
                    kill(arbiter_pid, SIGTERM);
                }
                g_running = 0;
            }
        }

        HIP_LOG("THREAD", HIP_CLR_YELLOW, "Joining %d player threads...", thread_count);
        for (int t = 0; t < thread_count; ++t)
            // Blocks until the specified thread completes.
            pthread_join(player_threads[t], nullptr);
        HIP_LOG("THREAD", HIP_CLR_GREEN, "OK All player threads joined");

        HIP_LOG("SHM", HIP_CLR_YELLOW, "Detaching shared memory (not unlinking - Arbiter owns it)...");
        // Detaches the shared memory segment.
        detach_shared_memory(shm, false);
        HIP_LOG("PROC", HIP_CLR_BLUE,
            "");
        HIP_LOG("PROC", HIP_CLR_BLUE,
            "  HIP EXITED CLEANLY   PID = %d", getpid());
        HIP_LOG("PROC", HIP_CLR_BLUE,
            "");
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "HIP failed: " << ex.what() << '\n';
        return 1;
    }
}
