# RecyConnect scale: first flash and hardware acceptance guide

This guide is for the owner of the scale. It walks you through flashing the new firmware to your real board and checking that it works. Each test has a table. Fill in the Result column as you go.

Nothing in this firmware has run on real hardware before this guide. You are the first. If something looks wrong, stop and see section 5.

## 1. Before you start

### What you need

- The ESP32 NodeMCU-32S board with the HX711 amplifier wired as before: DT on GPIO4, SCK on GPIO5, buzzer driver on GPIO19.
- A USB cable that carries data (some cables only charge).
- The load cell and bin, wired the same as with the old sketch.
- Known weights. Two or three are enough, for example 1 kg, 2 kg and 5 kg. You must know their true weight.
- A phone or laptop with Wi-Fi.
- A serial monitor. The command `idf.py monitor` shows the board log, so you can use that.
- A PC with ESP-IDF v6.1 installed (section 3).

### What the firmware does

1. It reads the HX711 and turns the reading into kilograms using your calibration.
2. At start-up it waits 30 seconds for the scale to settle, then sets zero (tare) with the bin empty.
3. It connects to Wi-Fi (two saved networks, called slot 1 and slot 2) and posts the weight to the server about once per second as device scale-01 (the interval becomes 10 seconds only after the server answers 401, wrong device key).
4. It turns the buzzer on at 8.0 kg and off again at 7.95 kg. It turns it off on any sensor error, when paused or not zeroed.
5. If it cannot get online, or you hold the BOOT button, it opens its own Wi-Fi network named RecyScale-XXXX with a setup page (Wi-Fi and Calibration tabs).
6. It stores the calibration in flash so it survives power loss, and keeps one previous copy.

## 2. Keeping your old calibration (read before flashing)

### What the code and partition table say

The usual Arduino ESP32 default layout (from general knowledge of that layout, not read from your sketch file): NVS at 0x9000, size 0x5000; otadata at 0xE000; app at 0x10000.

This project (`partitions.csv`):

| Partition | Offset | Size |
|---|---|---|
| nvs | 0x9000 | 0x6000 |
| phy_init | 0xF000 | 0x1000 |
| factory (app) | 0x10000 | 0x180000 |

What this means, stated carefully:

- The NVS partition starts at the same place (0x9000) but is 0x1000 bigger. It now also covers 0xE000-0xEFFF, where the Arduino layout had otadata.
- `idf.py flash` writes the bootloader, the partition table and the app. It does not erase the old NVS area. So your old saved data at 0x9000 should still be physically there after flashing.
- I could not verify from the code what the NVS library does with the page at 0xE000 if it holds old otadata content. A scale that never did an over-the-air update normally has that area blank, which should be fine.
- The old sketch stored its calibration under the NVS names recy-combo, recy-scale and recy_scale. The firmware looks for exactly these names at boot (`main/legacy_kv.h`) and imports them if its own calibration store is empty. So the import can work, but only if the old data survives.
- Danger: at boot the firmware ERASES the whole NVS partition if NVS reports no free pages or a newer version (`init_nvs` in `main/app_main.c`, log line starts with `nvs erase and retry`). If that happens the old calibration is gone, and so are saved Wi-Fi settings (they are re-seeded from your secrets file, section 3).
- An imported calibration is a best guess. The firmware marks it as unverified until you do one real calibration test.

### Before the first flash

Back up the old NVS area BEFORE you flash anything, with the old sketch still on the board and the board on its COM port:

`esptool read_flash 0x9000 0x5000 old_nvs.bin`

Keep `old_nvs.bin` somewhere safe. If the import does not work, this file is the only copy of the old calibration. Note that the Arduino Wi-Fi driver may have kept the old Wi-Fi name and password in plain text in that area, so keep the file private and do not share it.

### Safe procedure

1. With the OLD sketch still on the board, open the serial monitor and type `show` then Enter. The sketch prints its calibration.
2. Write the values here. Take a photo of the screen too.

| Item | Value |
|---|---|
| Factor | |
| Table (each point: weight and counts) | |
| Anything else it prints | |

