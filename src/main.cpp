#include "threads.hpp"
#include "log.hpp"

#include <pthread.h>
#include <mqueue.h>
#include <fcntl.h>
#include <time.h>
#include <signal.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#include <iostream>

// Shared resources
pthread_mutex_t shared_mutex;

// Password progress
int password_index = 0;

// Set by the password thread once a password is saved
bool password_exists = false;

// Full system shutdown flag
bool shutdown_requested = false;

// Message queue
mqd_t password_queue = -1;

// Signal handler used to interrupt blocking operations
static void wakeup_handler(int)
{
}

int main()
{
    pthread_t watchdog_tid;

    // 1. Initialize signals
    struct sigaction sa{};

    sa.sa_handler = wakeup_handler;
    sa.sa_flags = 0;

    sigemptyset(&sa.sa_mask);

    if (sigaction(SIGUSR1, &sa, nullptr) == -1)
    {
        perror("Failed to register wakeup signal");
        return 1;
    }

    // Ensure SIGUSR1 is unblocked
    sigset_t wakeup_signals;

    sigemptyset(&wakeup_signals);
    sigaddset(&wakeup_signals, SIGUSR1);

    if (pthread_sigmask(
            SIG_UNBLOCK,
            &wakeup_signals,
            nullptr) != 0)
    {
        std::cerr << "Failed to unblock wakeup signal\n";
        return 1;
    }

    // Block shutdown signals so main can receive them synchronously
    sigset_t shutdown_signals;

    sigemptyset(&shutdown_signals);
    sigaddset(&shutdown_signals, SIGINT);
    sigaddset(&shutdown_signals, SIGTERM);

    if (pthread_sigmask(
            SIG_BLOCK,
            &shutdown_signals,
            nullptr) != 0)
    {
        std::cerr << "Failed to block shutdown signals\n";
        return 1;
    }

    // Block the error signals in all threads, before any thread is created.
    // The watchdog and LED threads receive them synchronously.
    sigset_t error_signals;

    sigemptyset(&error_signals);
    sigaddset(&error_signals, SIGNAL_WORKER_ERROR);
    sigaddset(&error_signals, SIGNAL_LED_ERROR);

    if (pthread_sigmask(
            SIG_BLOCK,
            &error_signals,
            nullptr) != 0)
    {
        std::cerr << "Failed to block error signals\n";
        return 1;
    }

    // 2. Initialize hardware
    // The camera and LED threads open and close their own hardware, so a
    // restart by the watchdog also reopens it.
    // TODO: Initialize NIR illumination

    // 3. Initialize shared resources
    if (pthread_mutex_init(&shared_mutex, nullptr) != 0)
    {
        std::cerr << "Failed to initialize mutex\n";
        return 1;
    }

    openlog("embproj", 0, LOG_USER);

    struct mq_attr attr{};

    attr.mq_maxmsg = 10;
    attr.mq_msgsize = MSG_SIZE;

    // Remove a queue left behind by a crash or kill of an earlier run.
    mq_unlink("/password_events");

    // Blocking password queue
    password_queue = mq_open(
        "/password_events",
        O_CREAT | O_EXCL | O_RDWR,
        0600,
        &attr
    );

    if (password_queue == -1)
    {
        perror("Failed to create password queue");

        pthread_mutex_destroy(&shared_mutex);

        return 1;
    }

    // 4. Create watchdog thread
    bool watchdog_started =
        pthread_create(
            &watchdog_tid,
            nullptr,
            watchdog_thread,
            nullptr
        ) == 0;

    bool failed = !watchdog_started;

    if (!watchdog_started)
    {
        std::cerr << "Failed to create watchdog thread\n";
    }
    else
    {
        // 5. Wait for system shutdown
        while (true)
        {
            pthread_mutex_lock(&shared_mutex);

            bool shutdown = shutdown_requested;

            pthread_mutex_unlock(&shared_mutex);

            if (shutdown)
            {
                break;
            }

            struct timespec timeout = {0, 100000000};

            int received_signal = sigtimedwait(
                &shutdown_signals,
                nullptr,
                &timeout
            );

            if (received_signal == SIGINT ||
                received_signal == SIGTERM)
            {
                break;
            }

            if (received_signal == -1 &&
                errno != EAGAIN &&
                errno != EINTR)
            {
                perror("Failed to wait for shutdown signal");

                failed = true;
                break;
            }
        }

        // 6. Request full system shutdown
        pthread_mutex_lock(&shared_mutex);

        shutdown_requested = true;

        pthread_mutex_unlock(&shared_mutex);

        // Watchdog terminates and joins all worker threads
        void* running_worker = nullptr;

        if (pthread_join(watchdog_tid, &running_worker) != 0)
        {
            std::cerr << "Failed to join watchdog thread\n";
            return 1;
        }

        // A thread that ignores the stop request still uses the shared
        // resources, so end the process without releasing them.
        if (running_worker != nullptr)
        {
            std::cerr << static_cast<Worker*>(running_worker)->name
                      << " thread did not stop in time\n";

            mq_unlink("/password_events");
            _exit(1);
        }
    }

    // 7. Release shared resources
    mq_close(password_queue);
    mq_unlink("/password_events");

    closelog();

    pthread_mutex_destroy(&shared_mutex);

    // 8. Release hardware
    // TODO: Release NIR illumination

    return failed ? 1 : 0;
}
