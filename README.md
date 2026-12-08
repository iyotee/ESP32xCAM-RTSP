<div align="center">

# ESP32xCAM-RTSP

**Standards-compliant, multi-client RTSP & MJPEG streaming firmware for ESP32 camera boards**

[![CI](https://github.com/iyotee/ESP32xCAM-RTSP/actions/workflows/ci.yml/badge.svg)](https://github.com/iyotee/ESP32xCAM-RTSP/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![PlatformIO](https://img.shields.io/badge/PlatformIO-espressif32%408.0.0-orange.svg?logo=platformio)](https://platformio.org/)
[![Arduino-ESP32](https://img.shields.io/badge/Arduino--ESP32-3.3.x%20%2F%20IDF%205.5-blue.svg)](https://github.com/espressif/arduino-esp32)
[![RTSP](https://img.shields.io/badge/RTSP-RFC%202326-informational.svg)](https://www.rfc-editor.org/rfc/rfc2326)
[![RTP/JPEG](https://img.shields.io/badge/RTP%2FJPEG-RFC%202435-informational.svg)](https://www.rfc-editor.org/rfc/rfc2435)
[![FFmpeg](https://img.shields.io/badge/FFmpeg-zero%20warnings-success.svg?logo=ffmpeg)](https://ffmpeg.org/)

One camera, many viewers: a single capture pipeline shared by every RTSP and HTTP client,<br>
with RFC-exact RTP/JPEG packetization that FFmpeg decodes without a single warning.

[Quick start](#-quick-start) •
[Features](#-features) •
[Clients & integrations](#-clients--integrations) •
[Architecture](#-architecture) •
[Configuration](#%EF%B8%8F-configuration) •
[Troubleshooting](#-troubleshooting)

</div>

---

## Table of contents

- [Web UI](#-web-ui)
- [Why ESP32xCAM-RTSP](#-why-esp32xcam-rtsp)
- [Features](#-features)
- [Supported hardware](#-supported-hardware)
- [Quick start](#-quick-start)
- [Endpoints](#-endpoints)
- [Clients & integrations](#-clients--integrations)
- [Configuration](#%EF%B8%8F-configuration)
- [OTA firmware updates](#-ota-firmware-updates)
- [Architecture](#-architecture)
- [Protocol compliance](#-protocol-compliance)
- [Performance](#-performance)
- [Testing & validation](#-testing--validation)
- [Troubleshooting](#-troubleshooting)
- [Security considerations](#-security-considerations)
- [Migrating from ESP32CAM-RTSP-Multi](#-migrating-from-esp32cam-rtsp-multi)
- [Roadmap](#-roadmap)
- [Contributing](#-contributing)
- [License](#-license)

---

## 📸 Web UI

The built-in page combines the live MJPEG preview, telemetry, PTZ pad, sensor
controls (flip/mirror, exposure, white balance, effects) and administration —
all without any external dependency:

<p align="center">
  <img src="docs/ui-main.png" alt="ESP32xCAM-RTSP web UI" width="900">
</p>

A live CLI console streams the on-device log buffer directly inside the page:

<p align="center">
  <img src="docs/ui-logview.png" alt="ESP32xCAM-RTSP log console" width="900">
</p>

---

## 💡 Why ESP32xCAM-RTSP

ESP32xCAM-RTSP is a ground-up rewrite of
[ESP32CAM-RTSP-Multi](https://github.com/iyotee/ESP32CAM-RTSP-Multi). The previous
firmware worked "well enough" in a browser, but serious RTSP consumers (FFmpeg,
media servers, NVRs) flooded their logs with:

```text
[mjpeg @ 000002311e172100] overread 8
[mjpeg @ 000002311e172100] overread 8
[mjpeg @ 000002311e172100] overread 8
```

**Root cause:** the old firmware placed the *entire JPEG file* (SOI, APP0, DQT, DHT,
SOF, SOS…) in the RTP payload. [RFC 2435](https://www.rfc-editor.org/rfc/rfc2435)
receivers rebuild those headers themselves and expect **only the entropy-coded scan
data**. FFmpeg therefore decoded "its own headers + a second complete JPEG" and
reported `overread 8` on every single frame.

ESP32xCAM-RTSP parses and validates every frame and transmits exactly what the RFC
specifies. Compared on the same board:

| | ESP32CAM-RTSP-Multi | **ESP32xCAM-RTSP** |
|---|---|---|
| FFmpeg warnings | `overread 8` on every frame | **none** |
| RTP payload | full JPEG file (non-compliant) | **scan data only (RFC 2435)** |
| Quantization tables | implied by a fixed Q factor | **sent in-band (Q = 255), exact** |
| Captures with N clients | N captures (fps ÷ N) | **1 shared capture** |
| HTTP viewer impact on RTSP | blocks every RTSP client | **none (non-blocking)** |
| Partial TCP write | headers re-sent → corrupt stream | **resumed byte-exact** |
| Slow / frozen client | slows everyone down | **skips frames, then disconnected** |
| Incoming RTCP over TCP | parsed as RTSP text | **correctly framed and discarded** |
| SDP | invented attributes, hard-coded values | **minimal and exact** |
| OTA | open to the whole LAN | **HTTP Basic auth + rollback guard** |
| Automated tests | none | **41 host unit tests, FFmpeg loopback, live check, CI** |

---

## ✨ Features

### Streaming
- **RTSP 1.0 server** (RFC 2326): `OPTIONS`, `DESCRIBE`, `SETUP`, `PLAY`, `PAUSE`,
  `TEARDOWN`, `GET_PARAMETER` (keep-alive).
- **RTP/JPEG payload** (RFC 2435) with in-band quantization tables, automatic type
  (4:2:2 → 0, 4:2:0 → 1), restart-marker header when DRI is present, marker bit on
  the last packet of each frame.
- **Two transports**, chosen by the client: RTP over TCP (interleaved,
  RFC 2326 §10.12) and RTP over UDP unicast.
- **RTCP Sender Reports + SDES CNAME** (RFC 3550) every 5 s.
- **Real capture timestamps**: the 90 kHz RTP clock is derived from the sensor VSYNC
  time, not from the send time. Random SSRC, sequence number and timestamp origin.
- **HTTP MJPEG** (`multipart/x-mixed-replace`) for browsers and simple integrations,
  plus a **single-frame snapshot** endpoint.

### Multi-client by design
- **One capture, N consumers**: the `FrameHub` grabs at most one frame per period,
  only while someone is watching, and shares it with every client through
  reference-counted PSRAM slots.
- **Zero-copy fan-out**: HTTP clients stream JPEG bytes straight from the shared slot.
- **Latest-frame semantics**: a slow client always receives the newest frame and
  skips the ones it could not send, so latency never accumulates.
- **Stall protection**: a client that accepts no data for 1.5 s is disconnected; it
  can never slow down the others.
- Up to **4 RTSP sessions + 4 HTTP viewers** at the same time.

### Robustness
- **Decoupled capture + event-driven `select()` network loop**: a dedicated FreeRTOS `cam_cap` task grabs frames under a critical-section mux (`portMUX_TYPE`) with atomic slot refcounts, while non-blocking sockets wake on `lwIP select()` with no per-client tasks.
- **Strict JPEG validation** before transmission: truncated frames, progressive JPEGs,
  non-standard Huffman tables, unsupported sampling or dimensions are rejected with an
  explicit log line instead of producing corrupt video.
- **Bounded, incremental RTSP parser**: fragmented or pipelined requests, interleaved
  `$` frames from the client, oversized requests (`413`) and garbage (`400`) are all
  handled safely.
- **Event-driven WiFi** with automatic reconnection, plus a watchdog that restarts the
  association every 30 s while the link stays down, and the board after 5 minutes.
- **Loop watchdog**: a main loop stuck for 15 s reboots the board. `/status` counts
  these restarts (`sys.crashRestarts`, `sys.wifiRestarts`) across power cycles.
- **Camera auto-recovery**: initialization is retried every 5 s on failure.

### Operations
- **Authenticated OTA** over HTTP (port 3232), usable from `curl` or a browser.
- **Rollback guard**: a newly flashed image is confirmed only once WiFi and camera
  are up (effective when the bootloader supports rollback).
- **Periodic health log**: fps, frame size, sessions, rejected frames, free heap and
  PSRAM, RSSI.
- **Status page** on `http://<ip>/` with a live preview.
- **Continuous integration**: GitHub Actions builds the firmware, checks the OTA slot
  size and runs the unit tests on every push.

### ONVIF & PTZ
- **WS-Discovery** (UDP multicast `3702`) and **ONVIF SOAP** (`POST /onvif/`): Device
  service, Media service (`GetProfiles`, `GetStreamUri`, `GetSnapshotUri`, video
  source/encoder configurations) and PTZ service (`AbsoluteMove`, `RelativeMove`,
  `ContinuousMove`, `Stop`, `GotoHomePosition`, `SetHomePosition`, NVS-persisted presets).
- **Dual hobby servos via LEDC PWM** (timer 1, 50 Hz, 500–2400 µs): pan/tilt control from
  the web UI, HTTP `/ptz` API, or ONVIF NVRs. Default AI-Thinker pins are **GPIO 14/15**
  (avoiding the GPIO 12 MTDI strapping conflict).

---

## 🔌 Supported hardware

The firmware is multi-board: `include/board_pins.h` selects the camera pinout
(and the flash/PTZ pins when the board has them) at compile time with
`-DCAMERA_MODEL_*`. Each PlatformIO environment below already sets the right
profile.

| Environment | Board | Sensor | Status |
|---|---|---|---|
| `esp32cam` | **AI-Thinker ESP32-CAM** | OV2640 | ✅ Supported, validated on hardware |
| `esp32s3cam` / `esp32s3cam-8mb` | Generic ESP32-S3 CAM (40-pin header, 16 MB / 8 MB flash) | OV2640 / OV3660 / OV5640 | ✅ Profile included — validate on your board |
| `freenove_esp32_s3_wroom` | Freenove ESP32-S3 WROOM | OV2640 / OV5640 | ✅ Profile included |
| `seeed_xiao_esp32s3_sense` | Seeed XIAO ESP32S3 Sense | OV2640 | ✅ Profile included |
| `lilygo_t_camera_s3` | LilyGO T-Camera S3 | OV2640 / OV5640 | ✅ Profile included |
| `m5stack_unit_cam` | M5Stack Unit CAM | OV2640 | ✅ Profile included |
| `m5stack_unit_cams3` | M5Stack Unit CamS3 | OV5640 | ✅ Profile included |
| `esp32s3_cam_lcd` | ESP32-S3 CAM LCD (Maple Eye) | OV2640 | ✅ Profile included |
| `adafruit_pycamera_s3` | Adafruit PyCamera S3 / MEMENTO | OV5640 | ✅ Profile included |
| `dfrobot_romeo_esp32s3` / `dfrobot_firebeetle2_esp32s3` | DFRobot Romeo / FireBeetle2 ESP32-S3 | OV2640 | ✅ Profile included |
| Other `CAMERA_MODEL_*` profiles | WROVER-KIT, ESP-EYE, M5Stack variants, TTGO T-Journal, XIAO, ESP32-S2 CAM… | OV2640 / OV3660 / OV5640 | ✅ Profiles in `board_pins.h` — add an env or `-D` flag |
| ESP32-C3 / ESP32-C6 | — | — | ❌ No camera interface |

**Requirements**

- **4 MB flash** minimum with the OTA layout of [`partitions_ota.csv`](partitions_ota.csv)
  (two 1.25 MB application slots). Larger flashes (8/16 MB) reuse the same table.
- **PSRAM is recommended but not mandatory.** With PSRAM the camera streams at
  `kFrameSize` (SVGA) with driver double-buffering; without PSRAM the firmware
  falls back to QVGA in internal RAM automatically.
- A **stable 5 V / ≥ 1 A power supply**. Most "random reboot" or "camera init failed"
  reports on ESP32-CAM boards are power problems.
- A **2.4 GHz** WiFi network (the ESP32 has no 5 GHz radio).
- For the very first flash: a USB-to-serial adapter (FTDI, CH340, CP2102) or an
  ESP32-CAM-MB programmer board (ESP32 classic), or the board's own USB port
  (ESP32-S3 native USB / UART0).

---

## 🚀 Quick start

### 1. Prerequisites

- [PlatformIO](https://platformio.org/) — either the VS Code extension or PlatformIO
  Core (`pip install platformio`).
- Git.

### 2. Clone and configure

```bash
git clone https://github.com/iyotee/ESP32xCAM-RTSP.git
cd ESP32xCAM-RTSP
cp include/secrets.h.example include/secrets.h
```

Edit `include/secrets.h` (it is ignored by git):

```cpp
#define WIFI_SSID     "your-ssid"
#define WIFI_PASSWORD "your-wifi-password"

#define OTA_USERNAME  "admin"
#define OTA_PASSWORD  "a-long-random-password"
```

### 3. Build and flash over USB (first time)

Pick the environment that matches your board (see [Supported hardware](#-supported-hardware)):

```bash
pio run -e esp32cam -t upload        # AI-Thinker ESP32-CAM
pio run -e esp32s3cam -t upload      # generic ESP32-S3 CAM, 16 MB flash
pio run -e esp32s3cam-8mb -t upload  # generic ESP32-S3 CAM, 8 MB flash
pio run -e <other-env> -t upload     # any other supported board
pio device monitor
```

For an AI-Thinker board without USB, wire the adapter (5 V, GND, U0R ← TX, U0T →
RX), connect **GPIO0 to GND**, reset the board, upload, then remove the jumper and
press reset. Most ESP32-S3 boards flash directly over their USB port.

The serial log shows the board profile, sensor and address:

```text
[I] ESP32xCAM-RTSP/2.0 starting, reset reason 1
[I] WiFi connected, IP 192.168.1.173, RSSI -58 dBm
[I] camera ready: OV2640 (PSRAM), board AI-Thinker ESP32-CAM, framesize 11, quality 10
[I] ready: rtsp://192.168.1.173:8554/live/ch00_0  http://192.168.1.173/mjpeg
```

### 4. Watch the stream

```bash
ffplay -rtsp_transport tcp rtsp://192.168.1.173:8554/live/ch00_0
```

or open `http://192.168.1.173/` in a browser — see the [web UI screenshots](#-web-ui) above.

All later updates can be done [over the air](#-ota-firmware-updates).

---

## 🌐 Endpoints

| Service | URL / port | Notes |
|---|---|---|
| RTSP stream | `rtsp://<ip>:8554/live/ch00_0` | TCP interleaved or UDP; track control `track1`. The former `/stream=0` path is still accepted |
| RTP / RTCP (UDP mode) | server ports `6970` / `6971` | shared by all UDP sessions |
| HTTP MJPEG | `http://<ip>/mjpeg` | `multipart/x-mixed-replace`, CORS enabled |
| Snapshot | `http://<ip>/jpg` | one JPEG, `Content-Length` set |
| Status page | `http://<ip>/` | live preview, PTZ, settings (gzip-compressed PROGMEM UI) |
| Log console | `http://<ip>/logview` | standalone live log console (gzip-compressed UI) |
| Log feed | `GET http://<ip>/logs[?since=N\|clear=1]` | ring buffer of captured `ESP_LOG` / `log_*` output |
| PTZ control | `GET http://<ip>/ptz?pan=N&tilt=N` | also `panvel` / `tiltvel` continuous move, or `GET /ptz/home` |
| Flashlight | `GET http://<ip>/flashlight[?on=0\|1]` | LED state / toggle |
| Snapshots | `GET http://<ip>/snap`, `/files`, `/file?name=x.jpg[&del=1]` | capture to SPIFFS, list, download or delete |
| Settings | `GET http://<ip>/settings` | JSON (`?export=1` full backup, `POST /settings` JSON import) |
| Settings change | `GET http://<ip>/settings?framesize=N&quality=N&authhttp=0\|1&user=..&pass=..` | applied live, persisted in NVS |
| Status | `GET http://<ip>/status` | camera, frame counters, heap (current and minimum), WiFi, PTZ, `build` |
| ONVIF SOAP | `POST http://<ip>:80/onvif/` | Device + Media + PTZ services (`WS-Discovery` on UDP `3702`) |
| OTA upload page | `http://<ip>:3232/` | HTTP Basic auth (non-blocking socket server, no `WebServer` overhead) |
| OTA upload endpoint | `POST http://<ip>:3232/upload` | multipart field `firmware` |
| OTA rollback | `POST http://<ip>:3232/rollback` | boots the image replaced by the last update |

Each camera registers its own DHCP and mDNS name, **`esp32xcam-xxxx`** (last two
bytes of its MAC address), so several cameras can share a network:
`http://esp32xcam-xxxx.local/`. The name is shown in the web page's top bar.

### Runtime settings (web UI or `/settings`)

- **Resolution & JPEG quality** can be changed without reflashing: QVGA → UXGA
  (limited to QVGA on boards without PSRAM). Persisted in NVS.
- **Web protection** (`authhttp=1`, legacy `auth=1`): the web page, MJPEG
  stream and `/settings` API require **Basic** authentication — credentials set
  from the *Sécurité* card of the web page or `user=`/`pass=` on `/settings`.
  An empty user falls back to `admin`. `POST /onvif/` stays open for NVR
  clients. **RTSP itself is served without authentication** — any RTSP client
  can connect directly; protect the network instead (VLAN, firewall, reverse
  proxy). If you get locked out of the web UI, `GET /settings?authreset=1`
  disables authentication without touching any other setting (`?factory=1`
  does a full reset). Both work without credentials only when they are the
  sole query parameter. Note this authenticates access only — RTSP has no
  practical TLS mode, so the video remains readable on the local network.
- **TCP send buffer** (`tcpbuf=N`, bytes, `0` = off): the prebuilt Arduino lwIP
  allows only 5744 unacknowledged bytes per connection, so a video stream over
  TCP stalls whenever WiFi latency rises. `tcpbuf` grants video connections that
  much extra send buffer (2048–17232), only while more than 64 KB of internal
  heap is free: one connection at a time on the classic ESP32, where that data
  sits in internal RAM, so the extra is only used while that connection is the
  sole video stream and 40 KB of heap stay free; two connections on the
  ESP32-S3 builds, which buffer it in PSRAM. Applies to connections opened
  afterwards.

---


## 📺 Clients & integrations

Any RTSP client that implements RFC 2435 (that is, virtually all of them) can consume
the stream. TCP transport is recommended on WiFi: it is immune to packet loss and
traverses NAT/firewalls.

<details open>
<summary><b>FFmpeg / ffplay / ffprobe</b></summary>

```bash
# Live preview
ffplay -rtsp_transport tcp -fflags nobuffer -flags low_delay rtsp://<ip>:8554/live/ch00_0

# Inspect the stream
ffprobe -rtsp_transport tcp rtsp://<ip>:8554/live/ch00_0
#   Stream #0:0: Video: mjpeg (Baseline), yuvj422p(pc, bt470bg/unknown/unknown), 800x600 [SAR 1:1 DAR 4:3], 10 fps, 25 tbr, 90k tbn

# Record without re-encoding (MJPEG in Matroska)
ffmpeg -rtsp_transport tcp -i rtsp://<ip>:8554/live/ch00_0 -c copy camera.mkv

# Transcode to H.264 HLS (e.g. for a web backend)
ffmpeg -rtsp_transport tcp -i rtsp://<ip>:8554/live/ch00_0 \
       -c:v libx264 -preset veryfast -tune zerolatency -pix_fmt yuv420p -g 20 \
       -f hls -hls_time 2 -hls_list_size 6 -hls_flags delete_segments stream.m3u8
```
</details>

<details>
<summary><b>VLC</b></summary>

*Media → Open Network Stream* → `rtsp://<ip>:8554/live/ch00_0`.
To force TCP: *Tools → Preferences → Input / Codecs → Live555 stream transport → RTP over RTSP (TCP)*,
or from the command line:

```bash
vlc --rtsp-tcp rtsp://<ip>:8554/live/ch00_0
```
</details>

<details>
<summary><b>go2rtc</b></summary>

```yaml
streams:
  esp32xcam:
    - rtsp://<ip>:8554/live/ch00_0#timeout=15
    # Optional H.264 version for WebRTC / browsers:
    - ffmpeg:esp32xcam#video=h264
```
</details>

<details>
<summary><b>Frigate</b></summary>

```yaml
go2rtc:
  streams:
    esp32xcam:
      - rtsp://<ip>:8554/live/ch00_0
      - "ffmpeg:esp32xcam#video=h264"

cameras:
  esp32xcam:
    ffmpeg:
      inputs:
        - path: rtsp://127.0.0.1:8554/esp32xcam
          input_args: preset-rtsp-restream
          roles: [detect, record]
    detect:
      width: 800
      height: 600
      fps: 5
```
</details>

<details>
<summary><b>Home Assistant</b></summary>

*Settings → Devices & services → Add integration → Generic Camera*:

| Field | Value |
|---|---|
| Still image URL | `http://<ip>/jpg` |
| Stream source URL | `rtsp://<ip>:8554/live/ch00_0` |
| RTSP transport protocol | TCP |

Or with the MJPEG integration in `configuration.yaml`:

```yaml
camera:
  - platform: mjpeg
    name: ESP32xCAM
    mjpeg_url: http://<ip>/mjpeg
    still_image_url: http://<ip>/jpg
```
</details>

<details>
<summary><b>MediaMTX (re-streaming to many viewers)</b></summary>

The ESP32 serves at most 4 RTSP sessions. To serve more viewers, put a media server in
front of it and let it pull a single session:

```yaml
paths:
  esp32xcam:
    source: rtsp://<ip>:8554/live/ch00_0
    rtspTransport: tcp
    sourceOnDemand: yes
```
</details>

<details>
<summary><b>oxrtc</b> — Rust media gateway (RTSP in, WebRTC/RTSP out)</summary>

[oxrtc](https://github.com/iyotee/oxrtc) is a real-time media gateway written in
Rust with a go2rtc-compatible API. Add the camera as an RTSP source and it
holds **one** camera session while serving WebRTC (WHEP) or RTSP to every
viewer — well within the 4-session budget:

```yaml
streams:
  esp32xcam:
    - rtsp://<ip>:8554/live/ch00_0
```

Viewers then connect over WebRTC (`http://<oxrtc>:1984/stream.html?src=esp32xcam`)
or pull a local RTSP relay from oxrtc itself.
</details>

<details>
<summary><b>openIVR</b> — self-hosted NVR with AI detection</summary>

[openIVR](https://github.com/iyotee/openIVR) is an open-source Intelligent Video
Recorder (FastAPI + Vue 3) built on oxrtc. Add the camera by its RTSP URL —
`rtsp://<ip>:8554/live/ch00_0` — and openIVR relays it over WebRTC to the
browser, records rolling segments on detection or on demand, and runs
YOLO26/NanoDet analytics on top.
</details>

<details>
<summary><b>Browser, Node-RED, OpenCV, others</b></summary>

- **Browser**: `<img src="http://<ip>/mjpeg">`, or open `http://<ip>/`.
- **Node-RED**: `http request` node on `/jpg` for snapshots, or any RTSP/MJPEG node.
- **OpenCV (Python)**:

  ```python
  import cv2
  cap = cv2.VideoCapture("rtsp://<ip>:8554/live/ch00_0", cv2.CAP_FFMPEG)
  ok, frame = cap.read()
  ```

- **Blue Iris, Shinobi, ZoneMinder, Agent DVR, Scrypted, Homebridge (camera-ffmpeg),
  Domoticz, Jeedom, openHAB**: add a generic RTSP camera with the URL above, or an
  MJPEG camera on `/mjpeg`.
</details>

---


## ⚙️ Configuration

All settings are compile-time constants, split in two files:

| File | Content | In git |
|---|---|---|
| [`include/secrets.h`](include/secrets.h.example) | WiFi and OTA credentials, optional BSSID lock | ❌ ignored |
| [`include/config.h`](include/config.h) | camera, streaming, network and robustness settings | ✅ |
| [`include/board_pins.h`](include/board_pins.h) | camera pin map + board peripherals, per `CAMERA_MODEL_*` profile | ✅ |
| [`include/mem_caps.h`](include/mem_caps.h) | PSRAM-first allocation with internal-RAM fallback | ✅ |
| `platformio.ini` | one `[env:*]` per supported board, each setting its `CAMERA_MODEL_*` | ✅ |

### `include/secrets.h`

| Macro | Required | Description |
|---|---|---|
| `WIFI_SSID` / `WIFI_PASSWORD` | ✅ | 2.4 GHz network credentials |
| `OTA_USERNAME` / `OTA_PASSWORD` | ✅ | credentials for the OTA page and endpoint |
| `WIFI_CHANNEL` + `WIFI_BSSID` | optional | lock onto one access point in a mesh / multi-AP network, e.g. `#define WIFI_BSSID {0x00,0x11,0x22,0x33,0x44,0x55}` |

The build fails with an explicit message if `secrets.h` is missing.

### `include/config.h`

| Constant | Default | Description |
|---|---|---|
| `kHostname` | `"esp32xcam"` | DHCP / mDNS name prefix (`-xxxx` from the MAC is appended) |
| `kTcpExtraSndBuf` | `8616` | default extra TCP send buffer (`tcpbuf` setting) |
| `kLegacyRtspPath` | `"stream=0"` | former stream path, still accepted |
| `kServerName` | `"ESP32xCAM-RTSP/2.0"` | RTSP `Server:` header and status page title |
| `kFrameSize` | `FRAMESIZE_SVGA` | resolution (800×600); see the table below |
| `kJpegQuality` | `10` | sensor JPEG quality, 0–63, **lower = better and larger** |
| `kXclkHz` | `20000000` | sensor clock |
| `kFrameBufferCount` | `2` | base driver frame buffers (`Camera.cpp` uses 3 in PSRAM) |
| `kTargetFps` | `30` | target capture and stream rate |
| `kRtspPort` | `8554` | RTSP listening port |
| `kRtspPath` | `"live/ch00_0"` | stream path (`rtsp://<ip>:8554/live/ch00_0`) |
| `kMaxRtspSessions` | `4` | simultaneous RTSP sessions; extra clients get `503` |
| `kRtspSessionTimeoutS` | `60` | session timeout advertised to clients |
| `kRtpServerPort` | `6970` | UDP RTP port (RTCP = +1) |
| `kRtpMaxPayload` | `1400` | RTP payload size, fits a 1500-byte MTU |
| `kHttpPort` | `80` | HTTP port |
| `kMaxHttpClients` | `4` | simultaneous HTTP connections |
| `kPanServoPin` / `kTiltServoPin` | `board::kPanServo` / `board::kTiltServo` | PTZ servo GPIOs (`14` / `15` on AI-Thinker) |
| `kFlashPin` | `board::kFlashLed` | flashlight LED GPIO (`4` on AI-Thinker) |
| `kOtaPort` | `3232` | OTA port |
| `kSendStallTimeoutMs` | `1500` | a client that accepts no data for this long is dropped |
| `kClientIdleTimeoutMs` | `120000` | idle timeout for clients without keep-alive / RTCP |
| `kNoPsramFrameSize` / `kNoPsramJpegBufferSize` | `FRAMESIZE_QVGA` / `96 KB` | degraded capture settings used when no PSRAM is found |

### Board profiles

`board_pins.h` contains one compile-time profile per board. Each profile defines:

- the DVP/SCCB camera pins consumed by `src/Camera.cpp`;
- `board::kFlashLed`, `board::kPanServo`, `board::kTiltServo` — the optional
  flashlight LED and PTZ servo pins (`-1` disables the feature).

`config.h` copies those values into `cfg::kFlashPin`, `cfg::kPanServoPin` and
`cfg::kTiltServoPin`, so the AI-Thinker keeps its flash LED on GPIO4 and PTZ on
GPIO14/15 (avoiding the ESP32 MTDI strapping pin on GPIO12) while other boards simply
have no PTZ/flashlight. To add a new board,
add a `CAMERA_MODEL_*` branch in `board_pins.h` (copy the pinout from the board
vendor or `esp32-camera`/Arduino `camera_pins.h`) and an `[env:*]` in
`platformio.ini` with `-DCAMERA_MODEL_*`.

Some boards (e.g. Adafruit PyCamera) route the camera SCCB through an existing
I2C bus instead of dedicated SDA/SCL pins; the profile sets `kSccbI2cPort` and
`Camera.cpp` initializes `Wire` before `esp_camera_init()`.

### Choosing resolution and quality

RFC 2435 carries width and height divided by 8 in one byte each, so frames must be at
most **2040 × 2040** pixels with dimensions multiple of 8. Every OV2640 mode up to UXGA
qualifies:

| `kFrameSize` | Resolution | When to use it |
|---|---|---|
| `FRAMESIZE_QVGA` | 320×240 | many clients, weak WiFi signal |
| `FRAMESIZE_VGA` | 640×480 | motion detection, good balance |
| `FRAMESIZE_SVGA` | 800×600 | **default** |
| `FRAMESIZE_XGA` | 1024×768 | fewer clients or lower fps |
| `FRAMESIZE_HD` | 1280×720 | 16:9, fewer clients or lower fps |
| `FRAMESIZE_UXGA` | 1600×1200 | single client; the sensor delivers fewer fps |

Bandwidth ≈ *frame size × fps × number of clients*. Example measurement on an AI-Thinker board
at SVGA and 10 fps (frame size depends heavily on the scene); the firmware ships with
SVGA, `kJpegQuality = 10` and `kTargetFps = 30` and can be lowered live via `/settings`:

| `kJpegQuality` | Average frame (at 10 fps) | Per client | 2 RTSP + 1 UDP + 1 HTTP clients |
|---|---|---|---|
| 12 | ~42 KB | ~3.4 Mbit/s | WiFi saturated: 6–7 fps per client |
| 20 | ~18 KB | ~1.4 Mbit/s | 10 fps for every client |

### Sensor tuning

Picture settings (exposure, gain, white balance, mirror, flip…) are applied in
`applySensorSettings()` in [`src/Camera.cpp`](src/Camera.cpp). To flip the image of
an upside-down camera, set `s->set_vflip(s, 1)` and `s->set_hmirror(s, 1)`.

### Log level

`platformio.ini` builds with `CORE_DEBUG_LEVEL=3` (info). Use `4` for debug logs
(every RTSP request is printed) or `1` for errors only.

---

## 🔄 OTA firmware updates

After the first USB flash, updates go over WiFi. The upload is authenticated with the
credentials of `secrets.h`.

**From the command line** (recommended):

```bash
pio run -e esp32cam
curl -u admin:<OTA_PASSWORD> \
     -F "firmware=@.pio/build/esp32cam/firmware.bin" \
     http://<ip>:3232/upload
# → Update successful, rebooting
```

**From a browser**: open `http://<ip>:3232/`, log in, choose `firmware.bin`, upload.

**Going back**: `curl -u admin:<OTA_PASSWORD> -X POST http://<ip>:3232/rollback`
boots the image the last update replaced (until the next update overwrites it).

What happens during an update:

1. Credentials are checked before a single byte is written to flash (`401` otherwise).
2. Streaming stops: RTSP and HTTP clients are closed, the camera is shut down and the
   frame memory is released, so the upload has the whole CPU and RAM.
3. The image is written to the inactive OTA slot and verified.
4. The board reboots — into the new image on success, back into the current one on
   failure.
5. **Rollback guard**: the new image is marked valid only once WiFi is connected and
   the camera is running. If WiFi cannot be joined within 30 s at boot, the image
   requests a rollback. This protects you from a remote "brick" when the bootloader
   supports rollback (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`).

> [!IMPORTANT]
> OTA cannot change the partition table. Keep `partitions_ota.csv` identical to the
> one on the device and keep `firmware.bin` below **1,310,720 bytes** (the CI checks
> this). Built binaries range from ~1.15 to ~1.27 MB (`esp32cam`: ~1.23 MB).
> After editing files under `web/`, regenerate `src/webpage.h` with `python web/pack.py`.

---


## 🏗️ Architecture

### Overview

```mermaid
flowchart LR
    CAM["OV2640<br/>JPEG encoder"] -->|DMA| DRV["esp32-camera<br/>3 PSRAM buffers"]
    DRV -->|"FreeRTOS cam_cap task<br/>(demand + backpressure)"| HUB["FrameHub<br/>6 ref-counted PSRAM slots<br/>JPEG parsed once for RTSP"]
    HUB -->|"RTP/JPEG<br/>RFC 2435"| RTSP["RtspServer<br/>up to 4 sessions"]
    HUB -->|"zero-copy<br/>multipart"| HTTP["HttpMjpegServer<br/>up to 4 clients"]
    RTSP -->|"TCP interleaved"| C1["FFmpeg / oxrtc / NVR"]
    RTSP -->|"UDP 6970/6971"| C2["VLC"]
    HTTP -->|"MJPEG / ONVIF / UI"| C3["Browser / Home Assistant / ONVIF"]
    DISC["OnvifDiscovery :3702"] -.->|WS-Discovery| HTTP
    OTA["OtaServer :3232"] -.->|"pause cam_cap,<br/>free memory"| HUB
```

Capture and networking run in **two decoupled stages**:

1. a dedicated FreeRTOS `cam_cap` task grabs frames from the camera driver only when
   clients want video and a slot is free, extracts RFC 2435 scan info only when RTSP
   sessions exist, and publishes reference-counted PSRAM slots under a critical section;
2. the main loop runs WiFi supervision, PTZ servo updates, OTA, WS-Discovery, RTSP,
   and HTTP on non-blocking sockets backed by bounded `DynOutbox` / `Outbox` queues,
   then sleeps in `lwIP select()` (1–20 ms adaptive timeout, with a 20 ms continuous-burst
   yield guard for `IDLE1` and `cam_cap`).

No streaming socket call ever blocks, UDP bursts are paced (2 packets max per cycle with
350 µs spacing and 150 ms stale-frame drop), and `Outbox::isThrottled()` prevents busy
`select()` wakeups whenever heap-protection throttling reduces the TCP send budget to zero.

### Source tree

```text
ESP32xCAM-RTSP/
├── include/
│   ├── config.h              all tunables (constexpr, namespace cfg)
│   ├── secrets.h.example     template for WiFi / OTA credentials
│   ├── board_pins.h          camera pin map + board peripherals (CAMERA_MODEL_*)
│   └── mem_caps.h            PSRAM-first / internal-RAM frame allocation
├── lib/                      platform-independent, unit-tested
│   ├── rtpjpeg/
│   │   ├── JpegScan          JPEG parser, RFC 2435 validation, scan extraction
│   │   ├── HuffmanStd.h      ITU-T T.81 Annex K tables (validation reference)
│   │   ├── RtpJpegPacketizer RTP + JPEG headers, fragmentation, marker bit
│   │   └── Rtcp              RTCP Sender Report + SDES CNAME
│   ├── rtsp/
│   │   └── RtspParser        incremental bounded parser, Transport header, URI matching
│   ├── supervise/
│   │   └── LinkWatch         when to retry WiFi and when to restart
│   └── webutil/
│       ├── HttpQuery         query parameters, case-insensitive headers, recovery rule
│       ├── MultipartStream   streaming multipart/form-data parser for OTA uploads
│       └── TcpBudget         limits for the enlarged TCP send buffer
├── web/                      source HTML UI packed as gzip arrays by pack.py
│   ├── index.html            main control page
│   ├── logview.html          standalone log viewer
│   └── pack.py               generates gzip-compressed PROGMEM arrays in src/webpage.h
├── src/                      firmware (Arduino-ESP32)
│   ├── main.cpp              boot sequence, lwIP select() loop, health log
│   ├── Camera                sensor init/deinit, 3-buffer PSRAM config, image controls
│   ├── FrameHub              cam_cap FreeRTOS task, PSRAM slots, atomic ref-counting
│   ├── RtspServer            listener, PSRAM session pool, shared UDP sockets
│   ├── RtspSession           RTSP state machine, RTP over TCP/UDP, paced bursts, RTCP
│   ├── HttpMjpegServer       keep-alive HTTP/1.1, MJPEG, /snap, /logs, /settings, /onvif/
│   ├── Onvif                 ONVIF Device, Media & PTZ SOAP handlers + NVS presets
│   ├── OnvifDiscovery        WS-Discovery responder (UDP 3702)
│   ├── Ptz                   LEDC 50 Hz dual-servo driver (float continuous tracking)
│   ├── Flashlight            flash LED control
│   ├── Settings              dirty-checked NVS persistence, JSON export/import
│   ├── LogCapture            thread-safe ESP_LOG / Arduino log ring buffer
│   ├── Auth                  HTTP Basic authentication helper
│   ├── webpage.h             generated gzip PROGMEM assets (from web/)
│   ├── OtaServer             non-blocking :3232 OTA upload + rollback guard
│   ├── WifiLink              station mode, events, reconnection watchdog
│   ├── Supervisor            loop watchdog, restart counters
│   └── net/
│       ├── Socket            RAII non-blocking lwIP sockets
│       ├── TcpTuning         extra TCP send buffer for video connections
│       └── Outbox.h / .cpp   OutboxCore, fixed Outbox & PSRAM DynOutbox, stall detection
├── test/                     Unity tests run on the host (pio test -e native)
├── .github/workflows/ci.yml  build + size check + unit tests
├── partitions_ota.csv        4 MB layout with two OTA slots
└── platformio.ini            one environment per supported board + native tests
```

### Design decisions

| Decision | Rationale |
|---|---|
| **One shared capture** (`FrameHub`) | The sensor produces one stream; capturing per client divides the frame rate. |
| **Copy the JPEG out of the driver buffer** | The driver buffer goes back immediately, so the sensor never starves, and slow clients can hold a slot as long as they need. Copying ~18 KB costs far less than a stalled DMA pipeline. |
| **Reference-counted slots, latest-frame policy** | A slow client keeps its frame alive without blocking capture; when done it jumps to the newest frame instead of building up latency. |
| **Parse every JPEG once, at capture** | Validation and scan extraction are shared by all RTSP sessions. A frame that RFC 2435 cannot carry is still served over HTTP. |
| **Quantization tables in-band (Q = 255)** | The receiver uses the exact tables of each frame instead of deriving them from a quality factor; any sensor quality setting works. |
| **Keep EOI at the end of the scan** | RFC 2435 receivers tolerate trailing bytes; with it, FFmpeg never prints `EOI missing, emulating`. |
| **Capture task + event-driven `select()` loop** | Dedicated FreeRTOS `cam_cap` task fills `FrameHub` without blocking network I/O; network services use non-blocking sockets woken by `lwIP select()`. |
| **Fixed-size buffers, no `String` in the hot path** | No heap fragmentation over weeks of uptime. |
| **One UDP socket pair for all sessions** | lwIP is built with 16 sockets; per-session UDP sockets would cap the client count. |
| **Platform-independent `lib/`** | Protocol code is compiled and tested on a PC with `-Werror`, including exhaustive truncation tests. |

### Memory footprint

| Item | Location | Size |
|---|---|---|
| Firmware image | flash (1.25 MB OTA slot) | ~1.15–1.27 MB (`esp32cam`: ~1.23 MB) |
| Static RAM (`.data` + `.bss`) | internal DRAM | ~64–66 KB of 320 KB (`esp32cam`: 65,748 B) |
| Driver frame buffers | PSRAM (`fb_count = 3`), or DRAM fallback | allocated by the camera driver |
| FrameHub slots | PSRAM (×6), or DRAM fallback (×3) | grown on demand in 16 KB steps |
| Per RTSP session | PSRAM via `memcaps` (or DRAM fallback) | `DynOutbox` (16 KB PSRAM / 8 KB DRAM) + session state |
| Per HTTP client | PSRAM via `memcaps` (or DRAM fallback) | `Outbox<4608>` + `1 KB rx` + client state |

---


## 📐 Protocol compliance

### RTSP (RFC 2326)

| Method | Behaviour |
|---|---|
| `OPTIONS` | lists supported methods in `Public:` |
| `DESCRIBE` | returns the SDP, with `Content-Base: rtsp://<ip>:8554/live/ch00_0/` |
| `SETUP` | accepts `RTP/AVP/TCP;interleaved=a-b` or `RTP/AVP[/UDP];client_port=a-b`; replies with `ssrc=` and `Session: <id>;timeout=60` |
| `PLAY` | starts from the newest frame; replies with `Range` and `RTP-Info` (`seq`, `rtptime`) |
| `PAUSE` | stops sending, keeps the session |
| `TEARDOWN` | replies, then closes once the reply has been sent |
| `GET_PARAMETER` | keep-alive |
| anything else | `501 Not Implemented` |

Error responses: `400` malformed request, `404` unknown URI, `413` request larger than
the 1 KB receive buffer, `454` unknown session, `455` method not valid in the current
state, `461` unsupported transport (multicast, missing client ports), `503` all
sessions in use.

### SDP (RFC 4566)

Minimal and exact — nothing a player cannot use:

```text
v=0
o=- 1234567890 1 IN IP4 192.168.1.173
s=ESP32-CAM
c=IN IP4 0.0.0.0
t=0 0
a=control:*
a=range:npt=0-
m=video 0 RTP/AVP 26
a=rtpmap:26 JPEG/90000
a=framerate:30
a=control:track1
```

### RTP/JPEG (RFC 2435, RFC 3550, RFC 3551)

- Static payload type **26**, 90 kHz clock, random SSRC, sequence and timestamp origin.
- Payload = **entropy-coded scan only** (after SOS, up to and including EOI),
  fragmented into ≤ 1,400-byte packets with a 24-bit fragment offset.
- **Type** from the sampling factors: luma 2×1 → type 0 (4:2:2, OV2640 default),
  luma 2×2 → type 1 (4:2:0); +64 and a Restart Marker header when the frame has a DRI.
- **Q = 255**: Quantization Table header (2 × 64 bytes, 8-bit) in the first packet of
  every frame.
- Marker bit on the last packet of each frame; all packets of a frame share the
  capture timestamp.
- **Frames that RFC 2435 cannot describe are rejected, never sent corrupt**:
  progressive or lossless JPEG, 12-bit precision, non-YCbCr images, sampling other than
  4:2:2 / 4:2:0, chroma planes with different tables, non-standard Huffman tables
  (receivers always use ITU-T T.81 Annex K), dimensions not multiple of 8 or above
  2040, truncated frames.

### RTCP (RFC 3550)

Sender Report + SDES CNAME (`esp32xcam@<ip>`) every 5 s on the RTCP channel
(interleaved channel *b* in TCP mode; UDP 6971 → client RTCP port in UDP mode).
Receiver Reports from clients are accepted as keep-alives.

---

## 📊 Performance

Measured on an AI-Thinker ESP32-CAM (OV2640, SVGA, quality 20, 10 fps target, RSSI
around −60 dBm), with FFmpeg 8.0.1 clients on the LAN:

| Scenario | Result |
|---|---|
| 1 RTSP client, TCP, 20 s | 200 frames, **10.0 fps**, 0 FFmpeg warnings |
| 1 RTSP client, UDP, 30 s | 300 frames, **10.0 fps**, 0 FFmpeg warnings |
| 2 RTSP/TCP + 1 RTSP/UDP + 1 HTTP MJPEG, 60 s | **10.0 / 9.9 / 9.9 / 10.0 fps**, no decoding error (3 UDP packets lost out of ~6,000 — WiFi congestion) |
| Healthy client next to a frozen client (TCP window full) | healthy client keeps **10.0 fps**; frozen client disconnected after ~1.5 s |
| RTSP → H.264 HLS transcode with FFmpeg, 20 s | 10 segments, 0 warnings |
| Fragmented request (1 byte / 10 ms), garbage request, oversized request | `200`, `400`, connection closed — server unaffected |
| 6 simultaneous connections with 4 sessions available | extra connections answered `503` |

Limits:

- **Sessions**: lwIP is built with 16 sockets. ESP32xCAM-RTSP uses 3 TCP
  listening sockets, 2 RTP/RTCP UDP sockets, 1 WS-Discovery UDP socket, up to 4 RTSP
  and 4 HTTP connections, and 1 OTA connection.
  Use a [media server](#-clients--integrations) to serve more viewers.
- **WiFi throughput** is the real bottleneck: count ~1.4 Mbit/s per client at the
  defaults and leave headroom.

---

## 🧪 Testing & validation

The protocol and HTTP utility libraries have **41 host unit tests** covering JPEG
parsing, malformed and truncated images, RTP/JPEG packetization, RTCP sender reports,
incremental RTSP parsing, link supervision, HTTP query/header parsing, streaming
multipart upload, and TCP send budgets. They run without an ESP32:

```bash
pio test -e native
```

The firmware build and OTA slot-size check run in [GitHub Actions](.github/workflows/ci.yml).
To build locally, first create `include/secrets.h` from the placeholder template:

```bash
cp include/secrets.h.example include/secrets.h
pio run -e esp32cam
```

---

## 🩺 Troubleshooting

| Symptom | What to check |
|---|---|
| The build says `include/secrets.h is missing` | Copy `include/secrets.h.example` to `include/secrets.h` and set your WiFi and OTA credentials. |
| WiFi does not connect | Use a 2.4 GHz network and verify the SSID and password in `secrets.h`. Check the serial log for the connection status. |
| `camera init failed` or no video | Build the environment matching your board (`pio run -e <env>`), check the camera ribbon and the `CAMERA_MODEL_*` profile in `board_pins.h`, verify PSRAM/flash type on ESP32-S3, and use a stable 5 V supply. Without PSRAM the firmware streams QVGA from internal RAM; the serial log shows `OV2640 (internal)` when the fallback is active. Camera init is retried every 5 s. |
| RTSP works but a viewer shows no frames | Try TCP transport and `rtsp://<ip>:8554/live/ch00_0`. The ESP32-CAM serves at most four RTSP sessions. |
| MJPEG or snapshots stop responding | The HTTP server allows four clients. Disconnect unused viewers, then retry `/mjpeg` or `/jpg`. |
| OTA authentication fails | Use the `OTA_USERNAME` and `OTA_PASSWORD` from the local `secrets.h`. The OTA page and upload endpoint are on port `3232`. |
| OTA upload fails or the board rolls back | Check the serial log and firmware size. The binary must fit the 1,310,720-byte OTA slot, and the partition table must match the one already flashed. |
| WiFi drops during operation | The firmware reconnects automatically and restarts association if the link remains down for 30 seconds. Check signal strength and power stability. |

For further diagnosis, use `pio device monitor` at **115200 baud** and consult the
periodic health log for frame rate, rejected frames, capture errors, free heap/PSRAM,
and WiFi RSSI.

---

## 🔐 Security considerations

- Keep `include/secrets.h` local. It is ignored by Git; commit only the
  [`include/secrets.h.example`](include/secrets.h.example) template with placeholders.
- WiFi and OTA credentials are compiled into the firmware image. Treat firmware
  binaries as sensitive and do not publish them if they contain your real credentials.
- OTA uses HTTP Basic authentication over plain HTTP, not TLS. Use a strong,
  unique OTA password and keep port `3232` on a trusted network; do not expose it
  directly to the Internet.
- Changing the credentials in the source requires rebuilding and flashing the
  firmware. If exposed, change the WiFi password on the access point and device,
  and replace the OTA password in the firmware.

---

## 🔄 Migrating from ESP32CAM-RTSP-Multi

ESP32xCAM-RTSP is a rewrite, not a drop-in firmware update. Back up any existing
settings, then follow the [quick start](#-quick-start) to install and configure this
project. The first installation should be flashed over USB; only use OTA after this
firmware is running and authenticated OTA is available.

The OTA partition layout must stay identical to
[`partitions_ota.csv`](partitions_ota.csv). Do not use OTA to change the partition
table or to install an image built for a different layout.

---

## 🗺️ Roadmap

- Hardware validation of the ESP32-S3 board profiles on real devices.
- More `CAMERA_MODEL_*` profiles for niche ESP32-CAM clones.
- Optional runtime board detection where the pinout allows it.

See [Supported hardware](#-supported-hardware) for current status.

---

## 🤝 Contributing

Contributions and bug reports are welcome. For changes to the protocol libraries,
run the native unit tests. For firmware changes, also build the `esp32cam`
environment and, when hardware is available, verify the stream with FFmpeg:

```bash
pio test -e native
pio run -e esp32cam
ffplay -rtsp_transport tcp rtsp://<ip>:8554/live/ch00_0
```

Do not include local credentials, generated firmware, or other private test data in
a contribution.

---

## 📄 License

This project is distributed under the [MIT License](LICENSE).