3. Flash the new firmware (section 3).
4. Watch the first-boot log for one of these lines:
   - `legacy calibration imported and saved: UNVERIFIED, recalibrate and verify with known weights` means the import worked.
   - `no legacy calibration to import` means nothing was found. This is the result if the old data was erased or is not there.
   - `calibration present, source N` means a calibration already existed (second and later boots).
   - `nvs erase and retry` means the NVS was wiped. It is followed by an ERROR line `NVS erased: saved Wi-Fi networks, calibration and any legacy Arduino calibration were lost`. Expect no import.
   - `calibration read error, not importing and not saving` means flash could not be read at boot. Nothing was imported or overwritten. Reboot and check again.
5. If there was no import, recalibrate (test F). It takes a few minutes.
6. The Calibration tab shows the banner "Default calibration - verify with a known weight" while no calibration exists (the `/api/cal` field `source` is `default`). The boot log prints the source name (`default`, `imported` or `calibrated`).
7. If there was an import, the Calibration tab shows the banner "Imported - verify with a known weight". It stays until you do one real calibration test (test F). An imported calibration carries a very low weight, so one real test at a weight replaces the imported point at that weight.

## 3. Building and flashing

### Set up ESP-IDF

1. Install ESP-IDF v6.1 on Windows.
2. Open PowerShell and run: `. C:\Espressif\tools\Microsoft.v6.1.PowerShell_profile.ps1`
3. Go to the project folder (the folder that contains `partitions.csv`) with `cd`.

### Create your secrets file

The firmware can start with your Wi-Fi name, password and device key already inside. These are called seeds.

1. Copy `secrets.example.cmake` to `secrets.cmake` in the project folder.
2. Edit it and fill in your own values:
   - `SEED_SSID` = your Wi-Fi name (placeholder here: MyWifiName)
   - `SEED_PASS` = your Wi-Fi password (MyWifiPassword)
   - `SEED_DEVICE_KEY` = the device key for the server (MyDeviceKey)
3. The seed network becomes slot 1. Seeding only fills values that are missing in flash. It never overwrites values already saved.
4. `secrets.cmake` is git-ignored. Never commit it.
5. The built image contains these values in plain text. Do not share the `.bin` files or the `build` folder.
6. Because the file is new, run `idf.py reconfigure` once. After that, editing the file is picked up by the build.

### Build and flash

1. `idf.py build`
2. Find your COM port in Windows Device Manager under Ports (COM and LPT). Unplug and replug the board to see which one appears.
3. `idf.py -p COM5 flash monitor` (replace COM5 with your port).
4. If it cannot connect, hold the BOOT button while it says "Connecting...", then release.
5. To leave the monitor press Ctrl+].

### First-boot log, in order

Look for these lines. Timestamps and extra lines will differ. The text is taken from the source code.

| Order | What you should see | Meaning |
|---|---|---|
| 1 | `recyconnect scale starting` | App started. The buzzer driver starts before this line. |
| 2 | `wifi seed ok: N` | Seeds were applied. (`wifi seed failed` means a problem.) |
| 3 | One of the calibration lines from section 2 | Calibration state. |
| 4 | `init dt=4 sck=5` | HX711 pins. |
| 5 | `HX711 detected, measured NN.N SPS` | Sensor found. SPS is samples per second. The lines `HX711 sample rate not measured` or `... out of range, keeping default timeouts` are warnings. |
| 6 | `calibration loaded from source N, seq=N, points=N` | Calibration in use. |
| 7 | `connecting, slot 1, ssid 'MyWifiName'`, then `got ip x.x.x.x`, then `connected, slot 1, RSSI -NN dBm` | Wi-Fi up. |
| 8 | `waiting for network time, certificate verification stays on` (may appear), then posts begin | Time sync (SNTP) is needed for the secure connection. |
| 9 | `Render: {...} \| HTTP: 200` | The server accepted a post. |
| 10 | About 30 s after start: `tare accepted: zero_raw=NNN sd=N.N` | Zero was set. `tare rejected` or `tare failed (...), retry` means the bin was not empty or not still. |
| 11 | `boot mode NORMAL (held=0 wifi=1 prev_timeout=0)` | Normal mode chosen (at the latest 30 s after start if Wi-Fi is slow). |
| 12 | Once per second: `ADC: N \| Zero: N \| Net: N \| Weight: 0.000 kg \| Status: ok` | The status line. |

