#include "threads.hpp"
#include "state_machine.hpp"
#include "log.hpp"

#include <time.h>
#include <array>
#include <cerrno>
#include <cstdio>

// Wake up this often to tell the watchdog that the thread is alive.
#define PASSWORD_RECEIVE_TIMEOUT_MS 1000

using Password = std::array<int, PASSWORD_LENGTH>;

// "3 1 _ _" for the first count digits of a password.
struct PasswordText
{
    char text[2 * PASSWORD_LENGTH + 1];

    PasswordText(const Password& password, int count)
    {
        for (int i = 0; i < PASSWORD_LENGTH; i++)
        {
            text[2 * i] = i < count ? '0' + password[i] : '_';
            text[2 * i + 1] = ' ';
        }

        text[2 * PASSWORD_LENGTH - 1] = '\0';
    }
};

static void log_buffer(const Password& buffer, int count)
{
    log_event("BUFFER %s", PasswordText(buffer, count).text);
}

static void log_entered(const Password& entered, const Password& system,
                        const char* result)
{
    log_event("ENTERED %s | SYSTEM %s | %s",
              PasswordText(entered, PASSWORD_LENGTH).text,
              PasswordText(system, PASSWORD_LENGTH).text,
              result);
}

// Wait for a digit, but not longer than the timeout.
static ssize_t receive_digit(int& digit)
{
    struct timespec deadline;

    // mq_timedreceive takes an absolute CLOCK_REALTIME time.
    clock_gettime(CLOCK_REALTIME, &deadline);

    deadline.tv_sec += PASSWORD_RECEIVE_TIMEOUT_MS / 1000;
    deadline.tv_nsec += (PASSWORD_RECEIVE_TIMEOUT_MS % 1000) * 1000000L;

    if (deadline.tv_nsec >= 1000000000L)
    {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000L;
    }

    return mq_timedreceive(
        password_queue,
        reinterpret_cast<char*>(&digit),
        MSG_SIZE,
        nullptr,
        &deadline
    );
}

void* password_thread(void* arg)
{
    Worker* worker = static_cast<Worker*>(arg);

    static Password saved_password{};

    Password buffer{};

    int index = 0;
    int digit;
    State state;

    pthread_mutex_lock(&shared_mutex);
    password_index = 0;
    pthread_mutex_unlock(&shared_mutex);

    // 1. Check termination before blocking.
    while (!should_stop(worker))
    {
        // 2. Receive a confirmed gesture.
        ssize_t received = receive_digit(digit);

        if (received == -1 && errno != EINTR && errno != ETIMEDOUT)
        {
            perror("Failed to receive digit");
            break;
        }

        heartbeat(worker);

        if (received == -1)
        {
            // Return to the termination check.
            continue;
        }

        if (received != MSG_SIZE)
        {
            continue;
        }

        // 3. Read shared state.
        pthread_mutex_lock(&shared_mutex);

        state = current_state;

        // 4. Cancel the password attempt after an idle timeout.
        if (digit == PASSWORD_IDLE_TIMEOUT)
        {
            if (state == State::SET_PASSWORD ||
                state == State::ENTER_PASSWORD ||
                state == State::ENTER_PASSWORD_BEFORE_SETTING_PASSWORD ||
                state == State::ESC_MENU)
            {
                buffer.fill(0);
                index = 0;
                password_index = 0;

                log_event("IDLE %s cancelled", state_name(state));
                log_buffer(buffer, index);
                set_state(main_menu_state());
            }

            pthread_mutex_unlock(&shared_mutex);
            continue;
        }

        // 5. Handle ESC menu commands.
        if (state == State::ESC_MENU)
        {
            switch (digit)
            {
                case 1:
                    // Resume without modification.
                    break;

                case 2:
                    // Delete last digit.
                    if (index > 0)
                    {
                        index--;
                    }

                    break;

                case 3:
                    // Reset password buffer.
                    buffer.fill(0);
                    index = 0;
                    break;

                case 4:
                    // Return to main menu.
                    buffer.fill(0);
                    index = 0;

                    set_state(main_menu_state());

                    break;

                default:
                    // Ignore unsupported gestures.
                    break;
            }

            // Options 2-4 may have changed the buffer.
            if (digit >= 2 && digit <= 4)
            {
                log_buffer(buffer, index);
            }

            // Resume the previous state for options 1-3.
            if (digit >= 1 && digit <= 3)
            {
                set_state(previous_state);
            }

            password_index = index;

            pthread_mutex_unlock(&shared_mutex);
            continue;
        }

        // 6. Only process digits in password entry states.
        if (state != State::SET_PASSWORD &&
            state != State::ENTER_PASSWORD &&
            state != State::ENTER_PASSWORD_BEFORE_SETTING_PASSWORD)
        {
            pthread_mutex_unlock(&shared_mutex);
            continue;
        }

        // 7. Append a valid digit. A fist (0) is not a digit.
        if (digit >= 1 && digit <= 5 && index < PASSWORD_LENGTH)
        {
            buffer[index] = digit;
            index++;

            log_buffer(buffer, index);
        }

        // 8. Process the completed password.
        if (index == PASSWORD_LENGTH)
        {
            // Remember the state before submitting the password.
            previous_state = state;

            switch (state)
            {
                case State::SET_PASSWORD:
                {
                    saved_password = buffer;
                    password_exists = true;

                    log_entered(buffer, saved_password, "SAVED");
                    set_state(State::MAIN_MENU_SAVED_PASSWORD);

                    break;
                }

                case State::ENTER_PASSWORD_BEFORE_SETTING_PASSWORD:
                case State::ENTER_PASSWORD:
                {
                    const bool correct =
                        password_exists && buffer == saved_password;

                    log_entered(buffer, saved_password,
                                correct ? "CORRECT" : "WRONG");
                    set_state(correct
                        ? State::PASSWORD_SUCCESS_FEEDBACK
                        : State::PASSWORD_FAILURE_FEEDBACK);

                    break;
                }

                default:
                    break;
            }

            buffer.fill(0);
            index = 0;
        }

        // 9. Update progress for the LED thread.
        password_index = index;

        pthread_mutex_unlock(&shared_mutex);
    }

    return nullptr;
}
