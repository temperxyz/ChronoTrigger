#pragma once

namespace chrono_rift {

enum class ActionType : unsigned char {
    None = 0,
    AttackStrike,
    AttackExhaust,
    UseWeapon,
    SwapIn,
    SwapOut,
    Heal,
    Skip,
    Ultimate,
};

enum class ActionOwner : unsigned char {
    None = 0,
    Player,
    Enemy,
};

enum class ActionStatus : unsigned char {
    Empty = 0,
    Pending,
    Claimed,
    Resolved,
    Rejected,
};

struct ActionRequest {
    ActionType type {ActionType::None};
    ActionOwner owner_kind {ActionOwner::None};
    int actor_id {-1};
    int target_id {-1};
    int weapon_id {-1};
    int storage_index {-1};
    unsigned long long issued_tick {0};
    ActionStatus status {ActionStatus::Empty};
};

}
