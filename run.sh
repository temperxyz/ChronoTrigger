#!/usr/bin/env bash

set -e

ROOT_DIR="$(cd "$(dirname "$0")" && pwd)"
LOG_DIR="$ROOT_DIR/logs"

mkdir -p "$LOG_DIR"

cd "$ROOT_DIR"

if [ ! -x "$ROOT_DIR/bin/arbiter" ] || [ ! -x "$ROOT_DIR/bin/hip" ] || [ ! -x "$ROOT_DIR/bin/asp" ]; then
    echo "Build files are missing. Run 'make' first."
    exit 1
fi

pkill -f "/bin/arbiter" 2>/dev/null || true
pkill -f "/bin/hip" 2>/dev/null || true
pkill -f "/bin/asp" 2>/dev/null || true

# ─── Colors ───────────────────────────────────────────────────────────────────
C_RESET="\033[0m"
C_BOLD="\033[1m"
C_DIM="\033[2m"
C_RED="\033[31m"
C_GREEN="\033[32m"
C_YELLOW="\033[33m"
C_BLUE="\033[34m"
C_MAGENTA="\033[35m"
C_CYAN="\033[36m"
C_WHITE="\033[37m"

clear
echo ""
echo -e "${C_BOLD}${C_CYAN}╔══════════════════════════════════════════════════════════════════════════════╗${C_RESET}"
echo -e "${C_BOLD}${C_CYAN}║${C_RESET}${C_BOLD}${C_WHITE}            CHRONO RIFT — Operating System Concepts Demo                    ${C_RESET}${C_BOLD}${C_CYAN}║${C_RESET}"
echo -e "${C_BOLD}${C_CYAN}║${C_RESET}${C_DIM}           CS2006 - BSCS - Spring 2026 — Roll No: 24i-0764                ${C_RESET}${C_BOLD}${C_CYAN}║${C_RESET}"
echo -e "${C_BOLD}${C_CYAN}╚══════════════════════════════════════════════════════════════════════════════╝${C_RESET}"
echo ""
echo -e "${C_BOLD}${C_YELLOW}┌──────────────────────────────────────────────────────────────────────────────┐${C_RESET}"
echo -e "${C_BOLD}${C_YELLOW}│                      OS CONCEPTS DEMONSTRATED                               │${C_RESET}"
echo -e "${C_BOLD}${C_YELLOW}├──────────────────────────────────────────────────────────────────────────────┤${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}                                                                              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}  ${C_BOLD}${C_GREEN}1. PROCESSES (Multi-Process Architecture)${C_RESET}                                    ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_CYAN}Arbiter${C_RESET}  — Parent/scheduler process (creates shared memory)              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_BLUE}HIP${C_RESET}      — Human Input Process (player logic, separate binary)           ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_RED}ASP${C_RESET}      — Adversarial Strategic Process (enemy AI, separate binary)      ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}                                                                              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}  ${C_BOLD}${C_GREEN}2. INTER-PROCESS COMMUNICATION (IPC)${C_RESET}                                        ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_MAGENTA}POSIX Shared Memory${C_RESET} — /chrono_rift_shared_state                         ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}       shm_open() + mmap() → all 3 processes read/write same memory           ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_MAGENTA}Communication Flow:${C_RESET}                                                      ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}       HIP writes player actions → shared memory → Arbiter resolves            ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}       ASP writes enemy  actions → shared memory → Arbiter resolves            ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}       Arbiter writes game state → shared memory → HIP/ASP read                ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}                                                                              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}  ${C_BOLD}${C_GREEN}3. THREADS (pthread_create / pthread_join)${C_RESET}                                  ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_CYAN}Arbiter threads:${C_RESET}  Main + Renderer + Deadlock Monitor = 3 threads          ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_BLUE}HIP threads:${C_RESET}      Main + 1 thread per player (up to 4) = 5 threads        ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_RED}ASP threads:${C_RESET}      Main + 1 thread per enemy  (up to 9) = 10 threads       ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     Total possible: up to ${C_BOLD}18 concurrent threads${C_RESET} across 3 processes            ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}                                                                              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}  ${C_BOLD}${C_GREEN}4. SYNCHRONIZATION (Mutual Exclusion)${C_RESET}                                       ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_MAGENTA}state_mutex${C_RESET}    — protects entire game state (cross-process)              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_MAGENTA}artifact_mutex${C_RESET} — protects artifact lock/unlock (resource contention)    ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_MAGENTA}log_mutex${C_RESET}      — protects action log writes (producer-consumer)         ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     All mutexes: PTHREAD_PROCESS_SHARED (work across processes)               ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}                                                                              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}  ${C_BOLD}${C_GREEN}5. SIGNALS (Inter-Process Signaling)${C_RESET}                                        ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_RED}SIGUSR1${C_RESET}  — Arbiter → HIP/ASP: stun an entity (sleep 3s)                  ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_RED}SIGSTOP${C_RESET}  — Arbiter → ASP: freeze entire enemy process (Ultimate)         ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_RED}SIGCONT${C_RESET}  — Arbiter → ASP: resume enemy process after pause               ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_RED}SIGALRM${C_RESET}  — Timer self-signal: triggers SIGCONT after N seconds            ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_RED}SIGTERM${C_RESET}  — Graceful shutdown signal between processes                     ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}                                                                              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}  ${C_BOLD}${C_GREEN}6. SCHEDULING (Priority-Based Turn System)${C_RESET}                                  ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_WHITE}Algorithm:${C_RESET} Stamina accumulates at rate = entity.speed                    ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_WHITE}Priority:${C_RESET}  Higher speed → fills stamina bar faster → acts sooner         ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_WHITE}Chrono (Player) speed = 100/party_size${C_RESET} (highest in small party)          ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_WHITE}Timeout:${C_RESET}   Player=30s, Enemy=3s (preemption on inactivity)               ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}                                                                              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}  ${C_BOLD}${C_GREEN}7. DEADLOCK DETECTION & RECOVERY${C_RESET}                                             ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_WHITE}Resource:${C_RESET}  3 Artifacts (Solar Core, Lunar Blade, Eclipse Relic)           ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_WHITE}Detection:${C_RESET} Wait-for cycle in artifact ownership graph                    ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_WHITE}Recovery:${C_RESET}  Arbiter forcibly transfers artifact to break cycle             ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_WHITE}Monitor:${C_RESET}   Dedicated deadlock-monitor thread (polls every 150ms)         ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}                                                                              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}  ${C_BOLD}${C_GREEN}8. MEMORY MANAGEMENT (Inventory System)${C_RESET}                                     ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_WHITE}Inventory:${C_RESET}     20-slot contiguous array (like memory pages)              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_WHITE}Allocation:${C_RESET}    First-fit placement (weapons occupy N slots)              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_WHITE}Compaction:${C_RESET}    Defragments inventory on swap (like memory compaction)    ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}     ${C_WHITE}Long-term:${C_RESET}     16-slot storage (swap space / secondary storage)          ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}│${C_RESET}                                                                              ${C_YELLOW}│${C_RESET}"
echo -e "${C_YELLOW}└──────────────────────────────────────────────────────────────────────────────┘${C_RESET}"
echo ""

