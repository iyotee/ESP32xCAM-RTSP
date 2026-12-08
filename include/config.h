// Build-time configuration. Credentials live in secrets.h (not versioned).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <esp_camera.h>

#include "board_pins.h"

#if !__has_include("secrets.h")
#error "include/secrets.h is missing: copy include/secrets.h.example and fill it in."
#endif
#include "secrets.h"

namespace cfg {

// ---- Identity ---------------------------------------------------------------
constexpr const char *kHostname = "esp32xcam";
constexpr const char *kServerName = "ESP32xCAM-RTSP/2.0";

// ---- Camera (OV2640 / OV3660 / OV5640 JPEG sensors) --------------------------
constexpr framesize_t kFrameSize = FRAMESIZE_SVGA;  // 800x600
// 0..63, lower = better quality and bigger frames. At SVGA/q10 frames are
// ~25 KB (~380 KB/s at 15 fps): fine for 1-2 clients on a healthy 2.4 GHz link.
constexpr int kJpegQuality = 10;
constexpr int kXclkHz = 20000000;
constexpr size_t kFrameBufferCount = 2;  // driver double-buffering in PSRAM
// Used when the board has no usable PSRAM: smaller frame, single driver buffer
// and a bounded JPEG staging buffer in internal RAM.
constexpr framesize_t kNoPsramFrameSize = FRAMESIZE_QVGA;
constexpr size_t kNoPsramJpegBufferSize = 96 * 1024;
constexpr size_t kNoPsramFrameBufferCount = 1;

// ---- Streaming --------------------------------------------------------------
constexpr uint32_t kTargetFps = 30;
constexpr uint32_t kFramePeriodUs = 1000000UL / kTargetFps;

// ---- RTSP -------------------------------------------------------------------
constexpr uint16_t kRtspPort = 8554;
constexpr const char *kRtspPath = "live/ch00_0";  // rtsp://<ip>:8554/live/ch00_0
// URL of older firmware releases, still accepted so recorders keep working.
constexpr const char *kLegacyRtspPath = "stream=0";
// lwIP allows 16 sockets: 3 listeners + 2 UDP + 2 HTTP + 1 OTA client + 4 = 12.
constexpr size_t kMaxRtspSessions = 4;
constexpr uint32_t kRtspSessionTimeoutS = 60;  // advertised in "Session: ...;timeout="
constexpr uint16_t kRtpServerPort = 6970;      // even; RTCP uses kRtpServerPort + 1
// RTP payload budget per packet (fits a 1500-byte MTU with IP/UDP/RTP headers).
constexpr size_t kRtpMaxPayload = 1400;

// ---- TCP video sockets --------------------------------------------------------
// Extra send-buffer bytes granted to each video connection (0 = lwIP default of
// 5744 B only). Runtime override: /settings?tcpbuf=N. See net/TcpTuning.h.
constexpr uint16_t kTcpExtraSndBuf = 8616;

// ---- Stream protection --------------------------------------------------------
// RTSP is served without authentication; the web UI/API can require HTTP Basic
// (realm "esp32xcam" is hardcoded in the 401 challenge).

// ---- HTTP MJPEG -------------------------------------------------------------
constexpr uint16_t kHttpPort = 80;
constexpr size_t kMaxHttpClients = 4;

// ---- PTZ (two hobby servos; pins come from the selected board profile) ------
constexpr int kPanServoPin = board::kPanServo;
constexpr int kTiltServoPin = board::kTiltServo;
constexpr int kServoMinPulseUs = 500;   // pulse width at 0 deg
constexpr int kServoMaxPulseUs = 2400;  // pulse width at 180 deg
constexpr int kServoHomeDeg = 90;
constexpr float kPtzSpeedDegPerSec = 60.0f;  // continuous-move speed

// ---- Flashlight -------------------------------------------------------------
// Board LED/flash pin from the selected profile. -1 disables the output.
constexpr int kFlashPin = board::kFlashLed;

// ---- OTA --------------------------------------------------------------------
constexpr uint16_t kOtaPort = 3232;

// ---- Unattended recovery ------------------------------------------------------
// The main loop must come round within this time or the board reboots.
constexpr uint32_t kLoopWatchdogMs = 15000;
// While WiFi is down: a fresh association at each interval, then a restart.
constexpr uint32_t kWifiRetryMs = 30000;
constexpr uint32_t kWifiRestartMs = 5 * 60 * 1000;

// ---- Network robustness -----------------------------------------------------
// A socket write that cannot make progress for this long drops the client.
constexpr uint32_t kSendStallTimeoutMs = 1500;
// Clients that sent nothing (RTSP keep-alive / RTCP) for this long are dropped.
constexpr uint32_t kClientIdleTimeoutMs = kRtspSessionTimeoutS * 1000UL * 2;

}  // namespace cfg
