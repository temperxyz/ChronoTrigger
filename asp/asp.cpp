#include "../shared/common.h"

#include <chrono>
#include <csignal>
#include <iostream>
#include <random>
#include <cstdio>
#include <pthread.h>

#define ASP_CLR_RESET   "\033[0m"
#define ASP_CLR_RED     "\033[31m"
#define ASP_CLR_GREEN   "\033[32m"
#define ASP_CLR_YELLOW  "\033[33m"
#define ASP_CLR_BLUE    "\033[34m"
#define ASP_CLR_MAGENTA "\033[35m"
#define ASP_CLR_CYAN    "\033[36m"
#define ASP_CLR_BOLD    "\033[1m"
#define ASP_CLR_DIM     "\033[2m"

#define ASP_LOG(tag, color, fmt, ...) \
    fprintf(stderr, color ASP_CLR_BOLD "[ASP|" tag "]" ASP_CLR_RESET " " fmt "\n", ##__VA_ARGS__)

namespace chrono_rift {
namespace {

volatile sig_atomic_t g_running = 1;
volatile sig_atomic_t g_signal_pulse = 0;

struct EnemyThreadContext {
    SharedState* state {nullptr};
    int enemy_index {0};
};

const float kEnemyZoneMinY = 240.0f;
const float kEnemyZoneMaxY = 680.0f;
const float kEnemyApproachSpeed = 110.0f;
const float kEnemyRetreatSpeed = 60.0f;
const float kEnemyOrbitSpeed = 55.0f;
const float kEnemyLeashDistance = 300.0f;
const float kEnemyAttackDistX = 60.0f;
const float kEnemyAttackDistY = 90.0f;
const float kEnemyMeleeOffsetX = 58.0f;
const float kEnemyMeleeOffsetY = 26.0f;
const float kIdleFrameRate = 0.18f;

void copy_label(char* dst, int cap, const char* src) {
    int i = 0;
    while (i + 1 < cap && src[i] != '\0') { dst[i] = src[i]; ++i; }
    dst[i] = '\0';
}

void handle_shutdown_signal(int sig) {
    g_running = 0;
    fprintf(stderr, ASP_CLR_RED ASP_CLR_BOLD "[ASP|SIGNAL]" ASP_CLR_RESET " Received signal %d (shutdown) - PID %d\n", sig, getpid());
}
void handle_stun_signal(int sig) {
    g_signal_pulse = 1;
    fprintf(stderr, ASP_CLR_YELLOW ASP_CLR_BOLD "[ASP|SIGNAL]" ASP_CLR_RESET " Received SIGUSR1 (%d) - stun pulse from Arbiter! PID %d\n", sig, getpid());
}

float absolute_float(float v) { return v < 0.0f ? -v : v; }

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

bool tick_anim(EntityRuntime& e, float dt, int frame_count) {
    e.anim_timer += dt;
    if (e.anim_timer >= e.anim_frame_duration) {
        e.anim_timer = 0.0f;
        e.anim_frame = (e.anim_frame + 1) % frame_count;
        return true;
    }
    return false;
}

int choose_target_player(const SharedState& state, [[maybe_unused]] const EntityRuntime& enemy) {
    if (state.active_entity_id >= 0 && state.active_entity_id < state.player_count &&
        state.players[state.active_entity_id].alive)
        return state.active_entity_id;

    if (state.controlled_player_id >= 0 && state.controlled_player_id < state.player_count &&
        state.players[state.controlled_player_id].alive)
        return state.controlled_player_id;

    for (int i = 0; i < state.player_count; ++i) {
        if (state.players[i].alive) return i;
    }
    return -1;
}

int frame_count_for_state(const EntityRuntime& enemy) {
    switch (enemy.visual_variant) {
        case 0:
            if (enemy.anim_state == AnimState::Walk) return 4;
            return 1;
        case 1:
            if (enemy.anim_state == AnimState::Walk) return 4;
            if (enemy.anim_state == AnimState::Attack) return 2;
            return 1;
        case 2:
            if (enemy.anim_state == AnimState::Attack) return 8;
            if (enemy.anim_state == AnimState::ArmsUp) return 2;
            if (enemy.anim_state == AnimState::Sing) return 4;
            if (enemy.anim_state == AnimState::Hit) return 2;
            return 1;
        default:
            return 1;
    }
}

void post_enemy_action(SharedState& state, const EntityRuntime& enemy, int target_id, ActionType type) {
    state.enemy_action.type = type;
    state.enemy_action.owner_kind = ActionOwner::Enemy;
    state.enemy_action.actor_id = enemy.id;
    state.enemy_action.target_id = target_id;
    state.enemy_action.weapon_id = static_cast<int>(WeaponId::None);
    state.enemy_action.storage_index = -1;
    state.enemy_action.issued_tick = state.scheduler_tick;
    state.enemy_action.status = ActionStatus::Pending;
    ASP_LOG("IPC", ASP_CLR_CYAN,
        "Enemy '%s'(id=%d) posted action type=%d target=%d -> shared memory  [PID %d, tick=%llu]",
        enemy.debug_name, enemy.id, static_cast<int>(type), target_id, getpid(), state.scheduler_tick);
}

void maybe_submit_enemy_action(SharedState& state, EntityRuntime& enemy, int enemy_index) {
    if (state.phase != GamePhase::Running) return;
    if (state.active_entity_id != (state.player_count + enemy_index)) return;
    if (!enemy.alive || enemy.stunned) return;
    if (enemy.stamina < enemy.max_stamina) return;
    if (state.enemy_action.status == ActionStatus::Pending ||
        state.enemy_action.status == ActionStatus::Claimed) return;
    {
        const long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        if (state.active_since_epoch_ms > 0 &&
            now_ms < state.active_since_epoch_ms + static_cast<long long>(kNpcAttackWindupSeconds) * 1000LL)
            return;
    }

    const int target_player = choose_target_player(state, enemy);
    if (target_player < 0) return;
    const EntityRuntime& player = state.players[target_player];
    const float pdx = player.position_x - enemy.position_x;
    const float pdy = player.position_y - enemy.position_y;
    const bool close_enough =
        absolute_float(pdx) < kEnemyAttackDistX &&
        absolute_float(pdy) < (enemy.airborne ? kEnemyAttackDistY + 20.0f : kEnemyAttackDistY);

    if (close_enough) {
        const bool low_stamina = enemy.stamina <= enemy.max_stamina / 4;
        const bool random_skip = (enemy.step_counter % 5) == 0;
        if (low_stamina || random_skip)
            post_enemy_action(state, enemy, target_player, ActionType::Skip);
        else
            post_enemy_action(state, enemy, target_player, ActionType::AttackStrike);
    }
    enemy.buffered_action = state.enemy_action;
}

void* enemy_thread_loop(void* raw_context) {
    EnemyThreadContext* context = static_cast<EnemyThreadContext*>(raw_context);
    SharedState* state = context->state;
    const int enemy_index = context->enemy_index;
    auto prev_tick = std::chrono::steady_clock::now();

    while (g_running) {
        // Acquires mutex to synchronize shared state access.
        pthread_mutex_lock(&state->state_mutex);
        const bool enabled = enemy_index < state->enemy_count;
        if (enabled && state->enemies[enemy_index].alive) {
            EntityRuntime& enemy = state->enemies[enemy_index];
            const auto cur_tick = std::chrono::steady_clock::now();
            const float dt =
                std::chrono::duration_cast<std::chrono::milliseconds>(cur_tick - prev_tick).count() / 1000.0f;
            prev_tick = cur_tick;

            ++enemy.step_counter;
            const int target_player = choose_target_player(*state, enemy);
            const bool currently_active = state->active_entity_id == (state->player_count + enemy_index);

            if (enemy.stunned && g_signal_pulse &&
                (state->player_count + enemy_index) == state->last_stunned_entity_id) {
                g_signal_pulse = 0;
                enemy.state = EntityState::Stunned;
                enemy.velocity_x = 0.0f;
                enemy.velocity_y = 0.0f;
                enemy.anim_state = AnimState::Hit;
                ASP_LOG("SIGNAL", ASP_CLR_YELLOW,
                    "Enemy '%s'(id=%d) stunned via SIGUSR1! Thread sleeping %ds  [TID=0x%lx]",
                    enemy.debug_name, enemy.id, kStunSeconds, (unsigned long)pthread_self());
                pthread_mutex_unlock(&state->state_mutex);

                sleep(kStunSeconds);

                // Acquires mutex to synchronize shared state access.
                pthread_mutex_lock(&state->state_mutex);
                if (enemy_index < state->enemy_count) {
                    state->enemies[enemy_index].stunned = false;
                    state->enemies[enemy_index].state = EntityState::WaitingForTurn;
                    state->enemies[enemy_index].anim_state = AnimState::Idle;
                    ASP_LOG("SIGNAL", ASP_CLR_GREEN,
                        "Enemy '%s' stun expired - thread resumed  [TID=0x%lx]",
                        state->enemies[enemy_index].debug_name, (unsigned long)pthread_self());
                }
                pthread_mutex_unlock(&state->state_mutex);
                prev_tick = std::chrono::steady_clock::now();
                usleep(18000);
                continue;
            } else if (enemy.stunned) {
                if (g_signal_pulse) g_signal_pulse = 0;
                enemy.state = EntityState::Stunned;
                enemy.velocity_x = 0.0f;
                enemy.velocity_y = 0.0f;
                enemy.anim_state = AnimState::Hit;
            } else {
                float formation_x = enemy.home_x;
                float formation_y = enemy.home_y;

                if (currently_active && target_player >= 0) {
                    const EntityRuntime& player = state->players[target_player];
                    const float side = (enemy.position_x < player.position_x) ? -1.0f : 1.0f;
                    enemy.target_x = clamp_float(player.position_x + side * kEnemyMeleeOffsetX, 80.0f, 1320.0f);
                    enemy.target_y = clamp_float(player.position_y - (enemy.airborne ? kEnemyMeleeOffsetY + 24.0f : kEnemyMeleeOffsetY),
                                                 kEnemyZoneMinY, kEnemyZoneMaxY);
                    enemy.state = EntityState::Ready;
                } else {
                    const float wx = static_cast<float>((enemy.step_counter + enemy_index * 7) % 90) / 90.0f;
                    const float wy = static_cast<float>((enemy.step_counter + enemy_index * 11) % 120) / 120.0f;
                    enemy.target_x = formation_x + (wx - 0.5f) * (enemy.airborne ? 74.0f : 36.0f);
                    enemy.target_y = formation_y + (wy - 0.5f) * (enemy.airborne ? 34.0f : 18.0f);
                    enemy.state = EntityState::WaitingForTurn;
                }

                float move_speed = kEnemyOrbitSpeed;
                if (currently_active) move_speed = kEnemyApproachSpeed;
                else if (enemy.state == EntityState::Ready) move_speed = kEnemyRetreatSpeed;

                const float step = move_speed * dt;
                const float delta_x = enemy.target_x - enemy.position_x;
                const float delta_y = enemy.target_y - enemy.position_y;
                enemy.position_x = approach_float(enemy.position_x, enemy.target_x, step);
                enemy.position_y = approach_float(enemy.position_y, enemy.target_y, step * 0.85f);
                enemy.position_x = clamp_float(enemy.position_x, enemy.patrol_min_x, enemy.patrol_max_x);
                enemy.position_y = clamp_float(enemy.position_y, kEnemyZoneMinY, kEnemyZoneMaxY);

                enemy.velocity_x = delta_x;
                enemy.velocity_y = delta_y;
                if (target_player >= 0)
                    enemy.facing_left = state->players[target_player].position_x < enemy.position_x;

                enemy.anim_state = currently_active ? AnimState::Attack : AnimState::Walk;
                if (currently_active)
                    maybe_submit_enemy_action(*state, enemy, enemy_index);
            }

            tick_anim(enemy, dt, frame_count_for_state(enemy));
        }
        pthread_mutex_unlock(&state->state_mutex);
        usleep(18000);
    }
    return nullptr;
}

void seed_enemies(SharedState& state) {
    const unsigned int kRollSeed = 240764u;
    const int kLast2Digits = static_cast<int>(kRollSeed % 100);
    const int kSecondLastDigit = static_cast<int>((kRollSeed / 10) % 10);
    const int enemy_damage = kSecondLastDigit + 10;

    const char* enemy_type_names[] = {"Gato", "Nu", "Proto-4"};
    const int kTypeCount = 3;

    std::mt19937 rng(static_cast<std::mt19937::result_type>(kRollSeed + 99));

    std::uniform_int_distribution<int> count_dist(kMinEnemies, kMaxEnemies);
    const int enemy_count = count_dist(rng);
    state.enemy_count = enemy_count;

    std::uniform_int_distribution<int> hp_dist(50, 200);
    std::uniform_int_distribution<int> speed_dist(10, 30);

    const float screen_margin = 140.0f;
    const float usable_width = 1200.0f - screen_margin;
    const float spacing = (enemy_count > 1) ? usable_width / static_cast<float>(enemy_count - 1) : 0.0f;

    ASP_LOG("STATS", ASP_CLR_GREEN,
        "Roll number 24i-0764 -> seed=%u, last2=%d, secondLast=%d",
        kRollSeed, kLast2Digits, kSecondLastDigit);
    ASP_LOG("STATS", ASP_CLR_GREEN,
        "Enemy formulas: HP = %d + random(50,200), Damage = %d + 10 = %d, Speed = random(10,30)",
        kLast2Digits, kSecondLastDigit, enemy_damage);
    ASP_LOG("STATS", ASP_CLR_GREEN,
        "Enemy count randomized: %d (range 2-%d)", enemy_count, kMaxEnemies);

    for (int i = 0; i < enemy_count; ++i) {
        EntityRuntime& enemy = state.enemies[i];
        enemy.id = i;
        enemy.kind = EntityKind::Enemy;
        enemy.owner_pid = getpid();
        enemy.hp = kLast2Digits + hp_dist(rng);
        enemy.max_hp = enemy.hp;
        enemy.damage = enemy_damage;
        enemy.speed = speed_dist(rng);
        enemy.stamina = 0;
        enemy.max_stamina = kEnemyMaxStamina;
        enemy.alive = true;
        enemy.stunned = false;
        enemy.state = EntityState::WaitingForTurn;
        enemy.anim_state = AnimState::Idle;
        enemy.anim_frame = 0;
        enemy.anim_timer = 0.0f;
        enemy.anim_frame_duration = kIdleFrameRate;

        const float sx = screen_margin + spacing * static_cast<float>(i);
        const float sy = 290.0f + static_cast<float>(i % 3) * 20.0f;
        enemy.home_x = sx;
        enemy.home_y = sy;
        enemy.position_x = sx;
        enemy.position_y = sy;
        enemy.patrol_min_x = 120.0f;
        enemy.patrol_max_x = 1200.0f;
        enemy.patrol_min_y = kEnemyZoneMinY;
        enemy.patrol_max_y = kEnemyZoneMaxY;
        enemy.velocity_x = 0.0f;
        enemy.velocity_y = 0.0f;
        enemy.airborne = (i % kTypeCount == 2);
        enemy.facing_left = true;
        enemy.visual_variant = i % kTypeCount;
        enemy.step_counter = i * 12;
        enemy.target_x = sx;
        enemy.target_y = sy;
        enemy.intent_timer = 0.0f;
        enemy.buffered_action = ActionRequest {};
        copy_label(enemy.debug_name, kSpriteLabelWidth, enemy_type_names[i % kTypeCount]);

        ASP_LOG("STATS", ASP_CLR_CYAN,
            "Enemy '%s' [%d] -> HP=%d, Damage=%d, Speed=%d (roll-seeded)",
            enemy_type_names[i % kTypeCount], i, enemy.hp, enemy.damage, enemy.speed);
    }
}

}
}

int main(int, char**) {
    using namespace chrono_rift;

    // Registers an asynchronous signal handler.
    std::signal(SIGINT, handle_shutdown_signal);
    // Registers an asynchronous signal handler.
    std::signal(SIGTERM, handle_shutdown_signal);
    // Registers an asynchronous signal handler.
    std::signal(SIGUSR1, handle_stun_signal);

    ASP_LOG("PROC", ASP_CLR_RED,
        "");
    ASP_LOG("PROC", ASP_CLR_RED,
        "  ASP (Adversarial Strategic Process) STARTED   PID = %d", getpid());
    ASP_LOG("PROC", ASP_CLR_RED,
        "");
    ASP_LOG("SIGNAL", ASP_CLR_YELLOW,
        "Registered: SIGINT,SIGTERM -> shutdown; SIGUSR1 -> stun pulse from Arbiter");
    ASP_LOG("SIGNAL", ASP_CLR_YELLOW,
        "Note: Arbiter can send SIGSTOP/SIGCONT to pause/resume this entire process (ultimate ability)");

    try {
        ASP_LOG("SHM", ASP_CLR_CYAN,
            "Attaching to Arbiter's POSIX shared memory segment...");
        // Attaches the process to the shared memory segment.
        SharedMemoryHandle shm = attach_shared_memory(false);
        SharedState& state = *shm.state;

        ASP_LOG("MUTEX", ASP_CLR_MAGENTA,
            "pthread_mutex_lock(&state_mutex) - writing asp_pid into shared memory");
        pthread_mutex_lock(&state.state_mutex);
        state.asp_pid = getpid();
        if (state.enemy_count == 0) {
            ASP_LOG("SHM", ASP_CLR_CYAN,
                "Seeding enemies into shared memory...");
            seed_enemies(state);
            ASP_LOG("SHM", ASP_CLR_GREEN,
                "OK %d enemies written to shared memory by ASP (PID %d)",
                state.enemy_count, getpid());
        }
        pthread_mutex_unlock(&state.state_mutex);
        ASP_LOG("MUTEX", ASP_CLR_MAGENTA,
            "pthread_mutex_unlock(&state_mutex) - released lock");

        ASP_LOG("IPC", ASP_CLR_CYAN,
            "ASP (PID %d)  Arbiter (PID %d) connected via shared memory at %p",
            getpid(), state.arbiter_pid, (void*)&state);

        pthread_mutex_lock(&state.state_mutex);
        const int thread_count = state.enemy_count;
        pthread_mutex_unlock(&state.state_mutex);

        pthread_t enemy_threads[kMaxEnemies] {};
        EnemyThreadContext enemy_contexts[kMaxEnemies] {};
        for (int i = 0; i < thread_count; ++i) {
            enemy_contexts[i].state = &state;
            enemy_contexts[i].enemy_index = i;
            ASP_LOG("THREAD", ASP_CLR_MAGENTA,
                // Spawns a new POSIX thread for concurrent execution.
                "Creating enemy thread %d with pthread_create()...", i);
            // Spawns a new POSIX thread for concurrent execution.
            if (pthread_create(&enemy_threads[i], nullptr, enemy_thread_loop, &enemy_contexts[i]) != 0) {
                g_running = 0;
                for (int joined = 0; joined < i; ++joined)
                    // Blocks until the specified thread completes.
                    pthread_join(enemy_threads[joined], nullptr);
                // Detaches the shared memory segment.
                detach_shared_memory(shm, false);
                std::cerr << "ASP failed: pthread_create failed for enemy thread.\n";
                return 1;
            }
            ASP_LOG("THREAD", ASP_CLR_GREEN,
                "OK Enemy thread %d created  [TID=0x%lx]", i, (unsigned long)enemy_threads[i]);
        }
        ASP_LOG("PROC", ASP_CLR_RED,
            "ASP running with %d enemy threads + main thread = %d total threads",
            thread_count, thread_count + 1);

        while (g_running)
            sleep(1);

        ASP_LOG("THREAD", ASP_CLR_YELLOW, "Joining %d enemy threads...", thread_count);
        for (int i = 0; i < thread_count; ++i)
            // Blocks until the specified thread completes.
            pthread_join(enemy_threads[i], nullptr);
        ASP_LOG("THREAD", ASP_CLR_GREEN, "OK All enemy threads joined");

        ASP_LOG("SHM", ASP_CLR_YELLOW, "Detaching shared memory (not unlinking - Arbiter owns it)...");
        // Detaches the shared memory segment.
        detach_shared_memory(shm, false);
        ASP_LOG("PROC", ASP_CLR_RED,
            "");
        ASP_LOG("PROC", ASP_CLR_RED,
            "  ASP EXITED CLEANLY   PID = %d", getpid());
        ASP_LOG("PROC", ASP_CLR_RED,
            "");
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "ASP failed: " << ex.what() << '\n';
        return 1;
    }
}
