# Updating over Wi-Fi

The firmware and the web pages are separate files, updated separately. Your routines and password are stored
apart from both (in NVS), so neither update touches them.

## Build

```bash
pio run              # .pio/build/esp32-c6-devkitm-1/firmware.bin
pio run -t buildfs   # .pio/build/esp32-c6-devkitm-1/spiffs.bin
```

## First update from the old version

The old version keeps routines in the filesystem, so the order matters.

1. Open `http://<controller>/api/routines` and save what it shows, just in case.
2. On the old Update page, install `firmware.bin` as **Firmware**.
3. After the restart you get the recovery page. Choose a password.
4. Open `http://<controller>/api/routines` and check that your routines are there.
5. Go back to `http://<controller>/` and upload `spiffs.bin` as **Web pages**.

Never upload `spiffs.bin` first. The old firmware erases your routines when you do.

## Later updates

Use Settings on the web page. If a change touches both, install the firmware first.

## If something goes wrong

- **Web page upload fails:** the controller shows its recovery page instead. Upload `spiffs.bin` again. The
  page is also always at `/recovery`.
- **Firmware upload fails:** the old firmware keeps running.
- **Forgotten password:** erase the flash over USB and install everything again. This also erases your
  routines.
- **New firmware starts but can't get online:** wait. After 5 minutes it goes back to the previous firmware,
  and it also does if it restarts before then. This needs a bootloader built with rollback, which only a USB
  install puts on the controller.
