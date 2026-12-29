# inc

The header files. Each one declares what the `.cpp` file of the same name in
`src` provides. `threads.hpp` covers all files in `src/threads`.

These hold settings that may need changing:

| File | Settings |
|---|---|
| `finger_detector.hpp` | Thresholds of the finger detection |
| `led_config.hpp` | GPIO chip, pins and blink times |
| `threads.hpp` | Password length, and how many images confirm a gesture |
