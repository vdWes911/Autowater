# Tests

These run the firmware's own code on your computer, with small stand-ins for ESP-IDF and a clock the
tests control, so 20 minutes of watering takes no time. No controller is needed.

From the project folder, on Windows (needs WSL with `gcc` and `make`):

```powershell
wsl make -C test/host
```

On Linux or macOS with GCC: `make -C test/host`. Build the firmware once first (`pio run`), because the
tests use the cJSON that PlatformIO downloads.

| File | Covers |
|---|---|
| `host/test_relay.c` | Timer queue, routines, and the cut-off that stops water running for ever |
| `host/test_store.c` | Checking, saving and migrating routines, and the JSON nesting limit |
| `host/test_main.c` | Boot order, and when new firmware is kept or rolled back |

Not covered: Wi-Fi, the web server, sign-in and the relays themselves. Check those on the controller.
