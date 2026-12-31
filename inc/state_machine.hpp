#pragma once

enum class State
{
    CALIBRATION,              // phase 1: hold a fist
    CALIBRATION_REMOVE_FIST,  // phase 2: take the hand away
    CALIBRATION_REPLACE_FIST, // phase 3: put the fist back
    MAIN_MENU_NO_SAVED_PASSWORD,
    MAIN_MENU_SAVED_PASSWORD,
    SET_PASSWORD,
    ENTER_PASSWORD_BEFORE_SETTING_PASSWORD,
    ENTER_PASSWORD,
    ESC_MENU,
    PASSWORD_SUCCESS_FEEDBACK,
    PASSWORD_FAILURE_FEEDBACK
};

// All three are protected by shared_mutex.
extern State current_state;
extern State previous_state; //only relevant during ESC menu and password feedback
extern long long state_entered_ms; // CLOCK_MONOTONIC time of the last change

const char* state_name(State state);

// The only way to change current_state. shared_mutex must be held.
// Logs the change and records when it happened.
void set_state(State new_state);

// The main menu to return to, depending on whether a password is saved.
// shared_mutex must be held.
State main_menu_state();
