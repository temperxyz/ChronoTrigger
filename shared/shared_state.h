#pragma once

#include "actions.h"
#include "constants.h"
#include "entity.h"

#include <pthread.h>
#include <sys/types.h>

namespace chrono_rift {

enum class GamePhase : unsigned char {
    Boot = 0,
    PartySetup,
    Running,
    Victory,
    Defeat,
    Quit,
    Shutdown,
};

struct ArtifactRecord {
    bool present {false};
    int owner_id {-1};
    int waiting_entity_id {-1};
    bool locked {false};
};

struct WeaponDrop {
    bool active {false};
    WeaponId weapon_id {WeaponId::None};
    int recipient_id {-1};
    float position_x {0.0f};
    float position_y {0.0f};
    long long drop_epoch_ms {0};
};

struct SharedState {
    unsigned int version {kSharedMemoryVersion};
    bool initialized {false};
    GamePhase phase {GamePhase::Boot};

    int player_count {0};
    int enemy_count {0};
    int selected_party_size {0};
    int kill_count {0};
    int active_entity_id {-1};
    int p2_active_entity_id {-1};
    int last_activated_entity_id {-1};
    bool quit_requested {false};

    pid_t arbiter_pid {0};
    pid_t hip_pid {0};
    pid_t hip2_pid {0};
    pid_t asp_pid {0};

    unsigned long long scheduler_tick {0};
    unsigned long long active_since_tick {0};
    long long active_since_epoch_ms {0};
    long long last_stamina_epoch_ms {0};
    bool eclipse_relic_spawned {false};
    long long battle_start_epoch_ms {0};
    unsigned int random_seed {0};
    bool input_up {false};
    bool input_down {false};
    bool input_left {false};
    bool input_right {false};
    bool input_running {false};
    bool command_attack {false};
    bool command_exhaust {false};
    bool command_weapon {false};
    bool command_swap {false};
    bool command_heal {false};
    bool command_pick {false};
    bool command_drop {false};
    bool command_swap_out {false};
    bool command_skip {false};
    bool swap_ui_open {false};
    int swap_ui_phase {0};
    int swap_ui_cursor {0};
    int swap_ui_selected_storage_index {-1};
    int swap_ui_selected_inv_index {-1};
    bool p2_swap_ui_open {false};
    int p2_swap_ui_phase {0};
    int p2_swap_ui_cursor {0};
    int p2_swap_ui_selected_storage_index {-1};
    int p2_swap_ui_selected_inv_index {-1};
    bool multiplayer_mode {false};
    int player2_controlled_id {1};
    bool p2_input_up {false};
    bool p2_input_down {false};
    bool p2_input_left {false};
    bool p2_input_right {false};
    bool p2_input_running {false};
    bool p2_command_attack {false};
    bool p2_command_exhaust {false};
    bool p2_command_weapon {false};
    bool p2_command_swap {false};
    bool p2_command_heal {false};
    bool p2_command_skip {false};
    bool use_interior_background {false};
    bool window_focused {true};
    int controlled_player_id {0};
    int hovered_enemy_id {0};
    int focus_player_id {0};
    int selected_enemy_id {0};
    bool asp_paused {false};
    bool ultimate_active {false};
    long long ultimate_end_epoch_ms {0};
    bool deadlock_detected {false};
    int last_stunned_entity_id {-1};
    long long last_stun_epoch_ms {0};
    int last_hit_actor_id {-1};
    int last_hit_target_id {-1};
    int last_hit_weapon_id {-1};
    int last_hit_damage {0};
    long long last_hit_epoch_ms {0};
    int last_ui_event {kUiEventNone};
    long long last_ui_event_epoch_ms {0};
    char status_text[kActionLogWidth] {};

    pthread_mutex_t state_mutex {};
    pthread_mutex_t artifact_mutex {};
    pthread_mutex_t log_mutex {};

    EntityRuntime players[kMaxPlayers] {};
    EntityRuntime enemies[kMaxEnemies] {};
    ArtifactRecord artifacts[kArtifactCount] {};
    WeaponDrop pending_drops[kMaxPendingDrops] {};

    ActionRequest player_action {};
    ActionRequest p2_action {};
    ActionRequest enemy_action {};

    char action_log[kActionLogLines][kActionLogWidth] {};
    int action_log_head {0};
};

}
