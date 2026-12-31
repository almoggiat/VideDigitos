#include "state_machine.hpp"
#include "log.hpp"
#include "threads.hpp"

State current_state = State::CALIBRATION;
State previous_state = State::CALIBRATION;
long long state_entered_ms = 0;

const char* state_name(State state)
{
    switch (state)
    {
        case State::CALIBRATION:
            return "CALIBRATION";
        case State::CALIBRATION_REMOVE_FIST:
            return "CALIBRATION_REMOVE_FIST";
        case State::CALIBRATION_REPLACE_FIST:
            return "CALIBRATION_REPLACE_FIST";
        case State::MAIN_MENU_NO_SAVED_PASSWORD:
            return "MAIN_MENU_NO_SAVED_PASSWORD";
        case State::MAIN_MENU_SAVED_PASSWORD:
            return "MAIN_MENU_SAVED_PASSWORD";
        case State::SET_PASSWORD:
            return "SET_PASSWORD";
        case State::ENTER_PASSWORD_BEFORE_SETTING_PASSWORD:
            return "ENTER_PASSWORD_BEFORE_SETTING_PASSWORD";
        case State::ENTER_PASSWORD:
            return "ENTER_PASSWORD";
        case State::ESC_MENU:
            return "ESC_MENU";
        case State::PASSWORD_SUCCESS_FEEDBACK:
            return "PASSWORD_SUCCESS_FEEDBACK";
        case State::PASSWORD_FAILURE_FEEDBACK:
            return "PASSWORD_FAILURE_FEEDBACK";
    }

    return "UNKNOWN";
}

State main_menu_state()
{
    return password_exists
        ? State::MAIN_MENU_SAVED_PASSWORD
        : State::MAIN_MENU_NO_SAVED_PASSWORD;
}

void set_state(State new_state)
{
    log_event("STATE %s -> %s",
              state_name(current_state),
              state_name(new_state));

    current_state = new_state;
    state_entered_ms = monotonic_ms();
}