Do not raise the HTTP client log level to DEBUG. It would print request headers, including the device key.

### Start-up timing and the buzzer

After every power-up the buzzer cannot sound for about 35 to 42 seconds: the sample rate is measured first (about 3 s), then the scale waits 30 s to settle, then the tare takes up to 8 s, then the reading has to stabilise. If the device resets while a heavy load is on the bin, the boot tare is refused (status zero_error, buzzer off) until the bin is emptied and the scale is tared or restarted.

### Security note

The setup access point is open (no password). While provisioning is active, anyone in radio range can change things: tare, calibration reset or restore, the device key and Wi-Fi slot 2. The provisioning window lasts 10 minutes. Use it only when you are present.

## 4. Acceptance tests

Fill in the Result column with PASS, FAIL or the number you saw. Use Notes for anything odd.

### A. First boot and zero

| Step | What to do | Expected | Result | Notes |
|---|---|---|---|---|
| A1 | Empty the bin. Power up. | Log starts as in section 3. | | |
| A2 | Wait 30 s. | `tare accepted: zero_raw=...` | | |
| A3 | Watch the status line. | `Weight: 0.000 kg`, `Status: ok`. Before the tare it may show `not_zeroed` or `unstable`. | | |
| A4 | Touch the bin lightly, then let go. | The weight moves, then returns to about 0.000. | | |

### B. Wi-Fi and server

| Step | What to do | Expected | Result | Notes |
|---|---|---|---|---|
| B1 | Boot with your Wi-Fi on. | `connecting, slot 1` then `got ip`. | | |
| B2 | Wait for posts. | `HTTP: 200` about once per second (the log prints a post line when the code changes and about every 30 posts). Real posts to the production server were approved for this test. Device id is scale-01. | | |
| B3 | Check the server for scale-01. | Weights appear. | | |
| B4 | Wrong device key: set a wrong key (setup page, E6) and reboot. | `HTTP: 401` and `server rejected the device key`. It keeps trying every 10 s (the interval after a 401). No crash. Put the right key back afterwards. | | |
| B5 | Turn the router off. | `disconnected, reason=...`, `link lost`. Retries about every 15 s, alternating slots. After about 60 s: `restarting Wi-Fi connection`. | | |
| B6 | Turn the router on. | It reconnects by itself. | | |
| B7 | Slot 2 valid, slot 1 not available. | `connecting, slot 2` and it connects. | | |
| B8 | Unplug the HX711 (DT, SCK or power). | Within about 2 s: `Status: sensor_error`. The weight is null (no weight is sent). Log: `no valid HX711 sample for 2000 ms`. | | |
| B9 | Leave it unplugged for 2 minutes. | No watchdog reset, no reboot loop. | | |
| B10 | Plug it back in. | `HX711 samples resumed`. Status returns to ok. | | |

### C. Buzzer

Limits (from `buzzer.h`): ON at 8.0 kg or more, OFF at 7.95 kg or less. Calibrate first (test F).

| Step | What to do | Expected | Result | Notes |
|---|---|---|---|---|
| C1 | Put 5 kg on. | Buzzer off. | | |
| C2 | Increase the load to 8.0 kg or more. | Buzzer ON. | | |
| C3 | Reduce to just under 8.0 kg but above 7.95 kg. | Buzzer stays ON. | | |
| C4 | Reduce to 7.95 kg or less. | Buzzer OFF. | | |
| C5 | With the buzzer on, unplug the HX711. | Buzzer OFF within about 2 s. | | |
| C6 | HARDWARE CHECK, power off: look at the buzzer driver stage. Is there an EXTERNAL pull-down resistor from the GPIO19 side of the driver to ground (for example 10 kOhm)? | Yes. Without it GPIO19 can float high during reset or a crash and the buzzer may sound. The chip's own pull-down does not help while the pin is an output. | | |
| C7 | Press the EN (reset) button several times and listen. | No stray buzzer sound. | | |

