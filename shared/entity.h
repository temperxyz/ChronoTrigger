#pragma once

#include "actions.h"
#include "constants.h"
#include "weapons.h"

#include <sys/types.h>

namespace chrono_rift {

enum class EntityKind : unsigned char {
    Player = 0,
    Enemy,
};

enum class EntityState : unsigned char {
    Idle = 0,
    WaitingForTurn,
    Ready,
    Acting,
    Stunned,
    Defeated,
};

enum class AnimState : unsigned char {
    Idle = 0,
    Walk,
    Attack,
    ArmsUp,
    Sing,
    Hit,
};

struct EntityRuntime {
    int id {-1};
    EntityKind kind {EntityKind::Player};
    pid_t owner_pid {0};
    unsigned long long owner_thread_tag {0};
    int hp {0};
    int max_hp {0};
    int damage {0};
    int speed {0};
    int stamina {0};
    int max_stamina {0};
    bool alive {false};
    bool stunned {false};
    bool wants_turn {false};
    long long stun_end_epoch_ms {0};
    EntityState state {EntityState::Idle};
    float home_x {0.0f};
    float home_y {0.0f};
    float position_x {0.0f};
    float position_y {0.0f};
    float velocity_x {0.0f};
    float velocity_y {0.0f};
    float patrol_min_x {0.0f};
    float patrol_max_x {0.0f};
    float patrol_min_y {0.0f};
    float patrol_max_y {0.0f};
    float target_x {0.0f};
    float target_y {0.0f};
    float intent_timer {0.0f};
    bool airborne {false};
    bool facing_left {false};
    int visual_variant {0};
    int step_counter {0};

    AnimState anim_state {AnimState::Idle};
    int anim_frame {0};
    float anim_timer {0.0f};
    float anim_frame_duration {0.12f};

    char debug_name[kSpriteLabelWidth] {};
    ActionRequest buffered_action {};
    InventoryItem inventory[kInventorySlots] {};
    InventoryItem long_term_storage[kStorageCapacity] {};
    bool held_artifacts[kArtifactCount] {};
};

}
