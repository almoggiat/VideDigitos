# VideDigitos

A password system controlled by hand gestures, for the Raspberry Pi 5. A camera
counts the raised fingers, and four red/green pixels show the current menu and
the password progress. The program is called `embproj` and starts at boot.

This is a demonstration. The password is kept only in RAM and is also written
to the system log.

## Folders

| Folder | Contents |
|---|---|
| [src](src/readme.md) | The program: threads, state machine, finger detector and drivers |
| [inc](inc/readme.md) | Header files and settings |
| [test](test/readme.md) | Test of the finger detector, runs on a PC |
| [buildroot](buildroot/readme.md) | The Buildroot patch, and the package it adds |

## Hardware

- Raspberry Pi 5
- CSI (ribbon cable) camera: Raspberry Pi Camera Module 2 NoIR (IMX219), lit by infrared LEDs
- Four red/green pixels with four anodes and two shared cathodes, on six GPIO
  pins. The pins are listed in `inc/led_config.hpp`.

## Using it

1. After boot the system calibrates. Hold a closed fist in front of the camera
   until the top LED turns yellow. Take the hand away until all LEDs are red.
   Put the fist back in about the same place until the main menu appears.
2. In the main menu, show 2 fingers to set a password. Once a password is
   saved, 1 finger enters it and 2 fingers change it.
3. A password is four digits from 1 to 5. A fist is the resting pose and enters
   nothing. Make a fist between two identical digits.
4. While entering a password, cover the camera to open the ESC menu:
   1 resumes, 2 deletes the last digit, 3 clears all digits, 4 returns to the
   main menu.

In password entry, confirmed digits are lit and the current one blinks. In all
other modes the pixels show the number of the mode in binary (red 0, green 1,
top pixel first). The numbers are in `inc/led_translation.hpp`.

## Building

The program is built by Buildroot as the package `embproj`. The patch in
[buildroot](buildroot/readme.md) adds it. The `Makefile` here is called by that
package, which passes its own compiler and flags.

## Log

The program logs through syslog as `embproj`: state changes, the digits entered
and errors. On the board:

    grep embproj /var/log/messages

`/var/log` is in RAM, so the log is empty after a reboot.

## CV test mode

A separate build that saves images of what the finger detector sees. In the
Buildroot directory:

    make embproj-rebuild CV_TEST_MODE=1

The same command without `CV_TEST_MODE=1` builds the normal program again.

After each successful calibration it saves the calibration image, then 5 more
images 2 seconds apart, and packs them into
`/tmp/cv_test_<seconds since boot>.tar.gz`. `/tmp` is in RAM, so copy the file
before a reboot.

| File | Contents |
|---|---|
| `0_calibration.bmp` | The camera image that was used for calibration |
| `0_empty.bmp` | The empty scene from calibration phase 2 |
| `*_range.bmp` | The camera image with the calibration range in blue |
| `*_border.bmp` | The extracted hand border in yellow, over the range in blue |

The file name also shows the result, such as `2_fingers_3_range.bmp`.

## State guide

LEDs are listed from top to bottom: 🔴 is 0, 🟢 is 1. The three calibration
phases share the value 8, and only the color of its 1 changes.

| State | LEDs | Gestures | Next state |
|---|---|---|---|
| `CALIBRATION` | 🟢🔴🔴🔴 (8) | Hold a closed fist | `CALIBRATION_REMOVE_FIST` |
| `CALIBRATION_REMOVE_FIST` | 🟡🔴🔴🔴 (8) | Take the hand out of view | `CALIBRATION_REPLACE_FIST` |
| `CALIBRATION_REPLACE_FIST` | 🔴🔴🔴🔴 (8) | Put the fist back in about the same place | Main menu |
| `MAIN_MENU_NO_SAVED_PASSWORD` | 🔴🔴🟢🔴 (2) | 2 fingers: set a password | `SET_PASSWORD` |
| `MAIN_MENU_SAVED_PASSWORD` | 🔴🔴🔴🟢 (1) | 1 finger: enter the password<br>2 fingers: change the password | `ENTER_PASSWORD`<br>`ENTER_PASSWORD_BEFORE_SETTING_PASSWORD` |
| `SET_PASSWORD` | Yellow progress | Four digits, 1 to 5 | Main menu, password saved |
| `ENTER_PASSWORD` | Green progress | Four digits, 1 to 5 | Success or failure |
| `ENTER_PASSWORD_BEFORE_SETTING_PASSWORD` | Red progress | The current password | Success or failure |
| `ESC_MENU` | 🔴🟢🟢🟢 (7) | See below | See below |
| `PASSWORD_SUCCESS_FEEDBACK` | 🔴🟢🟢🔴 (6) | None, lasts 2 seconds | Main menu, or `SET_PASSWORD` when changing the password |
| `PASSWORD_FAILURE_FEEDBACK` | 🟢🔴🟢🟢 (11) | None, lasts 2 seconds | Back to the same password entry, starting over |

