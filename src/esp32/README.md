# OpenOSC Wireless Module

The same ESP-IDF sources and GPIO protocol support all three boards. Build the module images for the chip on the board. The ZT703S and ZT706S use the same module image with both the original STM32H7B0 and the experimental GD32H737VMT6 replacement. Install the instrument firmware for your model and MCU, then open **Settings → Wireless Module**.

| Board | ZIP | Availability | Flash |
| --- | --- | --- | --- |
| ESP32-C3 SuperMini | `OpenOSC-ESP32-C3-vX.Y.Z.zip` | Release | 4 MiB |
| ESP32-S3 SuperMini | `OpenOSC-ESP32-S3-vX.Y.Z.zip` | Release | 4 MiB embedded quad flash |
| DFRobot Beetle ESP32-C6 | `OpenOSC-ESP32-C6-vX.Y.Z.zip` | [Build locally](#build-and-install) | 4 MiB embedded flash |

The ESP32-S3 images leave any PSRAM unused and run the application on one core. Each module accepts only application and Recovery images built for its own chip. The ESP32-C6 contributor tested the Beetle and its Panel build on a ZT706S.

## Wiring

### DFRobot Beetle ESP32-C6

The [reported ZT706S setup](https://github.com/bve/OpenOSC/issues/798) uses four connections. GPIO6 connects to SWCLK (PA14), GPIO17 to SWDIO (PA13), GND to ground and BAT to VIN on the module connector. **Disconnect the Beetle from the instrument before connecting USB-C.** GPIO5 selects the standalone SWD probe and GPIO4 is the optional NRST output. Both were left unconnected in this setup. GPIO7 selects the module's web Recovery. The contributor did not report testing Wireless SWD or the optional GPIO1 buzzer on this board.

On the tested ZT706S, VIN drops to 0 V when the instrument switches off, so the Beetle loses power. If your module has a separate supply, OpenOSC 0.24.7 or later asks it to sleep at shutdown. With older instrument firmware, allow up to two minutes for a module running 0.24.7 or later to detect a silent link and sleep.

### ESP32-C3 and ESP32-S3 SuperMini

| ESP32-C3 SuperMini | ESP32-S3 SuperMini | ZT703S / ZT706S | Direction |
| --- | --- | --- | --- |
| GPIO4 | GPIO13 | SWCLK / PA14 | Instrument TX and wake signal |
| GPIO3 | GPIO12 | SWDIO / PA13 | Companion TX |
| 3V3 | 3V3 | VDD (about 3.0 V) | Power from the instrument |
| GND | GND | GND | Common signal ground |

Use 3.3 V logic. Connect the SuperMini's 3V3 pin directly to the instrument's VDD pad and connect their grounds. Switching off the instrument cuts power to the SuperMini.

### Optional buzzer

**GPIO1** provides an active-high 3.3 V PWM signal for an optional buzzer driver. Connect it to a suitable driver input, such as the optocoupler input used on the ZT706S bench. The instrument sends notes and rests over the GPIO link.

Open **Settings → Wireless Module → Beeper** on the instrument.

- **Duty** sets the PWM duty cycle for all tones, including [SCPI buzzer commands](../../docs/SCPI_DESKTOP.md#wireless-module-commands). Choose 10% to 50% in 5% steps. The default is 25%. The instrument sends this setting on each connection. Module firmware through v0.24.7 lacks adjustable duty. If **Update ESP** appears, update the module application.
- **Tone pitch** on the ZT703S sets the frequency for diode tones and DMM QC checks. Choose 1000 to 5000 Hz in 100 Hz steps. The default is 2700 Hz. SCPI uses the frequency in the command.
- **Test beep** plays a short pattern so you can compare the settings by ear. It requires a connected module with buzzer support.

On ZT703S, **Measurement → Alerts → Diode tones** signals a short with a steady tone up to 0.100 V. It gives two beeps from 0.101 to 0.449 V and one from 0.450 to 0.900 V. These forward-voltage bands are approximate. The steady tone requires module firmware that supports holding it, and the module stops it if the instrument stops renewing it.

Disconnect the SWD debug probe before enabling the companion. Restart the instrument with the probe disconnected if the menu still reports an attached debugger. The instrument returns the pins to SWD when the link closes. The companion leaves its TX pin as an input before the handshake and during sleep. Disconnect the companion from the SWD pins before using a separate wired probe.

### Instrument link

The instrument uses GPIO with LPTIM2/3 and BDMA2 on STM32H7B0 or TIMER15/16 and DMA0 on GD32H737. The ESP uses UART1. The link starts at 500000 baud, 8N2, after each wake. Both sides can then negotiate up to 4000000 baud and step down when replies are missed. Earlier builds without speed negotiation run at 500000 baud. Update both firmwares to enable faster transfers. The PA14 wire idles low and a high pulse wakes the module. The ESP32-C3 wakes through its GPIO deep-sleep wakeup. The ESP32-S3 uses the EXT0 wakeup of RTC_GPIO13, which keeps its RTC peripherals powered during sleep. [STM32H7B0 datasheet](https://www.st.com/resource/en/datasheet/stm32h7b0vb.pdf)

The default Wi-Fi transmit-power limit is 8.5 dBm. The **Wi-Fi TX power** row and web settings offer limits from 2 to 20 dBm. The same saved limit applies in Access point and Station modes. Recovery uses it during a browser update. A Recovery started by the physical pin uses the default limit.

The **Signal** row under the transmit power in web settings shows live RSSI, refreshed about once a second. In Station mode it shows the joined access point. In Access point mode it shows the weakest connected client and the client count. Bluetooth LE shows the connected central. Levels from −60 dBm are good, from −75 dBm fair, and lower levels weak. `GET /signal` returns the same reading as JSON, with `null` for a level without a current reading.

Only the instrument opens a reply window. Roll and other low-rate captures can continue during wireless exchanges. At higher capture rates the instrument schedules exchanges between records to protect acquisition timing. If a fast capture stays armed while wireless work is pending, the instrument briefly pauses it for the exchange and then re-arms. **HOLD** frees the bus. With **Power** set to **Off**, the link uses no acquisition time. Ordinary companion functions use GPIO and support RDP1. The **Wireless SWD** menu item appears only with readout protection off (STM32 RDP0 or GD32 effective SPC = 0xAA).

## Build and install

The default build creates the companion application, Recovery and initial USB image for the ESP32-C3 and ESP32-S3. Run this command from the OpenOSC checkout using PlatformIO.

```sh
python3 scripts/build_firmware.py --esp32-only
```

The ESP-IDF 5.5 build uses 4 MiB of available flash. The development output directories are
`build/esp32c3/` and `build/esp32s3/`. A full build stages the instrument firmware, both Wireless
Module ZIPs, and their checksums in `build/releases/vX.Y.Z/`. To stage just the two ZIPs and update
their checksums, pass `--esp32-only --release-dir <directory>`.

For a single board, add `--esp32-target` with `esp32c3`, `esp32s3` or `esp32c6`. With `--release-dir`, only that board's ZIP is replaced. The other files stay in place and `SHA256SUMS` lists them all.

Build the **ESP32-C6** explicitly. Its files go to `build/esp32c6/`. Add `--panel` to embed OpenOSC Panel and write the images under `build/esp32c6/panel/`.

```sh
python3 scripts/build_firmware.py --esp32-only --esp32-target esp32c6
```

Extract the desired `.bin` from the ZIP for your board. For the ESP32-S3 or ESP32-C6, replace `esp32c3` and `ESP32-C3` in the example filenames with the corresponding chip names.

| File in the release ZIP | Development image | Use |
| --- | --- | --- |
| `esp32c3-addon-vX.Y.Z.bin` | `OpenOSC-Companion-ESP32-C3-USB.bin` | Initial USB installation or migration to the Recovery partition layout |
| `esp32c3-addon-app-vX.Y.Z.bin` | `OpenOSC-Companion-ESP32-C3.bin` | **Update module app** in the web admin page |
| `esp32c3-addon-recovery-vX.Y.Z.bin` | `OpenOSC-Companion-ESP32-C3-Recovery.bin` | **Update Recovery** in the web admin page |

An existing 4 MiB OpenOSC module with the original 1.5 MiB application slot can migrate over Wi-Fi. Install **Update Recovery** first, then **Update module app**. Recovery expands the original slot before receiving the application and keeps saved Wi-Fi and module settings. Use the full USB image for initial installation or for a module whose layout Recovery cannot migrate. The full USB image resets the module's settings.

For initial USB installation, disconnect the module from the instrument before connecting its USB cable. Enter the ROM bootloader by holding **BOOT** while pressing **RESET** and flash the USB image at offset zero. This initializes the ESP flash layout and its settings area. With esptool 4.x installed:

```sh
esptool.py --chip esp32c3 --port <esp32-c3-usb-port> write_flash 0x0 build/esp32c3/OpenOSC-Companion-ESP32-C3-USB.bin
esptool.py --chip esp32s3 --port <esp32-s3-usb-port> write_flash 0x0 build/esp32s3/OpenOSC-Companion-ESP32-S3-USB.bin
esptool.py --chip esp32c6 --port <esp32-c6-usb-port> write_flash 0x0 build/esp32c6/OpenOSC-Companion-ESP32-C6-USB.bin
```

The USB images use DIO flash mode and a 4 MiB flash size in their bootloader header.

Build the matching STM32 firmware with `pio run -e firmware` for the ZT703S or `pio run -e zt706s_firmware` for the ZT706S. Install the model's `.OSC` file through OpenOSC Recovery. For a replacement GD32H737VMT6, select the separate [GD32 build targets](../../platformio.ini) for your model.

## Use from the instrument

1. Open the main Settings menu by holding **MENU**. Open **Wireless Module** and select **Power** to wake the board.
2. Select **Wi-Fi mode → Access point** to start the protected `OpenOSC-xxxxxx` network. Its suffix is the last six hexadecimal digits of the module's Wi-Fi MAC address. The **Network**, **IPv4 address** and **Wi-Fi options → AP password** rows show the connection details. After installing the full USB image, join with password `12345678`. Updates through the web admin retain the saved AP password. Open `http://openosc.local/` if the captive portal does not open automatically. The web admin opens without a login.
3. To join an existing 2.4 GHz network, use **Find Wi-Fi networks**, select the network, enter the password and select **Connect**. The password opens a keyboard: the arrows move the frame, **MENU** types the framed key, **F1** shifts, **F2** switches to the symbols, **F3** deletes the last character and **F4** goes back to the networks. The field shows the last character typed and hides the others. The same STA setup is available in the web admin page. In **Station** mode the module automatically retries the saved network if the connection drops.
4. Once the Wi-Fi module has valid time and the instrument's clock is unset, the instrument fetches the companion's clock automatically, retrying every 5 seconds until it succeeds. **Time → Sync time** fetches it on demand. The companion gets network time in Station mode. In AP mode, the admin page can set the companion clock from a browser. The instrument displays UTC and local time and uses the local time for new FAT file timestamps for the current boot. **Time → Time zone** sets the fixed offset from UTC, from UTC-12:00 to UTC+14:00 including the half- and quarter-hour zones. It is an instrument setting: it works with the module off, is saved in `settings.json` as `utc_offset_minutes` and survives restarts. There is no automatic daylight saving: change the offset when the clocks change.
5. **Sleep when idle** offers Never, 1, 5, 15 or 30 minutes. The default is 15 minutes, and the module keeps any previously saved choice. The countdown restarts after the last client disconnects or after an action in the Wireless Module menu. Devices joined to the access point, Bluetooth LE links, and open SCPI and web administration connections keep the module awake. In Station mode, the router provides network access and the timer follows connections to the instrument. Select **Power** again to disconnect clients, turn off both radios and enter deep sleep. The instrument reports **No reply** if it cannot confirm the sleep request. With Development Mode off, the ESP waits in deep sleep for the instrument on power-up.

The `openosc.local` address uses multicast DNS and works in both AP and Station modes from the same local network. If the client cannot resolve `.local` names or another instrument is using that name, open `http://192.168.4.1/` in AP mode or use the **IPv4 address** shown on the instrument in Station mode.

In **Station** mode, the application and Recovery scan all channels and try the strongest compatible access point for the saved network first. If that connection fails, the Wi-Fi driver can try another access point.

The application also supports **Wi-Fi roaming**. By default, if the signal stays below −75 dBm for 5 seconds, the module scans in the background. It switches only if another access point with the same network name and authentication mode is at least 10 dB stronger. It waits at least 60 seconds between scans, even if it finds no better access point. The module uses the saved password and returns to normal network selection if the new connection fails.

Open **Wi-Fi → Wi-Fi roaming** in the module's web admin to turn automatic roaming off or adjust the signal threshold (−90 to −50 dBm), weak signal duration (1–30 seconds), minimum gain (3–30 dB) and scan interval (15–255 seconds). Select **Save** to keep these settings on the ESP. A switch can briefly interrupt connections, so you may need to reconnect an SCPI client. Roaming pauses during module updates, instrument file transfers and Wireless SWD.

The module's hostname is `openosc` by default. It is also the DHCP client name that a router lists for the module in Station mode. To change it, open the web admin at `http://openosc.local/` or the module's IPv4 address and go to **Wi-Fi → Hostname**. Enter 1 to 32 letters, digits or hyphens, such as `zt-703s`, and select **Save hostname**. The name cannot start or end with a hyphen or be a number, and the module keeps it in lowercase. The web admin then opens at `http://zt-703s.local/`, and the same name replaces `openosc` in the other `.local` addresses of this guide. In Station mode the module joins the network again, so the router takes the new name. Give each module its own hostname when several share a network.

Use **Save AP password** in the web admin to choose an 8–63 character WPA2 password. An active Access point restarts with the new password. Upgrade ESP Recovery before changing the password to keep browser updates on the same network. The hostname, AP password, Wi-Fi transmit-power limit, station credentials, Wi-Fi SCPI and Bluetooth LE choices and inactivity timeout are stored on the ESP. Bluetooth LE stays off until it is first turned on from the instrument or the web admin. With Development Mode off, Wi-Fi and Bluetooth start with their radios off after the instrument wakes the companion. When the GPIO link is up, the module turns Bluetooth LE back on if it was last turned on, and the instrument re-applies the remembered Wi-Fi mode, as described in [Startup and status bar](#startup-and-status-bar).

### Startup and status bar

When you turn off the instrument, it asks the module to disconnect clients and enter deep sleep. If the module has a separate power supply and misses that request, it sleeps after two minutes without a valid frame from the instrument. This also applies with **Sleep when idle → Never** or a connected Bluetooth LE or Wi-Fi client. An update in progress can finish first. **Development Mode** keeps the module awake.

The instrument remembers a successful **Power** on and a selected **Power** off in **Wireless Module**. It also remembers the last **Wi-Fi mode** confirmed by the module after a selection or a network join from the instrument. If the module was left on, the instrument wakes it at startup and re-applies that Wi-Fi mode once the link is up. A module that has already brought up Wi-Fi, such as after wireless SWD, keeps its active network. Idle sleep and web-admin changes leave the instrument's startup settings in place. The ESP keeps Bluetooth LE and the other module settings and restores Bluetooth LE when the link is up. The instrument keeps this state in `settings.json` as `companion.power`, `companion.wifi_mode` (`off`, `station` or `access_point`) and `companion.installed`. It writes only the fields that differ from their defaults (off, off, no module).

The status bar shows a Wi-Fi indicator after a module has connected. The indicator sits left of the battery, or left of the profile icon when that is shown:

- **Muted:** Wi-Fi is not up. The link is off or unavailable, the Wi-Fi mode is **Off**, or Station mode has no connection.
- **Accent dot with faint arcs:** Station mode is joining or scanning.
- **Accent indicator:** Station mode is connected, or the Access point is running.

If a manual start gets no answer from a module that has yet to respond this boot, the indicator hides until a module answers again.

### Development Mode

On an instrument with readout protection off, turn on **Development Mode** in **Settings → Wireless Module → Development** or in **Services** in the web admin. Both firmwares must support the setting and the web control requires a current confirmation of that state from the instrument.

Development Mode starts Wi-Fi when the module powers up. The module joins the saved station network, or starts its access point if no station network is saved. It skips idle sleep, ignores Power Off in the Wireless Module menu and keeps the web admin available during MCU restarts. The GPIO link still provides SCPI and file access. Use **Power** to reconnect that link after an instrument restart. Turn off **Development Mode** to restore manual and idle sleep. This setting is off by default and is stored on the module.

With Development Mode on, use **Services → Start Wireless SWD** in the web admin when the instrument is in Recovery or the GPIO link is disconnected. The companion checks the effective readout protection before opening TCP port 4441. If the GPIO link is active, use **Development → Wireless SWD** in the Wireless Module menu to hand over the pins.

## Browse instrument files

Open **Files** in the web admin to browse the instrument's external SPI flash under `/openosc`.
Expand folders in the tree and select one to see its contents. Use the path above the list to move back up.
The browser can download, upload, create, rename and delete files. It can also create, rename
and delete empty folders. An upload uses a temporary file until it is complete. Uploading to a name
that already exists is rejected. Press **HOLD** before large uploads or if **Files** stalls while
the scope is rolling or waiting for a trigger. At high sample rates, file transfers run between
acquisitions.

## Built-in OpenOSC Panel

Enable **Wi-Fi SCPI** and open **OpenOSC Panel** in the web admin. It runs locally in Access point
or Station mode. Use **Wireless Module → Power** on the instrument if the link needs to reconnect
after upgrading. For Bluetooth LE, enable that service, download the panel and open the HTML file
in a browser with Web Bluetooth support. Pair with the PIN shown on the instrument. The downloaded
panel can connect over Bluetooth with Wi-Fi off.

The panel follows the [web interface language](#web-interface-language) of the module.

> [!NOTE]
> Panel v0.57.0 shows the unit label `V` on every Scope channel, including one with a
> [current probe](../../docs/SCPI_DESKTOP.md#current-probes). The numbers on that channel are in amperes.

The ESP32-C3 USB installer and application update include the bundle starting with v0.22.8. The ESP32-S3 and ESP32-C6 images include it in each Panel build.
For a local build, run `python3 scripts/build_firmware.py --esp32-only --panel` from the repository
root. The script uses the standard Python library to download the official
[OpenOSC Panel](https://github.com/Fyfar/openosc-panel) release asset from
<https://github.com/Fyfar/openosc-panel/releases/latest/download/openosc-panel.html.gz> and stages it as
`build/esp32c3/panel/openosc-panel.html.gz` and `build/esp32s3/panel/openosc-panel.html.gz`. Panel releases have included this asset since v0.31.0.
For Panel v0.48.0 and v0.49.0, the build adds [menu styles](panel_menu.css) to the official bundles identified by SHA-256.
The toolbar wraps on narrow screens. Browsers with native popovers but no CSS anchor positioning show menus in the center of the screen.
The compressed bundle can be up to 256 KiB (262,144 bytes) on either chip.
Add `--panel-tag v0.31.0` to embed a specific release.
The build needs no Node.js, npm or local Panel checkout. The images are written under
`build/esp32c3/panel/` and `build/esp32s3/panel/`, and both release ZIPs contain the Panel build.
Omit `--esp32-only` to stage a full release. The `esp32c3-supermini-panel` and
`esp32s3-supermini-panel` PlatformIO environments embed the staged file and stop with instructions
when it is missing.

## Internet access through a relay

Use the [OpenOSC remote relay](../../tools/remote_relay/) on a server you control. The Wireless Module opens an outbound WSS connection in Station mode. The relay provides a browser interface for measurements, waveforms, screenshots and scope controls, plus an optional MCP endpoint. The instrument's network needs no incoming port or public IP address.

1. Install the matching OpenOSC instrument and Wireless Module firmware. Follow the [Wi-Fi update procedure](#update-the-module-over-wi-fi) for a module with the old application slot.
2. Set up the relay with an HTTPS certificate trusted by the module's ESP-IDF certificate bundle. Generate separate device and operator tokens.
3. With the module in **Station**, open `http://openosc.local/#services` or the module's IPv4 address from your trusted local network. Under **Internet access**, enter the **Relay URL**, such as `wss://relay.example.com/device`, and the **Module token** generated for this device. Select **Save and enable** to store both values on the Wireless Module.
4. The module connects after obtaining an IP address and setting its clock. Open the relay in a browser and sign in with the operator token.

Remote access keeps Wi-Fi awake while the instrument is on in Station mode. It shares one SCPI session with local wireless clients and USB CDC. Close any active local SCPI session before using the relay. Use **Disable internet access** in the module's web admin page to remove the saved device token and endpoint.

## SCPI over Wi-Fi and Bluetooth LE

- Enable **Wi-Fi options → Wi-Fi SCPI**, then connect to the displayed IPv4 address on TCP port **5025**. Use a raw socket (VISA resource `TCPIP0::<address>::5025::SOCKET`) and newline-terminated commands such as `*IDN?\n`. The AP and STA modes both support this socket. Use it on a trusted network. The raw SCPI socket itself uses plain TCP.
- Open **Bluetooth**, enable **Bluetooth LE** and use the **BLE PIN** on the instrument to pair. The service uses the Nordic UART Service UUIDs. The PC bridge below exposes it to the same raw SCPI clients on the local PC. ESP32-C3 and ESP32-S3 provide Bluetooth LE. [Espressif BLE guide](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32c3/api-guides/ble/overview.html)

A paired computer or phone reconnects without the PIN. If you forget the module on that device, the module keeps its copy of the pairing. To pair it again, turn **Bluetooth LE** off and back on in **Settings → Wireless Module** on the instrument, then pair within one minute using the **BLE PIN**. Each Off → On in that menu allows one attempt to replace an existing pairing. Turning Bluetooth LE on in the web admin, or its automatic return after sleep or an instrument restart, keeps the existing pairings.

If the BLE stack fails to queue notifications for five seconds, the module closes the BLE connection and releases the SCPI session. Reconnect to start a new session.

```sh
python -m pip install 'bleak>=1.0'
python src/esp32/ble_scpi.py OpenOSC-xxxxxx
```

Connect the SCPI client to `127.0.0.1:5025` while the bridge is running. Use `--port` if that local port is occupied. The first connection can prompt for the six-digit PIN. TCP, WebSocket and BLE share one wireless SCPI session. USB CDC has priority over the shared serial SCPI parser. USBTMC has its own parser.

Commands and replies use the same OpenOSC SCPI handling as USB, including definite binary blocks. The UART sends zero-delimited COBS frames with a CRC, retries a lost reply without repeating its command, and applies backpressure to SCPI. Large waveform transfers take longer over the companion than over USB. In RUN, use `WAV:FRAM?` for successive records, or send `WAV:SNAP` before each `WAV:SEQ?` and `WAV:DATA?` pair. A leased record can temporarily limit local refresh until the next snapshot.

If routine status polling or a SCPI exchange times out on the GPIO link, the instrument makes up to three attempts to reconnect to the module. Reopen the SCPI connection after the link recovers. Check the instrument state before retrying a command whose reply was lost.

### WebSocket transport for browser clients

Enable **Wi-Fi SCPI** and connect to `ws://openosc.local:5026/scpi` or use the instrument's IPv4 address. Use a trusted network for this plaintext connection. The endpoint accepts the Wireless Module's built-in web origins, configured trusted hostnames, `https://fyfar.github.io`, and native clients that omit the Origin header. An occupied wireless session returns HTTP 409 during the handshake.

To open the built-in panel through a custom local DNS name, first point the name to the module's IP address in your DNS server. Open the web admin at `http://openosc.local` or the module's IPv4 address and go to **Services → SCPI WebSocket**. Enter one trusted hostname per line, such as `zt-703s`, and select **Save hostnames**. The module stores the list across restarts. Open `http://zt-703s/panel/` to use the alias.

Each name authorizes its exact HTTP origin on the default port for new WebSocket connections. Enter bare hostnames without wildcard characters, ports or paths. Only add names you control. Clear the field and save to remove the custom entries.

- Open the socket without a WebSocket subprotocol and set `binaryType = "arraybuffer"`.
- Send newline-terminated SCPI commands as text or binary. Keep client messages at or below 1,024 bytes.
- Append each binary reply to the existing SCPI receive buffer. One reply can span several messages, and one message can contain parts of multiple replies. Parse line terminators and IEEE 488.2 binary block lengths from the accumulated bytes.
- For live waveforms, try `WAV:POIN:MODE PEAK`, `WAV:POIN 300` and `WAV:FRAM?`. Increase the point count for more detail. Wait for the complete reply before sending the next query.
- After switching instrument profiles, poll `SYST:PROF?` on the same connection until it returns the expected profile (`DS1052` or `XDM1041`). See [identity and profile](../../docs/SCPI_DESKTOP.md#identity-and-profile) for older clients and firmware. Reconnect if the socket closes.

When a hosted page connects to the module, the browser may prompt for local network access. Enter the module's IPv4 address and allow the request if prompted. [Chrome local network access guide](https://developer.chrome.com/docs/modern-web-guidance/guides/security/local-network-access)

## Wireless SWD programmer

OpenOCD and GDB can halt and resume the CPU, read and write memory and registers, set breakpoints, and reset the instrument MCU through SWD. Choose the configuration for the installed MCU. The STM32 configuration includes its own flash driver. GD32 uses a separate SRAM loader. Disconnect any separate wired debug probe before enabling the companion.

1. Press **HOLD** if a scope capture is running. Wake the companion in **Settings → Wireless Module**, bring up Wi-Fi or enable **Bluetooth LE**, then select **Development → Wireless SWD**. The instrument hands SWCLK and SWDIO over to the probe. In Development Mode, the web admin can also start the probe when the GPIO link is disconnected. SCPI and web administration are suspended while SWD owns the pins.

   If the web start fails, reopen **Services** to see where the check stopped. The probe first requests the debug port ID at 500 kHz. If that fails, it retries at 100 kHz with a line reset, then tries the JTAG and SWD dormant activation paths. It checks the Cortex-M7 and readout protection only after receiving a valid ID.

   For example, `DPIDR ACK 7/7/7/7` means all four attempts sampled three high bits instead of a valid acknowledgement. This leaves the protection state unknown. The GPIO readings show what the ESP sensed locally when driving each line low and high. Expect `SWCLK 0/1` and `SWDIO 0/1`. These readings cannot confirm continuity to the MCU. A result of `0/0` or `1/1` warrants checking the corresponding line for shorts or another active driver.

2. Use OpenOCD with the **CMSIS-DAP TCP** backend. Stock OpenOCD 0.12.0 predates this backend. For a connection check over Wi-Fi, choose one command and substitute the address shown on the instrument.

   ```sh
   # STM32H7B0, either model
   OPENOSC_DAP_HOST=192.168.4.1 openocd -f src/esp32/zt703s-swd.cfg -c 'init; targets; shutdown'
   ```

   ```sh
   # GD32H737VMT6, either model
   OPENOSC_DAP_HOST=192.168.4.1 openocd -f src/esp32/gd32h737-swd.cfg -c 'init; targets; gd32h737_check; shutdown'
   ```

   For GD32 installation and updates, use the [GD32 Wireless SWD tool](../../scripts/gd32_swd.py). Never use the STM32 flash driver on a GD32.

   Wi-Fi listens on TCP port 4441 only while SWD is enabled. The listener accepts any host that can reach it on the active network. AP mode uses the companion's existing WPA2 password to join the network. Bluetooth stops advertising while a computer is connected this way, so the radio serves only the transfer, and starts again after it disconnects.

3. For Bluetooth, use the advertised name or address and the Bleak dependency above. Complete ordinary Bluetooth pairing if prompted. After the bridge reports readiness, run OpenOCD in another terminal.

   ```sh
   python src/esp32/swd_probe.py --ble OpenOSC-xxxxxx
   openocd -f src/esp32/zt703s-swd.cfg -c 'init; targets; shutdown'
   ```

   For GD32, run the GD32 command from step 2 without the `OPENOSC_DAP_HOST` assignment. The BLE bridge exits when OpenOCD disconnects. Start it again for another session. To run a GDB server, omit the `-c` argument and connect GDB to `127.0.0.1:3333`.

4. When finished, run `python src/esp32/swd_probe.py --wifi <address> --close` or the same command with `--ble <device>`. The probe clears halting debug and releases the pins. It also detaches five seconds after OpenOCD disconnects normally. If the connection drops unexpectedly, the probe waits up to one minute for a reconnect so an interrupted flash write can be retried. The web admin and the selected radios return after a session started from the instrument or web admin. Select **Power** in **Wireless Module** to reconnect the GPIO link. If detach fails, the probe remains reachable so it can be retried. A probe waiting for its first connection expires after the configured idle period, or five minutes when **Never** is selected. An attached debugger can remain paused.

### Recover an instrument that cannot start OpenOSC

Keep the instrument powered and reset it to release its SWD pins. Temporarily connect **GPIO5 to GND** on the SuperMini and reset the **SuperMini**. GPIO5 is sampled at startup. The companion starts its WPA2 AP and BLE probe independently of the instrument firmware. The SuperMini USB serial console prints the AP name, Wi-Fi password and pairing PIN. Remove the jumper for normal companion operation.

After detaching a standalone probe, the ESP returns to deep sleep until the instrument wakes it.

The two-wire connection supports software reset through SWD. For hardware reset or connect-under-reset, wire the open-drain output to **NRST** on the target. Use **GPIO6** on the C3 or S3 SuperMini and **GPIO4** on the C6 Beetle. On the Beetle, GPIO6 carries SWCLK. With the wire installed, add `-c 'reset_config srst_only srst_nogate connect_assert_srst'` to the OpenOCD command.

[Arm CMSIS-DAP commands](https://arm-software.github.io/CMSIS-DAP/latest/group__DAP__Commands__gr.html) · [OpenOCD debug adapter configuration](https://openocd.org/doc/html/Debug-Adapter-Configuration.html)

## Web interface language

The module's web pages are English. They translate themselves in the browser into the language chosen with the
selector in the page header, or into the language of the browser until a language has been chosen. The module
keeps the choice in its flash (NVS), so it applies in every browser and survives a restart. Pages that Recovery serves
stay English.

The [built-in OpenOSC Panel](#built-in-openosc-panel) starts in the same language:

1. A language picked with the Panel's own globe button takes priority. The browser remembers it for each address of
   the module, so `openosc.local` and the IPv4 address keep separate picks. To follow the module again, clear the
   browser's site data for that address.
2. Otherwise the Panel uses the language chosen on the module's pages.
3. Until a language has been chosen there, the Panel follows the browser.

This needs Panel v0.48.0 or later. Panel v0.47.0 and earlier are in English. A Panel opened from its website or from the
downloaded HTML file keeps its own language setting. The Panel downloads each translation from the internet once per browser and
address. Until then, for example in Access point mode without internet access, it stays English and shows a notice.

Module images with the Panel report the choice at `GET /language.json`: `{"language":"de"}`, or `{"language":""}` when
none has been made.

Available: English, Deutsch, Español, Français, Italiano, Русский, Українська and 简体中文 (`zh-CN`). A browser that asks for any
Chinese (`zh`, also `zh-TW`) gets the Simplified Chinese pages.

Each language is a dictionary in `main/i18n_<lang>.hpp`. A key is the English text of the page, a value is its
translation, and `{name}` marks a value that the page inserts. `{chip}` stands for the chip name (ESP32-C3, ESP32-S3 or ESP32-C6). A text without an entry stays English.
Texts of files and folders on the instrument are never translated.

To add a language, copy `main/i18n_de.hpp` to `main/i18n_<lang>.hpp`, translate the values and add the language
to `Languages` in `main/i18n.hpp`. `python3 check_web_i18n.py` reports keys that no longer occur in the sources, entries whose
placeholders differ from their key and page texts that have no entry.

## Update the module over Wi-Fi

1. Open the companion's web admin page on its access point or at its station address and select **ESP32-C3 Update**, **ESP32-S3 Update** or **ESP32-C6 Update** for your chip. Use the images from the ZIP for the same chip. To update the instrument, use OpenOSC Recovery on the instrument.
2. When upgrading from the original 1.5 MiB layout, select the new Recovery image and press **Update Recovery** first. The running companion verifies the new Recovery while leaving the application and settings in place. If the transfer is interrupted, retry from this page before updating the application.
3. Select the application image and press **Update module app**. Keep the instrument powered and the browser tab open until the module returns. If the module has the original layout, Recovery expands the slot and restarts once more before it receives the application. In AP mode, the SSID, password and address stay the same. In Station mode, Recovery rejoins the saved Wi-Fi and uses the current address for the upload.

The C3 and S3 use a 768 KiB Recovery partition and a 3,264 KiB application slot (`partitions.csv`). The C6 uses 832 KiB for Recovery and 3,200 KiB for the application (`partitions_esp32c6.csv`). If an application upload is interrupted, reconnect to the module's Wi-Fi network and upload the application `.bin` again from the Recovery web page. In AP mode the address is `http://192.168.4.1/`. Recovery can return to a valid installed application after two minutes without an active upload. To enter Recovery, hold **GPIO7 to GND** while resetting the SuperMini and release it after Recovery starts. It exposes the usual `OpenOSC-xxxxxx` access point. Use **Start module application** if the application is still valid.

While Recovery writes the app, the instrument can show **Starting** and then **No reply** or **Companion link timed out**. Recovery serves the web page while the GPIO link is offline. Once the module admin page has returned, select **Power** in **Wireless Module** if the instrument link needs to reconnect.

After an app update or Wireless SWD session, the web admin stays reachable for up to two minutes while the instrument reconnects. The module then sleeps if the link is still disconnected. An active web update can finish before the module sleeps.

If the installed module admin lacks **Update Recovery**, use the [v0.23.3 companion application](https://github.com/bve/OpenOSC/releases/tag/v0.23.3) as an intermediate update if the installed Recovery can accept an application image. The v0.23.3 application fits the original slot and provides both update controls.

Use the IPv4 address when updating a module whose installed Recovery does not yet advertise `openosc.local`. After updating both images, the hostname works during the application-to-Recovery handoff as well. A Recovery from before the **Hostname** setting answers at `openosc.local` only. Update Recovery before the application to keep a changed hostname during the handoff. A Recovery entered with **GPIO7 to GND** always answers at `openosc.local`.

The ESP-IDF bootloader watchdog covers startup. An eight-second task watchdog covers the main loop, the debug service and firmware uploads. If a newly installed image resets before completing its startup check, the bootloader returns to Recovery.

[Espressif OTA documentation](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32c3/api-reference/system/ota.html)
