# overlay-inator (`kaihen-overlay`)

Lightweight Switch 2 kaiHEN plugin providing the `kaihen-overlay` IPC service (`<kaihen/overlay.h>`) alongside **stock upstream [Ultrahand-Overlay](https://github.com/ppkantorski/Ultrahand-Overlay) v2.7.0+** and **[ppkantorski/nx-ovlloader](https://github.com/ppkantorski/nx-ovlloader) v2.1.0+**.

## What it does

- **Notification bridge:** Translates `KaihenOverlayCmd_PushNotification` / `DismissNotification` calls from HEN, `libinject`, `hen-settings`, and homebrew into `/config/ultrahand/notifications/*.notify` JSON files rendered natively by Ultrahand.
- **App / mod registry:** Hosts the 16-slot registry (`RegisterApp`, `UnregisterApp`, `UpdateAppStatus`, `ListApps`) and wire-compatible `GetStatus` / `OvlGetState` queries used by `libinject`.
- **Plugin settings:** Exposes a live `Notifications` toggle in hbmenu plugin settings persisted to `/kaihen/config/kaihen-overlay.cfg`.

All `.ovl` loading and VI2 rendering stay in upstream `nx-ovlloader` and `Ultrahand-Overlay`.

## Install

Install **one** format only (never both `.nso` and `.nro`):

- **Standard plugin (kaiHEN 1.0.0+ and okaihen):**
  - `sdmc:/kaihen/plugins/kaihen-overlay/kaihen-overlay.nso`
  - `sdmc:/kaihen/plugins/kaihen-overlay/toolbox.json`
- **Dynamic module (`plugin-host.nso` on okaihen):**
  - `sdmc:/kaihen/plugins/kaihen-overlay/kaihen-overlay.nro`

## Build & Test

```sh
make test   # host-side ASan + UBSan unit tests
make        # builds build/kaihen-overlay.nso and build/kaihen-overlay.nro
```

Requires `DEVKITPRO` with `libounce` and `libokaihen` (auto-detected from `../libokaihen`, `third_party/libokaihen`, or `$DEVKITPRO/portlibs/switch2`; override with `KAIHEN_DIR=...`).