**Progress:** each pixel is one digit. Confirmed digits are lit, the current
digit blinks and the remaining pixels are off.

### Gestures

- A gesture counts after 5 camera images in a row.
- A fist is the resting pose and enters nothing.
- After a state change, a gesture that is still held is ignored until you make a fist or show a different number.
- Different digits can follow each other directly. To repeat the same digit,
  make a fist in between.

### Calibration

1. The first fist fixes the camera's exposure, so later images can be compared.
2. The image without a hand shows the background. From then on, only pixels that
   are clearly brighter than the background can belong to the hand.
3. The returned fist sets the palm area that raised fingers are compared with.

Phases 2 and 3 go back to phase 1 after 20 seconds.

### ESC menu

Cover the camera while entering a password to open it.

| Fingers | Action |
|---|---|
| 1 | Resume |
| 2 | Delete the last digit and resume |
| 3 | Clear all digits and resume |
| 4 | Return to the main menu |

### Idle timeouts

- 30 seconds without a new gesture while entering a password or in the ESC menu
  cancels the attempt and returns to the main menu.
- 60 seconds without a new gesture in the main menu returns to calibration. A
  saved password is kept.

The times are set at the top of `src/threads/camera_thread.cpp`.

### Errors

An error is not a state. Its screen replaces the current one until the failed
part works again, and the state is kept.

| Error | LEDs |
|---|---|
| Camera | 🟢🔴🔴🟢 (9) |
| System | 🟢🔴🟢🔴 (10) |

### Diagram

```mermaid
stateDiagram-v2
    state "Main menu, no password" as NoPw
    state "Main menu, password saved" as Saved
    state "Set password" as Set
    state "Enter password" as Enter
    state "Enter current password" as Before
    state "Success" as Ok
    state "Failure" as Bad
    state "ESC menu" as Esc

    state "Calibration: remove the fist" as Remove
    state "Calibration: put the fist back" as Replace

    [*] --> Calibration
    Calibration --> Remove: fist
    Remove --> Replace: hand gone
    Replace --> NoPw: fist, no password saved
    Replace --> Saved: fist, password saved
    Remove --> Calibration: 20 s
    Replace --> Calibration: 20 s
    NoPw --> Calibration: idle 60 s
    Saved --> Calibration: idle 60 s
    NoPw --> Set: 2 fingers
    Saved --> Enter: 1 finger
    Saved --> Before: 2 fingers
    Set --> Saved: 4 digits
    Enter --> Ok: correct
    Enter --> Bad: wrong
    Before --> Ok: correct
    Before --> Bad: wrong
    Ok --> Saved: after Enter password
    Ok --> Set: after Enter current password
    Bad --> Enter: try again
    Bad --> Before: try again
    Set --> Esc: camera covered
    Enter --> Esc: camera covered
    Before --> Esc: camera covered
    Esc --> Set: 1, 2 or 3
    Esc --> Enter: 1, 2 or 3
    Esc --> Before: 1, 2 or 3
    Esc --> NoPw: 4 or idle 30 s, no password saved
    Esc --> Saved: 4 or idle 30 s, password saved
    Set --> NoPw: idle 30 s, no password saved
    Set --> Saved: idle 30 s, password saved
    Enter --> Saved: idle 30 s
    Before --> Saved: idle 30 s
```