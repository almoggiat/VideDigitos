#include "threads.hpp"
#include "state_machine.hpp"
#include "finger_detector.hpp"
#include "read_camera.hpp"

#include <opencv2/core.hpp>
#include <pthread.h>
#include <cerrno>
#include <cstdio>

// Accepts a gesture after it was seen in FRAMES_THRESHOLD images in a row.
struct GestureFilter
{
    int gesture = FD_INVALID;
    int consecutive_images = 0;
    bool fist_seen = false;
    int last_accepted = FD_INVALID; // cleared by a fist
};

// Outside the thread, so the calibration survives a restart of the thread.
static FingerDetector detector;

// Returns the gesture once when it is confirmed, and FD_INVALID otherwise.
// Until a fist is confirmed, only the fist and ESC are returned. This keeps
// a gesture that is still held after a state change from being used twice.
// The same gesture is accepted again only after a fist. A different one is
// accepted without a fist in between.
static int confirm_gesture(GestureFilter& filter, int gesture)
{
    if (gesture != filter.gesture)
    {
        filter.gesture = gesture;
        filter.consecutive_images = 0;
    }

    // Ignore invalid detections and gestures that were already confirmed.
    if (gesture == FD_INVALID ||
        filter.consecutive_images >= FRAMES_THRESHOLD)
    {
        return FD_INVALID;
    }

    filter.consecutive_images++;

    if (filter.consecutive_images < FRAMES_THRESHOLD)
    {
        return FD_INVALID;
    }

    if (gesture == 0)
    {
        filter.fist_seen = true;
        filter.last_accepted = FD_INVALID;

        return gesture;
    }

    if ((!filter.fist_seen && gesture != FD_ESC) ||
        gesture == filter.last_accepted)
    {
        return FD_INVALID;
    }

    filter.last_accepted = gesture;

    return gesture;
}

// Change the state, unless another thread changed it since it was read.
static void change_state(State from, State to)
{
    pthread_mutex_lock(&shared_mutex);

    if (current_state == from)
    {
        if (to == State::ESC_MENU)
        {
            previous_state = from;
        }

        set_state(to);
    }

    pthread_mutex_unlock(&shared_mutex);
}

// Send a confirmed gesture to the password thread.
static bool send_password_digit(Worker* worker, int digit)
{
    while (!should_stop(worker))
    {
        if (mq_send(
                password_queue,
                reinterpret_cast<const char*>(&digit),
                MSG_SIZE,
                0) == 0)
        {
            return true;
        }

        // After EINTR, check the termination flags before retrying.
        if (errno != EINTR)
        {
            perror("Failed to send digit");
            break;
        }
    }

    return false;
}

void* camera_thread(void* arg)
{
    Worker* worker = static_cast<Worker*>(arg);

    cv::Mat image;
    GestureFilter filter;
    int calibrated_images = 0;

    State state;
    State previous_iteration_state = State::CALIBRATION;

    if (!camera_init())
    {
        return nullptr;
    }

    while (!should_stop(worker))
    {
        // 1. Read the current state
        pthread_mutex_lock(&shared_mutex);

        state = current_state;

        pthread_mutex_unlock(&shared_mutex);

        // 2. Start over when entering a different state
        if (state != previous_iteration_state)
        {
            filter = GestureFilter{};
            calibrated_images = 0;
            previous_iteration_state = state;
        }

        // 3. Acquire an image
        if (!read_camera(image))
        {
            break;
        }

        heartbeat(worker);

        // 4. Calibration uses the image directly
        if (state == State::CALIBRATION)
        {
            calibrated_images =
                detector.calibrate(image) ? calibrated_images + 1 : 0;

            if (calibrated_images >= FRAMES_THRESHOLD)
            {
                change_state(state, State::MAIN_MENU_NO_SAVED_PASSWORD);
            }

            continue;
        }

        // 5. Process a confirmed gesture according to the current state
        const int gesture =
            confirm_gesture(filter, detector.detect(image));

        // The fist is the resting pose and never an input.
        if (gesture == FD_INVALID || gesture == 0)
        {
            continue;
        }

        switch (state)
        {
            case State::MAIN_MENU_NO_SAVED_PASSWORD:
                if (gesture == 2)
                {
                    change_state(state, State::SET_PASSWORD);
                }
                break;

            case State::MAIN_MENU_SAVED_PASSWORD:
                if (gesture == 1)
                {
                    change_state(state, State::ENTER_PASSWORD);
                }
                else if (gesture == 2)
                {
                    change_state(
                        state,
                        State::ENTER_PASSWORD_BEFORE_SETTING_PASSWORD);
                }
                break;

            case State::SET_PASSWORD:
            case State::ENTER_PASSWORD:
            case State::ENTER_PASSWORD_BEFORE_SETTING_PASSWORD:
                if (gesture == FD_ESC)
                {
                    change_state(state, State::ESC_MENU);
                    break;
                }
                [[fallthrough]];

            case State::ESC_MENU:
                if (gesture != FD_ESC &&
                    !send_password_digit(worker, gesture))
                {
                    camera_release();
                    return nullptr;
                }
                break;

            default:
                // No input during calibration and password feedback.
                break;
        }
    }

    camera_release();

    return nullptr;
}
