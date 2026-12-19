# 0018. Defaults for low-memory computers

Status: Accepted, 2026-12

## Context

Many students use Windows laptops with 4 GB of memory, often shared with
antivirus software and Windows updates. Chromium's defaults are tuned for
faster machines: Memory Saver is off, Energy Saver starts only below 20%
battery, and on Windows and Linux an extension with a background page can
keep the browser running after its last window closes.

Khoj should feel quick on these machines without hiding settings from users
or weakening security. Policies would work but show "managed by your
organisation" and lock the setting, which is wrong for a default.

## Decision

Patch 0012 calls `khoj::SetLocalStateDefaults()` in the desktop branch
of `chrome::RegisterLocalState()`, after the preferences it changes are
registered. Android does not call it. It changes only default values of
browser-wide preferences (checked against Chromium 159.0.8154.113):

| Preference | Chromium default | Khoj default | Trade-off |
|---|---|---|---|
| `performance_tuning.high_efficiency_mode.state` (Memory Saver, `MemorySaverModeState`) | `kDisabled` | `kEnabled` (medium) | Tabs not used for a while are discarded and reload when opened, losing unsaved form text on some sites. Chromium keeps tabs with media, forms in progress or sites on the exception list. |
| `performance_tuning.battery_saver_mode.state` (Energy Saver, `BatterySaverModeState`) | `kEnabledBelowThreshold` | `kEnabledOnBattery` | On battery, background work and frame rates are limited and preloading stops, so some animations and videos may look less smooth. Plugged in, nothing changes. |
| `background_mode.enabled` (`ENABLE_BACKGROUND_MODE` builds: Windows, Linux) | `true` | `false` | Extensions cannot keep running or show notifications after the last Khoj window is closed. Most students never use such extensions; anyone can turn it back on in Settings, System. |

Users can change each one in Settings (Performance, System); a user's own
choice is stored and kept, and enterprise policies still apply. Android does
not register these preferences and is unchanged.

We looked at and left alone:

- **Preloading** (`net.network_prediction_options`). Patch 0003 does not
  change it. Chromium already stops prerendering under memory pressure and
  whenever Energy Saver is active, and plain preconnects are cheap. Turning
  it off would slow ordinary page loads on slow connections.
- **Site isolation, the sandbox and process limits.** They cost memory but
  are a security boundary. They stay exactly as in Chromium.
- **Hardware acceleration.** Turning it off moves work to the CPU and makes
  most cheap laptops slower.

## Consequences

- Khoj uses less memory with many tabs open and lasts longer on battery.
- Existing installs that never changed these settings get the new defaults
  on the next start. That is intended.
- The defaults live in one Khoj file and one small patch, so they are easy to
  review and to drop if Chromium changes its own defaults.
