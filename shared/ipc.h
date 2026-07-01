#pragma once

#include "shared_state.h"

#include <fcntl.h>
#include <stdexcept>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>

namespace chrono_rift {

#define IPC_CLR_RESET   "\033[0m"
#define IPC_CLR_CYAN    "\033[36m"
#define IPC_CLR_GREEN   "\033[32m"
#define IPC_CLR_YELLOW  "\033[33m"
#define IPC_CLR_MAGENTA "\033[35m"
#define IPC_CLR_BOLD    "\033[1m"
#define IPC_CLR_DIM     "\033[2m"

#define IPC_LOG(tag, color, fmt, ...) \
    fprintf(stderr, color "[%s] " IPC_CLR_RESET fmt "\n", tag, ##__VA_ARGS__)

struct SharedMemoryHandle {
    int fd {-1};
    SharedState* state {nullptr};
    bool creator {false};
};

inline void initialize_process_shared_mutex(pthread_mutex_t* mutex) {
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    // Configures the mutex for cross-process synchronization.
    pthread_mutexattr_setpshared(&attr, PTHREAD_PROCESS_SHARED);
    pthread_mutex_init(mutex, &attr);
    pthread_mutexattr_destroy(&attr);
    IPC_LOG("MUTEX", IPC_CLR_MAGENTA,
        "pthread_mutex_init(%p, PTHREAD_PROCESS_SHARED)  [PID %d]",
        (void*)mutex, getpid());
}


inline void clear_shared_state(SharedState& state) {
    SharedState empty {};
    state = empty;
}

inline void initialize_shared_state_layout(SharedState& state) {
    IPC_LOG("SHM", IPC_CLR_CYAN,
        "");
    IPC_LOG("SHM", IPC_CLR_CYAN,
        "Initializing SharedState layout  (sizeof = %zu bytes, PID %d)",
        sizeof(SharedState), getpid());
    IPC_LOG("SHM", IPC_CLR_CYAN,
        "");

    clear_shared_state(state);
    state.version = kSharedMemoryVersion;
    state.phase = GamePhase::Boot;
    state.active_entity_id = -1;

    IPC_LOG("SHM", IPC_CLR_CYAN,
        "  SharedState version = %u, phase = Boot, active_entity = -1",
        kSharedMemoryVersion);

    IPC_LOG("SYNC", IPC_CLR_YELLOW,
        " Initializing process-shared synchronization primitives ");
    initialize_process_shared_mutex(&state.state_mutex);
    initialize_process_shared_mutex(&state.artifact_mutex);
    initialize_process_shared_mutex(&state.log_mutex);

    for (int i = 0; i < kArtifactCount; ++i) {
        state.artifacts[i].present = (i < 2);
        state.artifacts[i].owner_id = -1;
        state.artifacts[i].waiting_entity_id = -1;
        state.artifacts[i].locked = false;
    }

    state.initialized = true;
    IPC_LOG("SHM", IPC_CLR_GREEN,
        "SharedState fully initialized - ready for multi-process access");
    IPC_LOG("SHM", IPC_CLR_CYAN,
        "");
}

inline SharedMemoryHandle attach_shared_memory(bool create_if_missing) {
    SharedMemoryHandle handle {};

    IPC_LOG("SHM", IPC_CLR_CYAN,
        "");
    IPC_LOG("SHM", IPC_CLR_CYAN,
        "  attach_shared_memory(create=%s)  PID %d",
        create_if_missing ? "true" : "false", getpid());
    IPC_LOG("SHM", IPC_CLR_CYAN,
        "  Segment name: \"%s\"   Size: %zu bytes",
        kSharedMemoryName, sizeof(SharedState));

    if (create_if_missing) {
        // Removes the shared memory segment from the OS.
        shm_unlink(kSharedMemoryName);
        IPC_LOG("SHM", IPC_CLR_YELLOW,
            // Removes the shared memory segment from the OS.
            "  shm_unlink(\"%s\") - cleared any stale segment",
            kSharedMemoryName);
    }

    int flags = O_RDWR;
    if (create_if_missing) {
        flags |= O_CREAT;
    }

    IPC_LOG("SHM", IPC_CLR_GREEN,
        // Creates or opens a POSIX shared memory segment for IPC.
        "  shm_open(\"%s\", %s, 0666)",
        kSharedMemoryName,
        create_if_missing ? "O_RDWR|O_CREAT" : "O_RDWR");

    // Creates or opens a POSIX shared memory segment for IPC.
    handle.fd = shm_open(kSharedMemoryName, flags, 0666);
    if (handle.fd == -1) {
        IPC_LOG("SHM", IPC_CLR_YELLOW,
            "  FAIL shm_open FAILED: %s", strerror(errno));
        throw std::runtime_error("shm_open failed");
    }
    IPC_LOG("SHM", IPC_CLR_GREEN,
        "  OK shm_open returned fd=%d", handle.fd);

    if (create_if_missing) {
        handle.creator = true;
        IPC_LOG("SHM", IPC_CLR_GREEN,
            "  ftruncate(fd=%d, size=%zu)", handle.fd, sizeof(SharedState));
        if (ftruncate(handle.fd, sizeof(SharedState)) == -1) {
            close(handle.fd);
            throw std::runtime_error("ftruncate failed");
        }
        IPC_LOG("SHM", IPC_CLR_GREEN,
            "  OK ftruncate succeeded - segment sized to %zu bytes",
            sizeof(SharedState));
    }

    IPC_LOG("SHM", IPC_CLR_GREEN,
        // Maps the shared memory segment into the process address space.
        "  mmap(NULL, %zu, PROT_READ|PROT_WRITE, MAP_SHARED, fd=%d, 0)",
        sizeof(SharedState), handle.fd);

    // Maps the shared memory segment into the process address space.
    void* mapped = mmap(nullptr, sizeof(SharedState), PROT_READ | PROT_WRITE, MAP_SHARED, handle.fd, 0);
    if (mapped == MAP_FAILED) {
        close(handle.fd);
        IPC_LOG("SHM", IPC_CLR_YELLOW,
            "  FAIL mmap FAILED: %s", strerror(errno));
        throw std::runtime_error("mmap failed");
    }

    handle.state = static_cast<SharedState*>(mapped);
    IPC_LOG("SHM", IPC_CLR_GREEN,
        "  OK mmap returned address %p", mapped);

    if (handle.creator || !handle.state->initialized) {
        IPC_LOG("SHM", IPC_CLR_CYAN,
            "  First attach - running initialize_shared_state_layout()");
        initialize_shared_state_layout(*handle.state);
    } else {
        IPC_LOG("SHM", IPC_CLR_CYAN,
            "  Attached to existing initialized segment (version=%u)",
            handle.state->version);
    }

    IPC_LOG("SHM", IPC_CLR_GREEN,
        "  OK Shared memory attached successfully by PID %d", getpid());
    IPC_LOG("SHM", IPC_CLR_CYAN,
        "");

    return handle;
}

// Detaches the shared memory segment.
inline void detach_shared_memory(SharedMemoryHandle& handle, bool unlink_segment) {
    IPC_LOG("SHM", IPC_CLR_YELLOW,
        "Detaching shared memory  [PID %d, unlink=%s]",
        getpid(), unlink_segment ? "true" : "false");

    if (handle.state != nullptr) {
        IPC_LOG("SHM", IPC_CLR_YELLOW,
            "  munmap(%p, %zu)", (void*)handle.state, sizeof(SharedState));
        munmap(handle.state, sizeof(SharedState));
        handle.state = nullptr;
    }

    if (handle.fd != -1) {
        IPC_LOG("SHM", IPC_CLR_YELLOW,
            "  close(fd=%d)", handle.fd);
        close(handle.fd);
        handle.fd = -1;
    }

    if (unlink_segment) {
        IPC_LOG("SHM", IPC_CLR_YELLOW,
            // Removes the shared memory segment from the OS.
            "  shm_unlink(\"%s\") - removing POSIX shared memory object",
            kSharedMemoryName);
        // Removes the shared memory segment from the OS.
        shm_unlink(kSharedMemoryName);
    }
    IPC_LOG("SHM", IPC_CLR_GREEN,
        "  OK Shared memory detached by PID %d", getpid());
}

}