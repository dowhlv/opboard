# OpDial — M5Stack Dial firmware for Opboard

Per-operatory status controller. A port of `public/device.html` (the browser
simulator at `/device/:num`): same screens, colors, menu wheel and timings.
It talks to the Pi only through `GET /api/op/:num` and `POST /api/op/:num/status`.

| File | What it does |
|---|---|
| `opdial.ino` | `setup()`, `loop()`, button/encoder input, the state machine |
| `net.h / net.cpp` | Wi-Fi (with auto-reconnect) and the two HTTP calls |
| `ui.h / ui.cpp` | All drawing into a 240×240 off-screen sprite |
| `op_data.h` | The API payload as a C++ struct |
| `fonts_dmsans.h` | DM Sans pre-rendered for M5GFX (generated — don't edit) |
| `config.example.h` | Template for `config.h` (Wi-Fi + server). `config.h` is gitignored |
| `tools/make_fonts.py` | Regenerates `fonts_dmsans.h` (only needed to change font sizes) |

## One-time setup (Windows, Arduino IDE 2)

Arduino IDE runs on Windows, not WSL, because it needs the USB port.

1. Install Arduino IDE 2 from arduino.cc/en/software.
2. **File → Preferences → Additional boards manager URLs**, add:
   ```
   https://static-cdn.m5stack.com/resource/arduino/package_m5stack_index.json
   ```
3. **Boards Manager** (left sidebar) → search `M5Stack` → install **M5Stack** (3.2.2 or newer).
4. **Library Manager** → install each of these (click "Install all" when it offers dependencies):
   - `M5Dial` by M5Stack (pulls in `M5Unified` and `M5GFX`)
   - `ArduinoJson` by Benoit Blanchon (version 7.x)
5. Create your config. In WSL:
   ```
   cd ~/projects/opboard/firmware/opdial
   cp config.example.h config.h
   nano config.h
   ```
   Fill in `WIFI_SSID`, `WIFI_PASSWORD` (2.4 GHz network that reaches the Pi) and check `SERVER_BASE_URL`.
6. Copy the sketch to the Windows side for the IDE. The repo stays the source of
   truth in WSL; this copy is throwaway. Arduino builds from `\\wsl$` network paths
   are unreliable, so build from a normal Windows folder. Replace `YOUR_WINDOWS_USER`
   (run `ls /mnt/c/Users` to see it):
   ```
   rsync -a --delete ~/projects/opboard/firmware/opdial/ /mnt/c/Users/YOUR_WINDOWS_USER/Documents/Arduino/opdial/
   ```
   Re-run that command after every change pulled or made in WSL. Then in Arduino IDE:
   **File → Open → Documents\Arduino\opdial\opdial.ino**.
   Don't edit the Windows copy. It gets overwritten next sync.

## Board settings (Tools menu)

| Setting | Value |
|---|---|
| Board | M5Stack → **M5Dial** |
| Flash Size | **8MB (64Mb)** |
| Partition Scheme | **8M with spiffs (3MB APP/1.5MB SPIFFS)** |
| PSRAM | Disabled |
| USB CDC On Boot | Enabled (so Serial Monitor works) |
| Erase All Flash Before Sketch Upload | **Disabled** (otherwise the saved op number is wiped) |

The firmware is ~1.4 MB, so the default 1.2 MB app partition is too small and
you'd get "text section exceeds available space". If you see that, re-check the
partition scheme.

## Compile check (no hardware needed)

Click **Verify** (✓, top left). Expected at the bottom:
```
Sketch uses ~1436000 bytes (42%) of program storage space. Maximum is 3342336 bytes.
```

## First flash (when the Dial arrives)

1. **Prove the board works with M5Stack's example first.** File → Examples → M5Dial →
   Basic → **encoder**. Plug the Dial in with a USB-C *data* cable, pick the port under
   Tools → Port, click **Upload**. Turn the dial: the number changes and it beeps.
   - Open **Tools → Serial Monitor** at 115200 and watch the number per click.
     If one click changes it by 4, leave `ENCODER_COUNTS_PER_DETENT 4`. If by 2, set it to 2.
   - If no port shows up or upload fails: hold the small **G0** button on the
     StampS3 module (back of the Dial), plug in the USB cable, release. That forces
     download mode. Then upload again, and unplug/replug afterwards.
2. Open `opdial.ino`, confirm the board settings above, click **Upload**.
3. The Dial shows **SET OP NUMBER**. Turn to pick, press to save. It restarts
   (~2 s), shows *Loading…*, then the idle screen.
4. Serial Monitor (115200) shows `[boot] OpDial — op N …` and any `[api]` / `[wifi]` errors.

## Test checklist

Open the simulator for the same op side by side: `http://10.55.38.220:3000/device/N`.

- [ ] Idle matches the simulator: provider at top, **OP N**, status in color, appt types, ring = status color
- [ ] Turning while idle opens the wheel (centered on the current status, highlight not pre-moved by that same turn)
- [ ] Press opens the wheel with the current status centered; ring stays the current status color
- [ ] Right after the wheel closes (timeout, ← Back, or a save), nudging the encoder within ~300 ms does not reopen it
- [ ] Turning does nothing during the 1.5 s "✓ Status" flash, or on Offline/Unknown Op/Loading/Inactive/Awaiting Assignment
- [ ] Each click moves exactly one row (else adjust `ENCODER_COUNTS_PER_DETENT`); clockwise moves down (else `ENCODER_REVERSE 1`)
- [ ] Wheel loops past the end; slide is smooth (~150 ms)
- [ ] Select a status → "✓ Status" flash 1.5 s in that color → idle; master tablet/TV update within ~1 s
- [ ] ← Back → idle, nothing changed
- [ ] Quick tap opens the menu; tap selects the highlighted row
- [ ] A firm press on the glass counts once (doesn't open the menu and immediately select a row)
- [ ] Wiping across the screen or resting a finger on it does nothing
- [ ] Leave the menu open 10 s → closes without changes
- [ ] Change the op's status on a tablet → Dial updates within ~2 s
- [ ] Unassign the provider → "Awaiting Assignment"; menu won't open
- [ ] Disable the op in admin → "Inactive"; menu won't open
- [ ] Stop the server (`sudo systemctl stop opboard`) → "Offline" within ~2 s; start it → recovers by itself
- [ ] Turn the Wi-Fi AP off/on (or walk out of range) → "Offline" → recovers by itself
- [ ] Hold the button 5 s → op picker; pick an invalid number (e.g. one the server doesn't have) → "UNKNOWN OP"
- [ ] Leave it on overnight → still awake and updating in the morning
- [ ] Idle for `idleDimSeconds` (default 60 s) during the day → dims to `dimBrightnessPct`; any input → full brightness immediately, and that same input still acts normally (opens the menu, etc.)
- [ ] During the `sleepStart`–`sleepEnd` window (default 19:00–07:30), idle for `wakeDurationSeconds` (default 60 s) → backlight off (no dimming step at night)
- [ ] While asleep, the *first* turn/press/tap only wakes it to full brightness — it must not open the menu, move the highlight, or select anything. A second input right after acts normally
- [ ] Change the op's status from a tablet while asleep, at night → wakes to full (if `wakeOnStatusChange`), then goes back to sleep after another `wakeDurationSeconds` of no input
- [ ] Let `sleepEnd` pass with nobody touching the dial → wakes to full on its own (never stays dark through the day)
- [ ] Pull the Wi-Fi/Pi connection before NTP has ever synced (e.g. right after a factory-reset flash with no internet route) → the dial should keep polling the Pi and use its `serverMinuteOfDay` for the schedule instead; if *neither* NTP nor a server timestamp is available yet, it must stay lit (dim at most, never fully asleep) rather than guess
- [ ] Open the op-number picker (hold 5 s) while dim or asleep → always shows at full brightness, and stays full for as long as the picker is open

## Display dim/sleep

Settings (`sleepStart`, `sleepEnd`, `idleDimSeconds`, `dimBrightnessPct`,
`wakeDurationSeconds`, `wakeOnStatusChange`) come from the Pi in the same
`GET /api/op/:num` / `POST .../status` payload as everything else — there's
no Admin UI for them yet (see `server.js`'s `deviceDisplay` comment for where
one would go); edit the defaults in `server.js` and restart `opboard` to
change them for every Dial at once.

**Time source, in priority order:**
1. **NTP** (`pool.ntp.org`, TZ `PST8PDT,M3.2.0,M11.1.0`) — started once in
   `setup()`, syncs asynchronously and keeps retrying on its own.
2. **Fallback:** if NTP hasn't synced yet, the dial uses the `serverMinuteOfDay`
   from the most recent successful `GET`/`POST` response (America/Los_Angeles,
   computed on the Pi), advanced by however many minutes have passed
   (`millis()`) since that response arrived. This is what keeps the schedule
   working across a Dial reboot before NTP has had a chance to resync, as
   long as the dial can still reach the Pi.
3. **Neither available** (no NTP, and either no successful poll yet or the Pi
   has been unreachable since boot): the dial **never sleeps** — it still
   dims on the normal daytime timer, but the backlight never goes fully off.
   This is the fail-safe: the screen should never go dark from a clock the
   dial isn't actually sure of.

## Rolling out 10 units

Every unit runs the **same** firmware with the **same** `config.h`. Only the op
number differs, and that is chosen on the device and saved in flash (it
survives power cuts and re-flashing).

For each unit: plug in → **Upload** → pick its op on the screen → stick a label
on the back → next. No edits between units, ~1 minute each.

To move a Dial to another room later: hold the button 5 s and pick the new op.
`TOUCH_ENABLED 0` in `config.h` turns touch off (button only).

Things that DO need a re-flash of every unit: a new Wi-Fi password/SSID, or a
new Pi address. Finish the Pi's static DHCP reservation before rollout so
`SERVER_BASE_URL` never has to change.

## Changing font sizes (rare)

```
pip install freetype-py
cd ~/projects/opboard/firmware/opdial/tools
python3 make_fonts.py "/path/to/DMSans[opsz,wght].ttf"
```
The TTF is `ofl/dmsans/DMSans[opsz,wght].ttf` from github.com/google/fonts.
DM Sans is under the SIL Open Font License (`tools/OFL-DMSans.txt`).