### D. Entering provisioning mode

Provisioning means the setup page on the scale's own Wi-Fi.

Warning: do NOT hold BOOT while you press reset or plug in power. That puts the chip in download mode and the firmware does not start.

| Step | What to do | Expected | Result | Notes |
|---|---|---|---|---|
| D1 | Power up normally. THEN press and hold BOOT (GPIO0) for 3 s, within the first seconds. The decision window ends 6 s after boot. | `BOOT held for 3000 ms`, then `boot mode PROVISION (held=1 ...)` at about 6 s. | | |
| D2 | On a phone, look for the Wi-Fi network `RecyScale-XXXX`. | It exists and is open (no password). Log: `provisioning: join 'RecyScale-XXXX' and open http://192.168.4.1 (timeout 600 s)`. | | |
| D3 | Join it. The setup page may pop up. If not, open http://192.168.4.1. | Page titled RecyScale setup with tabs Wi-Fi and Calibration. | | |
| D4 | Put a weight on the scale during provisioning. | The Calibration tab shows the weight. The buzzer still works above 8 kg. | | |
| D5 | Other way in: reboot with no known network available (saved network missing). | After 30 s: `boot mode PROVISION (held=0 wifi=0 prev_timeout=0)`. | | |
| D6 | Leave provisioning idle for 10 minutes. | `provisioning timed out`, then a reboot. | | |
| D7 | Read the log after that reboot. | `boot mode NORMAL (held=0 wifi=0 prev_timeout=1)`. It does not enter provisioning by itself this one time. | | |

Note: some USB serial adapters toggle the DTR and RTS lines. That can hold BOOT low or reset the chip by accident, and can force provisioning. If D1 behaves strangely, try another cable or a plain USB power supply.

### E. Adding a second Wi-Fi

| Step | What to do | Expected | Result | Notes |
|---|---|---|---|---|
| E1 | Enter provisioning (D1). Open the Wi-Fi tab. | A list of networks and a form. Hint: Saved as Wi-Fi slot 2. Slot 1 is never changed. | | |
| E2 | Pick a network, type its password, leave Device key empty, press Save. | The page says "Saved, restarting". Log: `saved slot 2 ssid '...'`. | | |
| E3 | After the restart. | It connects (slot 1 if available, else slot 2). | | |
| E4 | Repeat with a different network. | The new network REPLACES slot 2. Slot 1 is unchanged. | | |
| E5 | Look at the page and its source after saving. | The device key is never shown (the field is write-only). | | |
| E6 | Save again with a device key typed in. | Log: `saved slot 2 ssid '...' and device key`. | | |

### F. Calibration walkthrough

Do this in provisioning mode, in the Calibration tab. Use 3 weights, for example 1 kg, 2 kg and 5 kg.

| Step | What to do | Expected | Result | Notes |
|---|---|---|---|---|
| F1 | Empty the bin. Press Tare and confirm. | "taring, keep the bin empty and still", then done. Allow up to about 34 s. Weight near 0. | | |
| F2 | Put the 1 kg weight on. Wait until it is still. | The big number shows about that weight. | | |
| F3 | Type the true weight in Known weight (kg). A comma works (1,000). | The field accepts it. | | |
| F4 | Press Calibrate. | A progress bar: "waiting for the reading to settle", then "measuring". | | |
| F5 | Wait for the end. | "saved: 1.000 kg measured as N counts (sd N, N samples)". A new row in the table. A quality report and a suggested next weight are shown. | | |
| F6 | Wrong entry on purpose: with 1 kg on the scale, type 5 and press Calibrate. | A message starting "needs confirmation: you typed 5.000 kg but the scale reads ...". A red Confirm and save button appears. Do NOT press it. | | |
| F7 | Change the typed value back to 1 and press Calibrate. | The confirm button goes away. It measures normally. (Confirm is bound to the exact value you typed.) | | |
| F8 | Repeat F2-F5 with 2 kg. | A second row. | | |
| F9 | Repeat F2-F5 with 5 kg. | A third row. | | |
| F10 | Imported calibration only: the banner "Imported - verify with a known weight". | It disappears after the first real test, and the first real test at a weight outweighs the imported point at that weight. | | |
| F11 | Default calibration only (nothing saved or imported): the banner "Default calibration - verify with a known weight". | It disappears after the first real test. | | |

