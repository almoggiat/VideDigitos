#include "threads.hpp"
#include "log.hpp"

#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <iostream>

#define WATCHDOG_INTERVAL_MS 500

// A worker without a successful iteration for this long counts as hung.
#define WORKER_HANG_MS 5000

// Minimum time between two starts of the same worker.
#define WORKER_RESTART_DELAY_MS 500

// Shutdown gives up on workers that did not stop after this time.
#define SHUTDOWN_TIMEOUT_MS 3000
#define SHUTDOWN_POLL_MS 50

// Not on the stack, because a worker that never stops still uses its entry.
// The order must match WorkerId.
static Worker workers[WORKER_COUNT] = {
    {WORKER_CAMERA, "camera", camera_thread},
    {WORKER_PASSWORD, "password", password_thread},
    {WORKER_LED, "LED", led_thread}
};

// Wrapper used to detect when a worker terminates.
static void* worker_wrapper(void* arg)
{
    Worker* worker = static_cast<Worker*>(arg);

    worker->function(worker);

    pthread_mutex_lock(&shared_mutex);

    worker->finished = true;

    // An unexpected termination is considered a failure. If the signal
    // cannot be queued, the watchdog still sees finished.
    if (!shutdown_requested && !worker->stop_requested)
    {
        union sigval value{};

        value.sival_int = worker->id;
        sigqueue(getpid(), SIGNAL_WORKER_ERROR, value);
    }

    pthread_mutex_unlock(&shared_mutex);

    return nullptr;
}

static void set_error(Worker& worker, bool active, const char* reason)
{
    if (worker.error_active == active)
    {
        return;
    }

    worker.error_active = active;

    std::cerr << worker.name << " thread " << reason << '\n';

    pthread_mutex_lock(&shared_mutex);

    log_event("ERROR %s thread %s", worker.name, reason);

    pthread_mutex_unlock(&shared_mutex);
}

// Tell the LED thread when a type of error starts or ends.
static void update_led_error(bool active, bool& reported,
                             LedEvent started, LedEvent ended)
{
    if (active == reported)
    {
        return;
    }

    union sigval value{};

    value.sival_int = static_cast<int>(active ? started : ended);

    // If the signal cannot be queued, try again in the next iteration.
    if (sigqueue(getpid(), SIGNAL_LED_ERROR, value) == 0)
    {
        reported = active;
    }
}

static void update_led_errors()
{
    static bool camera_reported = false;
    static bool system_reported = false;

    update_led_error(
        workers[WORKER_CAMERA].error_active,
        camera_reported,
        LedEvent::CAMERA_ERROR_STARTED,
        LedEvent::CAMERA_ERROR_ENDED);

    update_led_error(
        workers[WORKER_PASSWORD].error_active ||
        workers[WORKER_LED].error_active,
        system_reported,
        LedEvent::SYSTEM_ERROR_STARTED,
        LedEvent::SYSTEM_ERROR_ENDED);
}

// Create or restart a worker.
static void start_worker(Worker& worker)
{
    const long long now = monotonic_ms();

    // Do not restart a worker that keeps failing in a tight loop.
    if (worker.started_ms != 0 &&
        now - worker.started_ms < WORKER_RESTART_DELAY_MS)
    {
        return;
    }

    worker.started_ms = now;

    pthread_mutex_lock(&shared_mutex);

    worker.stop_requested = false;
    worker.finished = false;
    worker.heartbeat_ms = 0;

    worker.started = pthread_create(
        &worker.tid,
        nullptr,
        worker_wrapper,
        &worker
    ) == 0;

    pthread_mutex_unlock(&shared_mutex);

    if (!worker.started)
    {
        set_error(worker, true, "could not be started");
    }
}

// Request an individual worker to terminate.
static void request_worker_stop(Worker& worker)
{
    pthread_mutex_lock(&shared_mutex);

    worker.stop_requested = true;

    pthread_mutex_unlock(&shared_mutex);

    // Interrupt blocking operations.
    int result = pthread_kill(worker.tid, SIGUSR1);

    if (result != 0 && result != ESRCH)
    {
        std::cerr << "Failed to signal worker\n";
    }
}

