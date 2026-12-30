# Web interface

| File | What it is |
|---|---|
| `index.html` | The page shell. Asks for the status before anything else loads. |
| `style.css` | All styling |
| `app.js` | Every page: dashboard, routines, routine builder, settings, sign-in |

## Building

Every `pio run` turns these into `data/`, which becomes the filesystem image. It minifies them, adds a
version made from each file's contents (`/app.js?v=1a2b3c4d`), and gzips them. Browsers keep the CSS and
JavaScript for good and only fetch them again when the version changes.

`npm run minify` does the same on its own and prints the sizes.

Station names are in `ZONES` at the top of `app.js`. Their order matches `relay_pins` in
`src/relay_controller.c`.

## API

Everything except `/api/login` needs the `session` cookie and answers 401 without it. Every POST also needs
an `X-Autowater: 1` header, which other websites can't send.

| Request | What it does |
|---|---|
| `POST /api/login` `{"password", "remember"}` | Signs in. The first one ever sets the password. |
| `POST /api/logout` or `/api/logout?all=1` | Signs out this browser, or all of them |
| `GET /api/status` | Relays, plus `run` while a routine or timer queue is going |
| `GET /api/relay?id=0&action=on` | On now, without queueing. Stops after 20 minutes. |
| `GET /api/relay?id=0&action=off` | Off, and out of the queue |
| `GET /api/relay?id=0&action=toggle` | Whichever of those applies |
| `GET /api/relay?id=0&action=timed&duration=300` | Runs for that many seconds, or waits its turn |
| `GET /api/routine/control?action=start&index=0` | Starts a routine. 409 if something is running. |
| `GET /api/routine/control?action=skip` or `stop` | Works on routines and the timer queue |
| `GET /api/routines`, `POST /api/routines` | Reads or replaces all routines |
| `POST /api/ota?type=app` or `spiffs` | Installs an update and restarts |

`on`, `off`, `toggle`, `timed` and `control` all answer with the new status.