Fill in:

| Weight placed (true) | Reading before calibration | Reading after calibration |
|---|---|---|
| 1 kg | | |
| 2 kg | | |
| 5 kg | | |

### G. The key test: repeatability

This tells you whether the scale gives the same answer every time. Do it after calibration.

Manual test:

1. Empty bin, wait for 0.000 kg.
2. Place a known weight in the middle. Wait until it is still. Write down the reading.
3. Remove it. Wait until the display reads 0.000 again.
4. Replace it in the same spot. Write down the reading.
5. Do 5 cycles in total.

| Step | Cycle | Reading (kg) | Zero after removal (kg) | Notes |
|---|---|---|---|---|
| G1 | 1 | | | |
| G2 | 2 | | | |
| G3 | 3 | | | |
| G4 | 4 | | | |
| G5 | 5 | | | |
| G6 | Spread (highest minus lowest, in g) | | | |

Acceptance: all five agree within the confidence the page reports. The target is about 5 g.

Automatic test with the Verify button:

| Step | What to do | Expected | Result | Notes |
|---|---|---|---|---|
| G7 | Put the weight on, type its true weight, press Verify. | Prompts "cycle N of 3: remove the weight" and "place the weight". Follow them 3 times. | | |
| G8 | Read the result. | `pass: spread X g, mean zero return X g, mean error X g`. Record all three numbers. The pass limits are untuned guesses (10 g zero return, 10 g or 1 percent spread). | | |

Verify result: spread ____ g, zero return ____ g, error ____ g.

### H. Persistence and safe saving

| Step | What to do | Expected | Result | Notes |
|---|---|---|---|---|
| H1 | Unplug the power and plug it in again. Open the Calibration tab. | The table is still there. | | |
| H2 | Put a known weight on. | The reading is still right. | | |
| H3 | Press Calibrate on a weight. As soon as "saved" appears, pull the power. | After restart the log shows `calibration loaded from source N, seq=N, points=N`. The table is either the previous one or the new one. It is never empty or garbled. | | |
| H4 | Press Restore previous. | "previous calibration restored". If there is nothing to restore: "there is no previous calibration to restore". | | |
| H5 | Press Reset (do this last, then recalibrate). | A confirmation is asked first. After confirming: "calibration reset to the factory default, tare and calibrate again". | | |

### I. Old calibration import (only if section 2 applies)

| Step | What to do | Expected | Result | Notes |
|---|---|---|---|---|
| I1 | Look at the first-boot log. | `legacy calibration imported and saved: UNVERIFIED...` or `no legacy calibration to import`. | | |
| I2 | If imported: put a known weight on. | Compare with the factor and table you wrote down in section 2. Note the difference in g. | | |
| I3 | Open the Calibration tab. | The banner "Imported - verify with a known weight" is shown. | | |
| I4 | Do one real calibration test (F). | The banner disappears. | | |

### J. Judgements only you can make

| Item | What to do | Your notes |
|---|---|---|
| Display stability | Watch the weight with a load on for 1 minute. Does it jump? By how much? | |
| Creep after removal | Remove a heavy weight. Does the reading return to 0.000 kg? How many seconds does it take? | |
| Light items | Put something light (about 100 g) in the bin right after removing something heavy. Is it read correctly? | |

## 5. If something fails

### Status names (the Status: field and the server)

| Status | Likely cause | What to check |
|---|---|---|
| ok | Normal. | Nothing. |
| unstable | The reading is moving. Load just placed, or the bin is shaking. | Let it rest. Check the bin touches nothing. Check cables. |
| zero_error | The zero is outside the expected range. | Empty the bin and tare. Check nothing rests on the cell. |
| sensor_error | No valid HX711 sample for 2 s. | Wiring on GPIO4 and GPIO5, HX711 power, loose connector. |
| not_zeroed | The start-up wait is not over, or the tare failed. | Wait 30 s with an empty bin. Look for `tare rejected` or `tare failed` in the log. |
| paused | The scale reports paused while calibration holds it. | Wait for the calibration job to finish. |

