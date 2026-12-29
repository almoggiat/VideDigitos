#include "threads.hpp"

#include <time.h>

bool should_stop(Worker* worker)
{
    pthread_mutex_lock(&shared_mutex);

    bool stop = shutdown_requested || worker->stop_requested;

    pthread_mutex_unlock(&shared_mutex);

    return stop;
}

void heartbeat(Worker* worker)
{
    pthread_mutex_lock(&shared_mutex);

    worker->heartbeat_ms = monotonic_ms();

    pthread_mutex_unlock(&shared_mutex);
}

long long monotonic_ms()
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    return now.tv_sec * 1000LL + now.tv_nsec / 1000000L;
}
