#pragma once

#include <pthread.h>
#include <mqueue.h>
#include <signal.h>
#include "state_machine.hpp"


#define MSG_SIZE (sizeof(int))
#define PASSWORD_LENGTH 4

// Sent to the password thread instead of a digit when nothing was entered
// for too long. Must not be a value that the finger detector returns.
#define PASSWORD_IDLE_TIMEOUT 100

inline constexpr int FRAMES_THRESHOLD = 5;
inline constexpr int CALIBRATION_FRAMES = 45;

// Error signals. They are blocked in every thread and received with
// sigtimedwait, so no handler runs. Real-time signals are queued, so
// several errors at the same time are not merged.
#define SIGNAL_WORKER_ERROR (SIGRTMIN)     // worker -> watchdog, value: WorkerId
#define SIGNAL_LED_ERROR    (SIGRTMIN + 1) // watchdog -> LED thread, value: LedEvent

enum class LedEvent : int
{
    CAMERA_ERROR_STARTED,
    CAMERA_ERROR_ENDED,

    SYSTEM_ERROR_STARTED,
    SYSTEM_ERROR_ENDED
};

enum WorkerId : int
{
    WORKER_CAMERA,
    WORKER_PASSWORD,
    WORKER_LED,
    WORKER_COUNT
};

struct Worker
{
    WorkerId id;
    const char* name;
    void* (*function)(void*);

    // Protected by shared_mutex.
    bool stop_requested = false;
    bool finished = false;
    long long heartbeat_ms = 0; // 0 until the first successful iteration

    // Used only by the watchdog.
    pthread_t tid{};
    bool started = false;
    bool error_active = false;
    long long started_ms = 0;
};

extern mqd_t password_queue;
extern pthread_mutex_t shared_mutex;
extern bool shutdown_requested;
extern int password_index;
extern bool password_exists; // protected by shared_mutex

// Worker threads receive their Worker* as the argument. Returning without
// having been asked to stop is reported to the watchdog as an error.
void* camera_thread(void* arg);
void* led_thread(void* arg);
void* password_thread(void* arg);

// Returns nullptr when all workers stopped, or the first Worker* that did
// not stop in time.
void* watchdog_thread(void* arg);

// Helpers shared by the worker threads. They lock shared_mutex themselves.
bool should_stop(Worker* worker);
void heartbeat(Worker* worker); // call after every successful iteration

long long monotonic_ms();