### Messages on the calibration page

| Message | Likely cause | What to check |
|---|---|---|
| fail: tare first, the scale is not zeroed | No valid zero yet. | Press Tare with an empty bin. |
| fail: still creeping, check the bin touches nothing | The reading keeps drifting. | The bin rubs on something. Let the load cell rest. |
| fail: too noisy, check the cable and that the bin is still | Noise. | Cable, power supply, vibration. |
| fail: sensor not responding | HX711 not answering. | Wiring and power. |
| fail: weight too small, place the known weight first | No weight on the scale. | Put the weight on before pressing Calibrate. |
| fail: calibration changed during the session, try again | Something changed the calibration while measuring. | Press Calibrate again. |
| fail: the zero changed during the session, try again | The zero moved during the test. | Keep the bin steady and retry. |
| fail: reading changed, try again | The weight moved or was touched. | Leave it alone while it measures. |
| needs confirmation: you typed X kg but the scale reads Y kg | The typed value is far from the current reading. | Check the typed number. Confirm only if it is right. |
| needs confirmation: this reading differs from earlier tests | The same weight gave different counts than before. | Confirm only if the weight is right. |
| fail: a heavier weight must read higher than a lighter one | A wrong weight was typed. | Check the typed values. |
| fail: reading out of range for this weight | Typed value or sensor is wrong. | Check the typed weight and the sensor. |
| fail: the table is full | Too many points. | Test an existing weight, or Reset. |
| fail: accuracy off by X g: recalibrate | Verify found a large error. | Recalibrate. |
| fail: zero did not return to 0 / the zero does not come back | Zero creep. | Nothing touching the bin. Let the cell rest. |
| fail: placements differ by X g | Mechanical bind or noise. | The bin sits flat and nothing rubs. |
| fail: timed out ... | The weight was not placed or removed in time. | Retry and follow the prompts. |
| fail: reset needs confirmation | Reset pressed without confirming. | Confirm in the dialog. |
| tare active but could not be saved, it is lost on reboot | Flash write problem. | Retry. Tare again after the next boot. |

### Boot and storage

| Log line | Meaning |
|---|---|
| `nvs init failed: ..., restart N of 3` | Storage error. Up to three restarts, 5 s apart. |
| `storage failure, weighing disabled` (every 10 s) | Storage failed for good. The scale and the buzzer have no readings. Reflash. |
| `device key is missing, not posting` | No device key saved. Set it in secrets or on the setup page. |
| `no stored Wi-Fi credentials` | No network saved. Use provisioning. |

## 6. Known limitations and what is not done

- Calibration sessions do learn a noise value (it loosens or tightens the stability band, growth capped at 1.25 times per session). Zero-return learning and a noise-based re-zero band are NOT implemented: the re-zero thresholds stay at defaults.
- The earlier problem where an imported calibration outweighed real tests is fixed: imported points now carry a very low weight, so a real test dominates.
- Nothing has run on real hardware before this guide.
- The setup portal is an OPEN access point. Anyone in range can reach it while provisioning is active. Writes need a custom header, but there is no password. Use provisioning only when needed (see the Security note in section 3).
- An object lighter than about 30-50 g placed right after a heavy item is removed can be zeroed away by the automatic re-zero. This is bounded and configurable.
- If NVS fails permanently the buzzer has no readings. The device logs an error every 10 s.
- Do not raise the HTTP client log level to DEBUG. It prints request headers including the device key.
- Whether the old NVS data survives the partition change could not be confirmed from the code (section 2).
- The verify limits (10 g zero return, 10 g or 1 percent spread, 2 s hold) are untuned guesses.

Items checked by reading the code only, not on hardware:

- HX711 timing and ready detection, including DOUT behaviour after the 25th clock pulse.
- Wi-Fi handover to provisioning (pausing the client and starting the access point), and scanning while the access point is up.
- DNS captive popup on iPhone and Android, and the DHCP DNS offer.
- Flash write timing during a calibration save or tare persist while the scale keeps running.

If anything surprises you, write it in the Notes column and keep the serial log lines around it.