MULTIPLAYER=0
for arg in "$@"; do
    if [ "$arg" = "--multiplayer" ]; then
        MULTIPLAYER=1
    fi
done

# stdout → log files,  stderr → terminal (OS-concept diagnostics)
"$ROOT_DIR/bin/arbiter" >"$LOG_DIR/arbiter.log" &
ARBITER_PID=$!

sleep 1

if [ "$MULTIPLAYER" -eq 1 ]; then
    "$ROOT_DIR/bin/hip" --player 1 >"$LOG_DIR/hip.log" &
    HIP_PID=$!
    "$ROOT_DIR/bin/hip" --player 2 >"$LOG_DIR/hip2.log" &
    HIP2_PID=$!
else
    "$ROOT_DIR/bin/hip" >"$LOG_DIR/hip.log" &
    HIP_PID=$!
    HIP2_PID=""
fi

"$ROOT_DIR/bin/asp" >"$LOG_DIR/asp.log" &
ASP_PID=$!

echo -e "${C_BOLD}${C_GREEN}┌──────────────────────────────────────────────────────────────────────────────┐${C_RESET}"
echo -e "${C_BOLD}${C_GREEN}│                        ACTIVE PROCESS TABLE                                 │${C_RESET}"
echo -e "${C_BOLD}${C_GREEN}├──────────────────────────────────────────────────────────────────────────────┤${C_RESET}"
echo -e "${C_GREEN}│${C_RESET}  ${C_BOLD}${C_CYAN}Arbiter${C_RESET} (Parent Process)   PID = ${C_BOLD}$ARBITER_PID${C_RESET}"
echo -e "${C_GREEN}│${C_RESET}    Role: Scheduler + Game State Manager + Deadlock Monitor"
echo -e "${C_GREEN}│${C_RESET}    Threads: main, renderer, deadlock-monitor"
echo -e "${C_GREEN}│${C_RESET}"
echo -e "${C_GREEN}│${C_RESET}  ${C_BOLD}${C_BLUE}HIP${C_RESET} (Human Input Process)   PID = ${C_BOLD}$HIP_PID${C_RESET}"
echo -e "${C_GREEN}│${C_RESET}    Role: Player movement + action submission via shared memory"
echo -e "${C_GREEN}│${C_RESET}    Threads: main + 1 per player character"
if [ -n "$HIP2_PID" ] && [ "$HIP2_PID" != "" ]; then
echo -e "${C_GREEN}│${C_RESET}"
echo -e "${C_GREEN}│${C_RESET}  ${C_BOLD}${C_BLUE}HIP2${C_RESET} (Player 2 Process)     PID = ${C_BOLD}$HIP2_PID${C_RESET}"
echo -e "${C_GREEN}│${C_RESET}    Role: Second player control (separate process for P2)"
fi
echo -e "${C_GREEN}│${C_RESET}"
echo -e "${C_GREEN}│${C_RESET}  ${C_BOLD}${C_RED}ASP${C_RESET} (Adversarial Strategic)  PID = ${C_BOLD}$ASP_PID${C_RESET}"
echo -e "${C_GREEN}│${C_RESET}    Role: Enemy AI behavior + attack decisions via shared memory"
echo -e "${C_GREEN}│${C_RESET}    Threads: main + 1 per enemy (2-9 enemies)"
echo -e "${C_GREEN}├──────────────────────────────────────────────────────────────────────────────┤${C_RESET}"
echo -e "${C_GREEN}│${C_RESET}  ${C_BOLD}Shared Memory Segment:${C_RESET}  /chrono_rift_shared_state"
echo -e "${C_GREEN}│${C_RESET}  ${C_BOLD}IPC Method:${C_RESET}             POSIX shm_open() + mmap() (MAP_SHARED)"
echo -e "${C_GREEN}│${C_RESET}  ${C_BOLD}Synchronization:${C_RESET}        3 process-shared pthread mutexes"
echo -e "${C_GREEN}└──────────────────────────────────────────────────────────────────────────────┘${C_RESET}"
echo ""
if [ "$MULTIPLAYER" -eq 1 ]; then
    echo -e "${C_BOLD}${C_MAGENTA}  Multiplayer Mode:${C_RESET} HIP(PID $HIP_PID) owns P1 threads, HIP2(PID $HIP2_PID) owns P2 thread"
    echo ""
fi
echo -e "${C_BOLD}${C_WHITE}══════════════════════════════════════════════════════════════════════════════${C_RESET}"
echo -e "${C_BOLD}${C_WHITE}  LIVE OS ACTIVITY LOG — Signals, IPC, Scheduling, Threads, Mutexes below  ${C_RESET}"
echo -e "${C_BOLD}${C_WHITE}══════════════════════════════════════════════════════════════════════════════${C_RESET}"
echo ""

# Wait for all background processes so their stderr stays visible
wait

