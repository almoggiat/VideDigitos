# src

The source code of the program.

| Path | Contents |
|---|---|
| `main.cpp` | Prepares signals, the mutex and the message queue, starts the watchdog and waits for shutdown |
| `state_machine.cpp` | The current state, and the one function that changes it |
| `finger_detector.cpp` | Counts raised fingers in an image, using OpenCV |
| `led_translation.cpp` | Turns a mode or the password progress into four pixel colors |
| `threads/` | The watchdog and the three worker threads: camera, password and LED |
| `hardware/` | The camera driver (libcamera) and the LED driver (libgpiod) |

## How the parts work together

- The camera thread reads images and recognizes gestures. It sends password
  digits to the password thread through a POSIX message queue.
- The password thread stores and checks the password.
- The LED thread shows the current state.
- The watchdog starts the worker threads and restarts one that fails. Errors
  are reported with real-time signals.
- The threads share the state, protected by one mutex.
