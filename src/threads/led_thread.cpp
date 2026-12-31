#include "threads.hpp"
#include "state_machine.hpp"
#include "led_translation.hpp"
#include "led_hardware.hpp"
#include "led_config.hpp"

#include <cerrno>
#include <cstdio>
#include <signal.h>
#include <time.h>

// Outside the thread, so active errors survive a restart of the thread.
static bool camera_error_active = false;
static bool system_error_active = false;

// Receive pending error signals without waiting, because the LEDs are only
// lit while display_led runs.
static void receive_error_signals()
{
    const struct timespec no_wait = {0, 0};

    sigset_t signals;
    siginfo_t info;

    sigemptyset(&signals);
    sigaddset(&signals, SIGNAL_LED_ERROR);

    while (sigtimedwait(&signals, &info, &no_wait) != -1)
    {
        switch (static_cast<LedEvent>(info.si_value.sival_int))
        {
            case LedEvent::CAMERA_ERROR_STARTED:
                camera_error_active = true;
                break;

            case LedEvent::CAMERA_ERROR_ENDED:
                camera_error_active = false;
                break;

            case LedEvent::SYSTEM_ERROR_STARTED:
                system_error_active = true;
                break;

            case LedEvent::SYSTEM_ERROR_ENDED:
                system_error_active = false;
                break;
        }
    }
}

// Leave a password feedback state after its display time. The time counts
// from the state change itself, so restarting this thread does not extend it.
// shared_mutex must be held.
static void finish_feedback()
{
    const long long elapsed_ms = monotonic_ms() - state_entered_ms;

    if (current_state == State::PASSWORD_FAILURE_FEEDBACK &&
        elapsed_ms >= LED_WRONG_PASSWORD_DURATION_MS)
    {
        set_state(previous_state);
    }
    else if (current_state == State::PASSWORD_SUCCESS_FEEDBACK &&
             elapsed_ms >= LED_UNLOCKED_DURATION_MS)
    {
        set_state(
            previous_state == State::ENTER_PASSWORD_BEFORE_SETTING_PASSWORD
            ? State::SET_PASSWORD
            : State::MAIN_MENU_SAVED_PASSWORD);
    }
}

static LedCommand choose_command(State state)
{
    if (camera_error_active)
    {
        return LedCommand::CAMERA_ERROR;
    }

    if (system_error_active)
    {
        return LedCommand::SYSTEM_ERROR;
    }

    switch (state)
    {
        case State::CALIBRATION:
        case State::CALIBRATION_REMOVE_FIST:
        case State::CALIBRATION_REPLACE_FIST:
            return LedCommand::CALIBRATION;

        case State::MAIN_MENU_NO_SAVED_PASSWORD:
            return LedCommand::MAIN_MENU_NO_PW;

        case State::MAIN_MENU_SAVED_PASSWORD:
            return LedCommand::MAIN_MENU_WITH_PW;

        case State::SET_PASSWORD:
            return LedCommand::ENTER_NEW_PW;

        case State::ENTER_PASSWORD:
            return LedCommand::ENTER_PW;

        case State::ENTER_PASSWORD_BEFORE_SETTING_PASSWORD:
            return LedCommand::ENTER_PW_BEFORE_CHANGING;

        case State::ESC_MENU:
            return LedCommand::ESC_MENU;

        case State::PASSWORD_SUCCESS_FEEDBACK:
            return LedCommand::UNLOCKED;

        case State::PASSWORD_FAILURE_FEEDBACK:
            return LedCommand::INCORRECT_PW;
    }

    return LedCommand::SYSTEM_ERROR;
}

// The three calibration phases show the same binary value. Only the color of
// the 1 tells them apart. In the last phase all four pixels are red.
static Pixel choose_one_color(LedCommand command, State state)
{
    if (command == LedCommand::CALIBRATION)
    {
        if (state == State::CALIBRATION_REMOVE_FIST)
        {
            return Y;
        }

        if (state == State::CALIBRATION_REPLACE_FIST)
        {
            return R;
        }
    }

    return G;
}

// Create and start the periodic blink timer, without signal notifications.
static bool start_blink_timer(timer_t* timer)
{
    struct sigevent timer_event{};

    timer_event.sigev_notify = SIGEV_NONE;

    if (timer_create(CLOCK_MONOTONIC, &timer_event, timer) == -1)
    {
        return false;
    }

    struct itimerspec spec{};

    spec.it_value.tv_sec = LED_BLINK_PERIOD_MS / 1000;
    spec.it_value.tv_nsec = (LED_BLINK_PERIOD_MS % 1000) * 1000000L;
    spec.it_interval = spec.it_value;

    if (timer_settime(*timer, 0, &spec, nullptr) == -1)
    {
        timer_delete(*timer);
        return false;
    }

    return true;
}

void* led_thread(void* arg)
{
    Worker* worker = static_cast<Worker*>(arg);

    State state;
    int index;

    timer_t blink_timer;

    // Also done here, so feedback ends even if the LEDs keep failing.
    pthread_mutex_lock(&shared_mutex);
    finish_feedback();
    pthread_mutex_unlock(&shared_mutex);

    if (!start_blink_timer(&blink_timer))
    {
        perror("Failed to start blink timer");
        return nullptr;
    }

    if (!led_init())
    {
        timer_delete(blink_timer);
        return nullptr;
    }

    // 1. Check for termination.
    while (!should_stop(worker))
    {
        // 2. Receive pending error signals.
        receive_error_signals();

        // 3. Read shared variables.
        pthread_mutex_lock(&shared_mutex);

        finish_feedback();

        state = current_state;
        index = password_index;

        pthread_mutex_unlock(&shared_mutex);

        // 4. Determine what should be displayed.
        const LedCommand command = choose_command(state);

        LedPixels pixels = led_translation(
            command, index, choose_one_color(command, state));

        // 5. Blink the current digit: lit for the first half of the period.
        struct itimerspec blink_spec{};

        if (timer_gettime(blink_timer, &blink_spec) == -1)
        {
            perror("Failed to read blink timer");
            break;
        }

        const long remaining_ms =
            blink_spec.it_value.tv_sec * 1000 +
            blink_spec.it_value.tv_nsec / 1000000L;

        if (is_password_entry(command) &&
            index < LED_PIXEL_COUNT &&
            remaining_ms < LED_BLINK_PERIOD_MS / 2)
        {
            pixels[index] = O;
        }

        // 6. Light the LEDs until the next refresh iteration.
        if (!display_led(pixels, LED_REFRESH_INTERVAL_MS))
        {
            break;
        }

        heartbeat(worker);
    }

    // 7. Release the hardware and the timer.
    led_release();
    timer_delete(blink_timer);

    return nullptr;
}
