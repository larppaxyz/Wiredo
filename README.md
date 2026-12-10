# Wiredo 2.16 — RF FIELD

A movie-style ESP32 touchscreen radar built mostly for looks. It animates
real 2.4 GHz Wi-Fi and Bluetooth Low Energy activity and can do useful spot
checks, such as identifying a device on your LAN or checking a configured
camera snapshot. Coverage is opportunistic and suited to casual use. The
sweep and marker angles are visual effects.

## Screenshots

<img src="docs/images/radar.png" width="300" alt="Wiredo radar after a completed LAN scan, showing 29 hosts and four camera markers">
<img src="docs/images/diagnostics.png" width="300" alt="Wiredo diagnostics displaying counters and a Wi-Fi channel activity chart">

Both images were captured from the running ESP32. The radar shows the results
of a completed LAN scan with 29 hosts and four camera markers. The rotating
device name is hidden.

## Hardware to buy

Look for the **LCDWIKI E32R32P**, the 3.2-inch resistive-touch version. This
SKU matches the wiring verified on the development board. Sellers also list it
as a “3.2-inch ESP32-32E ST7789 USB-C development board.” Check for the
**GPIO27 backlight** and **shared LCD/touch SPI bus** in the seller's pinout.
[LCDWIKI product photos and specifications](https://www.lcdwiki.com/3.2inch_ESP32-32E_Display)

<img src="https://www.lcdwiki.com/images/3/32/E32R32P-03.png" width="300" alt="LCDWIKI E32R32P front, with the resistive touchscreen">
<img src="https://www.lcdwiki.com/images/7/79/E32R32P-04.png" width="300" alt="LCDWIKI E32R32P rear, showing the ESP32 module, USB-C port, and microSD slot">

Front and rear product photos from LCDWIKI.

| Part | What to look for |
| --- | --- |
| ESP32 | ESP32-WROOM-32E module with 4 MB flash |
| Display | 3.2-inch IPS TFT, 240 × 320, ST7789P3 controller |
| Touch | XPT2046 resistive touchscreen |
| USB | USB-C data port for flashing, serial, and power. Use a data-capable cable. |
| Storage | Onboard microSD slot. A FAT32 card is optional for logs, saved WLAN profiles, and snapshots. |

The related E32N32P is the no-touch SKU. The 2.8-inch variants have a different
pinout and enclosure footprint. The [printable enclosure](enclosure/) targets
the E32R32P's 55.04 × 93.70 mm board outline.
[Manufacturer specification and drawing](https://www.lcdwiki.com/res/E32R32P/E32R32P_E32N32P_Specification_V1.0.pdf)

## On screen

- **Header cycle icon**: cycle ALL → WLAN → BLE → WLAN AP picker. **BACK** returns to ALL.
- **ALL mode**: alternate 4.2 seconds of raw Wi-Fi listening with 4.2 seconds of BLE listening.
  WLAN, BLE and discovered LAN contacts remain on the radar. Scheduled visits
  to saved WPA2 networks temporarily take radio priority.
- **WLAN / BLE modes**: listen continuously to that radio and show its contacts.
- **Header pause/play icon**: stop or resume radio listening. The display still animates.
- **LIST / RADAR**: switch between the radar and a signal-sorted list.
- **Tap a WLAN square** or its rotating name to open WLAN details. **TRACK SIGNAL**
  opens the tracker from there. Other RF dots and list rows open their tracker directly.
- **Tap a camera marker** to see its address, detection source and latest archived JPEG.
- **CAM** in ALL mode counts the camera markers currently shown. The sweep takes
  7.2 seconds per turn with a 12-line fading trail.
- **TOOLS**: open **DIAG**, **PORT SCAN** for one LAN host, or **LAN INVENTORY** for the current WLAN.
- **LOCK CH / UNLOCK CH** in DIAG: hold the current Wi-Fi channel or resume hopping.
- **CLEAR**: forget the contact cache and discovery counts. Existing transmitters
  are treated as new when observed again.
- **Tap BOOT** while Wiredo is running to rotate the screen and touch controls
  by 180°. The setting is saved across restarts.
- **Hold BOOT for two seconds**: recalibrate touch. Hold the stylus briefly on
  each cross and lift between targets. Calibration is saved across normal app updates.

**Red dots/red LED = Wi-Fi; blue diamonds/blue LED = BLE; amber triangles/green LED = NET hosts.**
Wi-Fi squares indicate likely access points; circles indicate other transmitters.
New contacts flash the LED for 110 ms with a short gap; bursts queue up to four
flashes per category. Repeated packets from an already tracked address animate its
radar pulse without repeatedly triggering discovery flashes.

Radar angles are a stable hash of each address, not direction. RF radius uses
smoothed RSSI: stronger WLAN/BLE contacts appear closer, without implying meters.
NET hosts use a fixed logical orbit derived from their IP, never fake RSSI. Observation pulses, RX/s and the activity strip reflect actual reception.
RF contacts fade and leave the view after 30 seconds without reception.
LAN host markers stay on the ALL radar after disconnect and display in dim amber.
Each completed scan replaces the results for its AP BSSID. An interrupted scan
keeps the existing results. The radar can hold up to 72 LAN hosts and keeps room
for at least 24 RF contacts. **CLEAR** resets the radar cache.
The larger radar uses radial and background gradients, a fading sweep, and
progressively fading contacts. The KNOWN marquee rotates actual advertised names
and named Wi-Fi networks, with scrolling for long names and fade transitions.
It skips unnamed contacts, blank/question-mark placeholders and MAC-style names;
duplicate names appear once. It never substitutes a MAC address in the marquee.
A randomized address can represent the same physical device as another contact.

## Manual, Auto and Demo modes

Tap the **Wiredo logo** to cycle **Manual → Auto → Demo → Manual**. The logo is
in the same top-left position on radar, RF lists, diagnostics and RF target screens.
The AP picker, passkey and dedicated LAN screens stay in Manual.
A small MANUAL / AUTO / DEMO indicator shows the selected operating mode.

**Manual is the boot default and stays Manual indefinitely.** Inactivity never
starts automatic hunting or a demo. Logo controls no longer require a five-second
hold: they cycle once on release, with a short resistive-touch dropout grace.
Sliding off the logo cancels the tap; holding does not cause repeated cycles.

**Auto** explicitly enables random live-target hunts lasting 10–18 seconds,
interleaved with 20–40 seconds on radar. If no live target is available, it stays
on radar and retries after 5–9 seconds without fabricating contacts.

**Demo** shows the simulated operator cursor/tap ripples, visits **TOOLS → DIAG**,
returns to radar, opens lists and live targets, uses ZERO/HUNT, goes back and
cycles radio filters. Dwell times and target selection vary; all radio data stays
real. Automatic actions wait while logo input, calibration, association or LAN
scanning is in progress.

Touching another control interrupts Auto/Demo and restores Manual radar and the
prior radio filter, channel lock/channel and pause state. That interrupting touch
is consumed: lift and tap again to use a control. Tapping the logo instead
advances the operating mode, including while a target is open. Mode is not saved
across reboots. RF/NET discovery still runs normally in Manual; only automatic
screen navigation/hunting is disabled.

## Target tracking

Selecting a contact opens its own screen. Wi-Fi tracking switches to continuous
raw listening on the target's observed channel; BLE tracking switches to
continuous passive BLE listening. **BACK** restores the previous filter, channel
lock/channel and pause state.

- **LIVE RSSI / LAST RSSI**, strength meter, peak signal and observations per second.
- **SIGNAL STRONGER / WEAKER / STEADY** compares recent one-second RSSI windows
  with a 1.5 dB threshold. **ACQUIRING TREND** is shown until both windows contain
  fresh samples. This is signal feedback, not a direction/range measurement.
- **ZERO** sets the baseline for the signed dB change display.
- **HUNT** resumes listening and searches for the target for up to eight seconds.
  Wi-Fi hops channels until a new target observation arrives, then pins the
  newly observed channel. BLE continues passive advertisement listening.
- **HOLD / RESUME** pauses or resumes reception without leaving the tracker.
- **RSSI TRACE / 15s** shows 250 ms samples of fresh smoothed signal. Missing or
  stale samples create gaps rather than a fabricated continuous signal.
- Status is **LOCKED** for observations within two seconds, **FADING** after that,
  and **LOST** after 12 seconds. Paused and hunting modes have explicit labels.
  These labels describe passive reception, not a connection to the target.

## Diagnostics

**DIAG** shows free heap, actual rendered FPS, received frames/advertisements per
second, queue drops, radio API faults and uptime in neon gradient panels. A
13-channel matrix reflects captured Wi-Fi header observations, not a calibrated
RF spectrum measurement. The timestamped event feed reports real receive-window
changes, discoveries, cumulative packet counters and target/reacquisition events.
The radar also shows a compact heap/FPS readout. **RADAR** returns to the main view.

## Raw discovery

Wi-Fi uses promiscuous reception with a **station interface** for optional
visits to saved networks, listening to 2.4 GHz management,
data and control frames. It discovers actual transmitter addresses, including
clients sending data, probes or control frames, rather than only access points.
When disconnected and not pinned, the receiver hops channels 1–13 every 180 ms
(Finland/European channel plan). An associated link stays on its AP channel.
Frames lacking a transmitter field, including ACK and CTS, contribute to activity
but do not create invented contacts from their destination addresses.

Only header metadata and beacon/probe-response SSIDs are retained. Application
payloads, probe-request SSIDs, authentication material and packet captures are
not stored. The callbacks post bounded metadata events to a worker queue;
overflow is counted. Metadata observations can be sampled on very busy channels.

BLE listens passively for advertisements and streams updates without retaining a
second copy of scan results. Names sent only in scan responses may be unavailable.
Classic Bluetooth, 5 GHz Wi-Fi, silent/sleeping radios and arbitrary non-Wi-Fi
2.4 GHz protocols are not discoverable with this firmware. The ESP32 has one
shared radio, so ALL time-slices Wi-Fi and BLE instead of claiming simultaneous
full coverage. Channel hopping also misses traffic while tuned elsewhere.

The AP picker can join a selected WLAN for local ARP/ICMP discovery as described
below. There is no port sweep, deauthentication, attack-frame injection,
BLE connection/advertising or data upload. The Wi-Fi driver uses RAM for its configuration. The optional microSD card
keeps AP observations, LAN discoveries and successful manual WPA2 logins. Touch
calibration is saved in NVS.

## Select an access point and scan its LAN

1. Tap the header cycle icon from BLE mode to open **WLAN / APs**. Use **Refresh**
   to repeat the passive 2.4 GHz scan. Named APs are listed by signal with channel,
   security and BSSID. The picker shows up to 24 APs and keeps duplicate SSIDs
   separate by BSSID.
2. Tap the AP. For protected Personal Wi-Fi, enter the passkey using **abc**,
   **ABC**, **123**, **#+=**, **Space** and **Del**. **Show/Hide** controls masking.
   The editor clears the passkey when the attempt ends. A successful WPA2
   login is saved on the microSD card when available. Open APs use a
   confirmation screen.
3. Tap **Connect**. The screen shows association and DHCP progress. **Cancel**
   returns to the picker. A failure shows the reason and offers **Retry** or
   **AP List**. Retry prompts for the passkey again. WPA3 support requires
   separate hardware validation. Use an open or WPA2-Personal AP for initial tests.
4. Once connected, the **LAN** view shows the local IPv4 address/prefix, the
   DHCP gateway, real ARP/ICMP reply pulses, host count and scan progress.
   **Pause/Scan** controls probing while keeping Wi-Fi connected. **Rescan**
   starts a new pass. **Map/List** changes the view, and the arrows page
   through hosts. Tap a discovered host for IP, discovery method, latency and
   a live 60-second trace. **Disconnect** returns to the picker.

The WLAN workflow reserves the radio and pins an established connection to the
selected BSSID. Background WLAN jobs and Auto/Demo navigation are suspended
until the picker is closed.
The picker’s **AUTO ON/OFF** button controls background WLAN jobs in ALL
mode. Automatic visits require a saved WPA2 login for the selected BSSID.
Use the AP picker for a manual visit to an open network. WLAN/BLE-only
listening and RF tracking take priority over background LAN discovery.

Local discovery sends one ICMP echo per candidate at roughly 80 ms intervals.
Candidates are confined to the DHCP subnet, excluding the board's own address
and normal network/broadcast endpoints. Small subnets are scanned fully; larger
than /24 subnets use the board's local /24-sized window, capped at 254 candidates.
The UI labels this bounded window. IPv6 discovery is not implemented.

ARP records are read only from the station interface, on the lwIP TCP/IP thread.
Each pass clears old neighbor state before probing, so a new pass does not turn
stale entries into fresh discoveries. ICMP replies must match source IP, checksum,
identifier, sequence, session marker and an outstanding probe. ARP-only records
are labeled separately from proven echo replies. A quiet/filtered host may not
appear, and client isolation can restrict discovery to the router. Another pass
starts 60 seconds after completion, or when RESCAN is pressed.

Tap a LAN host or a background NET triangle/list row to open host tracking. It shows
IP, association name, last ARP/ping observation, ICMP latency, best latency and a
60-second latency trace with missing-sample gaps. **PING** requests a probe,
**RESCAN** repeats local discovery, and **PAUSE/RESUME** pauses/resumes application
traffic. Selected hosts are probed about once per second. Host association with
an address is scoped to the current network session; a link/session change does
not silently treat the same IP on a different network as the same device.

### TCP port scan

Open **TOOLS → PORT SCAN** on the radar and pick a discovered host, or tap
**PORTS** in a host's LAN or radar details. For a cached host, **QUICK** or
**FULL** reconnects to its access point using the saved WLAN login and waits for
a fresh sighting before scanning. Use **WLAN LOGIN** if you need to enter the
Wi-Fi key, then select the host from the LAN screen.

- **QUICK** checks common TCP ports and ends there. **FULL** checks those ports
  first, then covers the rest of **1–65,535**. Full scans can take many minutes,
  especially when the host drops connection attempts.
- Open ports appear during the scan. Use the arrows to browse results. **STOP**
  keeps partial results visible. **BACK** ends the scan and closes the results.
- Wiredo checks for HTTP, FTP, Telnet, SMB, TLS, SSH, SMTP, VNC, and RTSP,
  including on custom ports. **OPEN** means a TCP connection succeeded.
  A **Typical** label describes the port's usual assignment. On raw printer
  ports 9100–9107, service detection listens for a banner without sending probes.
- Enter the displayed `http://IP:port/` address in a browser to try a detected
  HTTP endpoint. **TLS / HTTPS?** means the server responded to a TLS hello.
  The `https://IP:port/` address is a candidate for a web interface.
- A mounted SD card saves each scan to a unique CSV. Individual scans use a
  hostname, MAC address, or IP in names such as `ports-router-7FC21EB8-00000001.csv`.
  Inventory scans use the WLAN name. If an identifier is unavailable, the file
  uses the board's uptime timestamp. The screen shows the filename after saving.

**LAN INVENTORY** in Tools, or **SCAN ALL** in the LAN view, runs a Quick scan
on each host discovered in the current WLAN discovery pass. It shows hosts
checked, total open ports, and the five latest findings. **STOP** saves the
findings already collected and records the scan as stopped. Use the individual
host's **PORTS → FULL** for all TCP ports on that host.

### LAN host identity

Discovered IPv4 hosts get a best-effort reverse DNS lookup. The board queries a
configured DNS server on the local subnet, then tries multicast DNS if needed.
Names depend on what the network and devices publish. [DNS PTR format](https://www.rfc-editor.org/rfc/rfc1035.html) · [Multicast DNS](https://www.rfc-editor.org/rfc/rfc6762.html#section-6.7)

The LAN map and list show a hostname when available, otherwise an IEEE
MAC-prefix vendor label if the host responded to ARP and the prefix is known.
The list and details keep the IP visible, and details show the observed MAC.
A vendor label identifies the prefix registrant. Locally administered MACs are
shown without vendor attribution. [IEEE public registries](https://standards.ieee.org/products-programs/regauth/)

The 57,472-prefix vendor table is stored in flash and works offline. To rebuild
it, run `python3 tools/build_vendor_table.py /path/to/ieee-csvs` with
`oui.csv`, `mam.csv`, `oui36.csv` and `iab.csv`. The bundled snapshot was
generated from `ieee-data` version `20260625`.

### Camera checks and snapshots

From the connected **LAN** screen, tap **CAM** to discover ONVIF video devices,
UPnP security-camera advertisements and advertised RTSP services. The list
labels the evidence for each IP. OUI matches from manufacturers such as
TP-Link and Hikvision appear as vendor hints. LAN hostnames beginning with
`C200` appear as **C200 hostname** during manual and scheduled visits. For a
Tapo C200, TP-Link documents RTSP/ONVIF with a dedicated Camera Account set
up in the Tapo app.
[ONVIF device discovery](https://www.onvif.org/wp-content/uploads/2017/01/ONVIF_Profile_-S_Specification_v1-1-1.pdf) · [UPnP camera profile](https://upnp.org/specs/ha/UPnP-ha-DigitalSecurityCamera-v1-Device.pdf) · [TP-Link camera support](https://www.tp-link.com/us/support/faq/4465/)

The ALL radar retains up to 12 recently observed camera markers keyed by AP BSSID
and camera IP. An amber outline identifies a detected or enrolled camera. A
filled green symbol identifies a retrieved JPEG. A failed check restores the
outline. Markers fade for ten minutes and **CLEAR** resets them. The LAN map
uses the same glyphs on matching hosts.

The radar camera screen opens the latest archived JPEG for that camera IP and AP
BSSID. **REFRESH SNAPSHOT** uses the saved WPA2 login and the matching enrolled
snapshot URL. The device briefly reconnects to that AP, requests one JPEG,
and returns to RF listening when you go back. **BACK** also cancels an in-progress
refresh. Unenrolled cameras still show their discovery details.

Tap an enrolled camera row to run its saved snapshot check immediately.
For a new camera, tap its row to prefill the IP, or use **Enter URL**.
A preview checks one explicit `http://IPv4[:port]/path` endpoint on the LAN.
A snapshot can come from a camera or its authorized NVR. Preview supports
baseline JPEG images up to 24 KiB. RTSP and ONVIF are discovery inputs here;
snapshot success reflects a completed HTTP JPEG download.

On the URL screen, **PRESETS** fills a documented Axis VAPIX, Hikvision ISAPI,
or Frigate NVR path for the local camera or NVR address already in the field.
Review the address and path, then tap **FETCH JPEG**. For Frigate, replace
`camera_name` with your configured camera name. Endpoints that require a camera
login need a compatible JPEG endpoint on a local NVR or relay. For the Tapo
C200, TP-Link documents RTSP and ONVIF access with a dedicated Camera Account.
[Axis snapshot API](https://developer.axis.com/vapix/network-video/video-streaming/#jpeg-image-snapshot) ·
[Hikvision snapshot guide](https://www.hikvision.com/content/dam/hikvision/ca/how-to-document1/network-cameras/How-to-Get-IPC-MJPEG-Stream-via-HTTP-Commands.pdf) ·
[Frigate latest-frame API](https://docs.frigate.video/integrations/api/latest-frame-camera-name-latest-extension-get/) ·
[TP-Link camera access](https://www.tp-link.com/us/support/faq/2680/)

On a FAT32 card, populate `camera-checks.csv` with the AP BSSID, a short label,
and the known local snapshot URL. The firmware loads up to eight entries.
Labels use letters, digits, hyphens and underscores and can be 16 characters.
Power the board off to remove and edit the card.

```csv
bssid,label,snapshot_url
02:12:34:56:78:9A,garage,http://192.168.1.50/your-snapshot.jpg
```

If a local NVR supplies the JPEG, put the physical camera IP before the URL
to keep its radar marker and check history associated with the camera.

```csv
bssid,label,camera_ip,snapshot_url
02:12:34:56:78:9A,garage,192.168.1.50,http://192.168.1.20/garage.jpg
```

With **AUTO ON** in ALL mode, each scheduled visit to a saved WPA2 network runs
the local LAN pass, discovers advertised camera services, then checks the
camera URLs configured for that BSSID. The board checks one endpoint at a time
and disconnects after the visit. Serial status reports discovery rounds, C200
hostname matches, enrolled endpoints, completed checks and JPEG results.

- `cameras-found.csv` lists advertised and configured camera candidates with
  their discovery sources.
- `camera-check-log.csv` records manual and scheduled checks, HTTP status, and
  each successful image's relative filename. JPEGs are written under `cameras/`.
- **DIAG → SNAPS** shows the saved count and the four latest logged snapshots.
  Tap an entry to see its JPEG. The history reloads from the card after reboot.

### FAT32 microSD inventory and saved logins

The onboard slot on the GPIO27-backlight board uses VSPI. Insert an existing
FAT32 card and boot. **DIAG** shows card state, written AP and LAN rows, loaded
logins and queue drops. Card I/O runs in a separate task. [LCDWIKI pin table](https://www.lcdwiki.com/res/E32R32P/3.2inch_ESP32-32E_Demo_Instructions.pdf)

- `wifi-networks.csv` holds Wi-Fi AP observations from advertisements and
  scans. It keeps distinct BSSIDs, includes hidden APs when detected, and
  records channel, first observed RSSI, boot ID and milliseconds since boot.
  The display-friendly SSID column escapes spreadsheet formulas. Use
  `ssid_hex` for the exact bytes. A bounded deduplication cache suppresses
  repeated observations during a boot.
- `lan-hosts.csv` holds ARP/ICMP discoveries from manually selected and
  saved-network LAN passes. Rows include the AP BSSID, network session, host
  IP and observed MAC when available.
- `wifi-logins.csv` stores WPA2 passkeys **in plain text**. A successful manual
  WPA2-capable connection adds or updates its BSSID entry after DHCP.
  Power the board off to take the card out and edit this file in a text
  editor. Use the BSSID column from `wifi-networks.csv`. The last valid row
  for a BSSID wins. To remove a saved login, delete all its rows before
  restarting. The firmware loads up to 16 BSSIDs.

Example format with a placeholder key:

```csv
bssid,passkey
02:12:34:56:78:9A,"Replace with your Wi-Fi passkey"
```

With **AUTO ON**, the ALL radar periodically checks for visible saved WPA2
BSSIDs. Each job connects, runs an ARP/ICMP pass in the assigned local subnet,
then disconnects. Attempts for a BSSID are at least five minutes apart.
The AP picker and manually selected connections take priority.

## Build, flash and recovery

Run the build and packaging commands below to generate the two images locally.

- `firmware/Wiredo-2.16-app.bin`: **normal upgrade**, flash at **0x10000** to preserve
  the installed bootloader/partition table and saved calibration.
- `firmware/Wiredo-2.16.bin`: merged image for a full install, flash at **0x0**.
  This also replaces the NVS region, so touch calibration must be repeated.
- `firmware/SHA256SUMS`: checksums of both current images.
Keep a private copy of your board's original firmware and settings for
recovery.

Install tools without changing system packages:

```bash
pip3 install --target .tools -r requirements-tools.txt
```

Normal upgrade of this board (already using the huge_app partition layout):

```bash
PYTHONPATH=.tools python3 -m esptool --chip esp32 --port /dev/ttyUSB0 --baud 460800 write-flash 0x10000 firmware/Wiredo-2.16-app.bin
```

Full install:

```bash
PYTHONPATH=.tools python3 -m esptool --chip esp32 --port /dev/ttyUSB0 --baud 460800 write-flash 0x0 firmware/Wiredo-2.16.bin
```

Linux serial access, for the current USB connection if needed:

```bash
sudo setfacl -m u:"$(id -un)":rw /dev/ttyUSB0
```

## Build and inspect

```bash
PYTHONPATH=.tools python3 -m platformio run
PYTHONPATH=.tools python3 tools/package.py
```

Pinned compiler/framework and libraries are configured in `platformio.ini`.
Dependencies/cache live in `.pio-core/` and `.pio/`. `tools/package.py` regenerates
both images and checksums. A native parser test covers client/AP transmitters,
control-frame address rules, malformed tags, truncation and randomized inputs:

```bash
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/test_frame_parser.cpp -o /tmp/wiredo-parser-test
ASAN_OPTIONS=detect_leaks=0 /tmp/wiredo-parser-test
# Signal tracking state and stale-data behavior:
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/test_tracker.cpp -o /tmp/wiredo-tracker-test
ASAN_OPTIONS=detect_leaks=0 /tmp/wiredo-tracker-test
# Explicit mode selection and logo taps:
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/test_demo.cpp -o /tmp/wiredo-demo-test
ASAN_OPTIONS=detect_leaks=0 /tmp/wiredo-demo-test
# Port ordering, service detection, socket cleanup and session changes:
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/test_port_scan.cpp src/port_scan.cpp src/port_scan_protocol.cpp \
  -Wl,--wrap=socket,--wrap=fcntl,--wrap=bind,--wrap=connect,--wrap=select,--wrap=getsockopt,--wrap=send,--wrap=recv,--wrap=close -o /tmp/wiredo-port-test
ASAN_OPTIONS=detect_leaks=0 /tmp/wiredo-port-test
# Local subnet bounds and ICMP reply validation:
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/test_subnet.cpp -o /tmp/wiredo-subnet-test
ASAN_OPTIONS=detect_leaks=0 /tmp/wiredo-subnet-test
# WLAN passkey validation and clearing:
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/test_wlan_passkey.cpp -o /tmp/wiredo-passkey-test
ASAN_OPTIONS=detect_leaks=0 /tmp/wiredo-passkey-test
# Reverse DNS response validation and embedded vendor data:
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/test_host_identity.cpp src/reverse_dns.cpp src/mac_vendor.cpp -o /tmp/wiredo-identity-test
ASAN_OPTIONS=detect_leaks=0 /tmp/wiredo-identity-test
# Camera URL scope, ONVIF response parsing and JPEG response limits:
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/test_camera_protocol.cpp src/camera_protocol.cpp src/camera_image.cpp src/reverse_dns.cpp -o /tmp/wiredo-camera-test
ASAN_OPTIONS=detect_leaks=0 /tmp/wiredo-camera-test
# SD record formatting, login round trips and scheduling cooldown:
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/test_sd_records.cpp src/sd_records.cpp src/camera_protocol.cpp -o /tmp/wiredo-sd-test
ASAN_OPTIONS=detect_leaks=0 /tmp/wiredo-sd-test
```

Serial monitor: **115200 baud**. Commands: `a` ALL, `w` WLAN, `b` BLE,
`p` hold/resume, `r` clear contacts, `c` recalibrate, `d` log status,
`l` test red/blue LED flashes, `n` cycle modes, `v` dump the actual tiled 16-bit screen framebuffer.
Tracking/debug commands: `t` strongest recent Wi-Fi target, `u` strongest recent
BLE target, `h` hunt, `z` zero, `g` diagnostics, `x` back to radar.
Demo/debug commands: `m` cycle Manual/Auto/Demo, `j` toggle operator demo directly, `k` return to Manual.
Network commands: `f` AP picker, `s` NET rescan, `e` saved-network visits enable/disable,
`y` select a recent NET host.
Read-only `d`/`v` commands preserve the operating mode. Framebuffer capture is
disabled on passkey and camera screens.
Periodic logs contain counts, channel, callback drops, radio errors and heap;
they do not print discovered names or addresses.

`tools/capture_screen.py screen.png` captures the real device framebuffer. It
requires pyserial and Pillow on PYTHONPATH; closing/opening USB serial can reset
the board. Do not run it while another monitor owns the port.

`tools/check_radio.py` runs the hardware HOLD/resume and radio-switching smoke
test. It requires nearby transmitting Wi-Fi and BLE devices, briefly controls
the screen's listening modes, and leaves the radar in ALL mode.

`tools/check_tracking.py` checks Wi-Fi/BLE target selection, hold, hunt completion
and scan restoration, and captures diagnostics and tracker screens. It requires
nearby transmitting targets and Pillow, and leaves the device on the ALL radar.

`tools/check_demo.py` verifies that Manual stays selected beyond one minute, then
explicitly cycles Manual/Auto/Demo/Manual on the board. Native `tests/test_demo.cpp`
covers indefinite Manual mode, automatic sequences and logo tap handling.

`tools/check_network.py` checks association and basic LAN discovery on a saved
WPA2 test network. Enable scheduled visits and save a login for your test AP
before running it. The tool reports when a test connection is unavailable.

## Hardware pinout

| Peripheral | GPIO wiring on E32R32P |
| --- | --- |
| ST7789 LCD | HSPI SCK 14, MOSI 13, MISO 12, CS 15, DC 2, reset tied to EN |
| Backlight | 27, active high |
| XPT2046 touch | Shared HSPI bus, CS 33, IRQ 36 |
| microSD | VSPI SCK 18, MOSI 23, MISO 19, CS 5 |
| RGB LED | Red 22, green 16, blue 17, active low |
| Buttons | BOOT 0, RESET EN |

The alternate ST7789 profile uses backlight 21 and dedicated touch SPI on
SCK 25, MOSI 32, and MISO 39, with the same touch CS and IRQ. The firmware
enables its SD logging on the tested GPIO27 profile.

The UI renders the 320×240 landscape screen using five 320×48 RGB565 tiles.
This provides 16-bit gradients and fades with a 30 KiB pixel buffer. All five
tiles transfer in full on screen changes. On the radar, the body transfers
every frame, while the header and footer refresh less often.

[Manufacturer pin assignment](https://www.lcdwiki.com/3.2inch_ESP32-32E_Display#ESP32_Pin_Assignment) · [Espressif Wi-Fi API reference](https://docs.espressif.com/projects/esp-idf/en/v4.4.8/esp32/api-guides/wifi.html#wi-fi-sniffer-mode)
