// Runtime settings persisted in NVS (Preferences): camera frame size and JPEG
// quality, stream path/port/FPS target, PTZ servo GPIOs and the stream
// protection credentials. Everything is applied live and survives reboots;
// compile-time defaults live in config.h.
#pragma once

#include <esp_camera.h>

#include <WString.h>

namespace settings {

bool begin();

framesize_t frameSize();
int jpegQuality();
uint16_t rtspPort();
const String &rtspPath();      // e.g. "live/ch00_0" (no leading slash)
uint8_t targetFps();            // frame-rate cap, 1..30
uint32_t framePeriodUs();       // 1e6 / targetFps
bool streamAuth();              // when true, RTSP requires Digest and HTTP requires Basic

const String &rtspUser();
const String &rtspPass();

// PTZ servo GPIOs: -1 disables that axis. Defaults come from the board profile.
int panPin();
int tiltPin();

// Update a value and persist it. Returns false when the value is rejected.
bool setFrameSize(int frameSize);
bool setJpegQuality(int quality);
bool setRtspPort(int port);          // 1..65535, persisted; applied by RtspServer::rebind
bool setRtspPath(const String &path);  // sanitized "a/b/c" token, persisted
bool setTargetFps(int fps);          // 1..30
bool setServoPins(int panGpio, int tiltGpio);  // -1..48, must not hit camera pins
void setStreamAuth(bool enabled);
void setCredentials(const String &user, const String &pass);
// Wipes the NVS namespace and restores every compile-time default in RAM.
void factoryReset();

// Largest framesize offered to clients: UXGA, or CIF on boards without PSRAM
// (their small JPEG bounce buffer cannot hold bigger frames).
framesize_t maxFrameSize();

}  // namespace settings