// Join a terminated worker.
static bool join_worker(Worker& worker)
{
    if (pthread_join(worker.tid, nullptr) != 0)
    {
        std::cerr << "Failed to join worker\n";
        return false;
    }

    worker.started = false;

    return true;
}

// Monitor and recover an individual worker.
static bool monitor_worker(Worker& worker)
{
    if (!worker.started)
    {
        // Restart it, or retry if the previous attempt failed.
        start_worker(worker);

        return true;
    }

    pthread_mutex_lock(&shared_mutex);

    const bool finished = worker.finished;
    const bool stopping = worker.stop_requested;
    const long long heartbeat_ms = worker.heartbeat_ms;

    pthread_mutex_unlock(&shared_mutex);

    // Join only after the worker has finished.
    if (finished)
    {
        set_error(worker, true, "stopped unexpectedly");

        if (!join_worker(worker))
        {
            return false;
        }

        start_worker(worker);

        return true;
    }

    const long long last_activity_ms =
        std::max(heartbeat_ms, worker.started_ms);

    if (stopping || monotonic_ms() - last_activity_ms >= WORKER_HANG_MS)
    {
        set_error(worker, true, "is not responding");

        // Repeat the termination signal until the worker finishes. A second
        // thread is never started next to one that is still running.
        request_worker_stop(worker);
    }
    else if (heartbeat_ms != 0)
    {
        set_error(worker, false, "is working again");
    }

    return true;
}

// Stop a worker during full system shutdown.
static bool shutdown_worker(Worker& worker)
{
    if (!worker.started)
    {
        return true;
    }

    pthread_mutex_lock(&shared_mutex);

    bool finished = worker.finished;

    pthread_mutex_unlock(&shared_mutex);

    if (finished)
    {
        return join_worker(worker);
    }

    // Repeat the termination request.
    request_worker_stop(worker);

    return false;
}

// Wait until the next monitoring iteration, or until a worker reports an
// error.
static void watchdog_wait()
{
    struct timespec timeout = {
        WATCHDOG_INTERVAL_MS / 1000,
        (WATCHDOG_INTERVAL_MS % 1000) * 1000000L
    };

    sigset_t signals;
    siginfo_t info;

    sigemptyset(&signals);
    sigaddset(&signals, SIGNAL_WORKER_ERROR);

    // After the first signal, only collect the ones already pending.
    while (sigtimedwait(&signals, &info, &timeout) != -1)
    {
        const int id = info.si_value.sival_int;

        if (id >= 0 && id < WORKER_COUNT)
        {
            set_error(workers[id], true, "stopped unexpectedly");
        }

        timeout = {0, 0};
    }
}

void* watchdog_thread(void*)
{
    while (true)
    {
        // 1. Check for full system shutdown.
        pthread_mutex_lock(&shared_mutex);

        bool shutdown = shutdown_requested;

        pthread_mutex_unlock(&shared_mutex);

        if (shutdown)
        {
            break;
        }

        // 2. Start and monitor worker threads.
        bool joined = true;

        for (Worker& worker : workers)
        {
            joined = monitor_worker(worker) && joined;
        }

        if (!joined)
        {
            pthread_mutex_lock(&shared_mutex);

            shutdown_requested = true;

            pthread_mutex_unlock(&shared_mutex);

            break;
        }

        update_led_errors();

        // 3. Wait until the next monitoring iteration.
        watchdog_wait();

        update_led_errors();
    }

    // 4. Terminate and join all workers, with a time limit.
    const long long deadline_ms = monotonic_ms() + SHUTDOWN_TIMEOUT_MS;

    while (true)
    {
        Worker* running = nullptr;

        for (Worker& worker : workers)
        {
            if (!shutdown_worker(worker) && running == nullptr)
            {
                running = &worker;
            }
        }

        if (running == nullptr || monotonic_ms() >= deadline_ms)
        {
            return running;
        }

        const struct timespec delay = {0, SHUTDOWN_POLL_MS * 1000000L};

        nanosleep(&delay, nullptr);
    }
}
