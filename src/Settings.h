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
bool httpAuth();               // HTTP Basic protection for the web page / MJPEG
                               // (RTSP itself is served without authentication)

const String &rtspUser();
const String &rtspPass();

// Extra TCP send buffer per video connection, in bytes (0 = off). Applies to
// connections opened after the change.
uint16_t tcpExtra();
void setTcpExtra(long bytes);  // clamped by tcpbudget::clampExtra, persisted

// PTZ servo GPIOs: -1 disables that axis. Defaults come from the board profile.
int panPin();
int tiltPin();

// ---- Image adjustments (applied live to the sensor) -------------------------
struct ImageCtl {
  bool flipV = false;    // user mirror on top of the board mounting correction
  bool flipH = false;
  int8_t brightness = 0;   // -2..2
  int8_t contrast = 0;     // -2..2
  int8_t saturation = 0;   // -2..2
  int8_t sharpness = 0;    // -2..2
  int8_t effect = 0;       // 0 none .. 6 (sensor-specific)
  bool awb = true;         // auto white balance
  bool awbGain = true;
  bool aec = true;         // auto exposure
  bool agc = true;         // auto gain
  int8_t aeLevel = 0;      // EV compensation -2..2
  uint16_t exposure = 0;   // manual exposure value (AEC off)
  uint8_t gain = 0;        // manual gain (AGC off)
};

const ImageCtl &imageCtl();
bool setImageCtl(const ImageCtl &v);  // clamps + persists, applied by camera::applyImage
void resetImageCtl();                 // back to ImageCtl{} defaults + persist

// Update a value and persist it. Returns false when the value is rejected.
bool setFrameSize(int frameSize);
bool setJpegQuality(int quality);
bool setRtspPort(int port);          // 1..65535, persisted; applied by RtspServer::rebind
bool setRtspPath(const String &path);  // sanitized "a/b/c" token, persisted
bool setServoPins(int panGpio, int tiltGpio);  // -1..48, must not hit camera pins
void setAuthHttp(bool enabled);
void setCredentials(const String &user, const String &pass);
// Wipes the NVS namespace and restores every compile-time default in RAM.
void factoryReset();
// Disables both auth flags and restores the default admin/empty credentials,
// keeping every other setting. Recovery path for a locked-out device.
void resetAuth();

// Full settings dump as JSON (includes credentials) for backup/restore.
size_t exportJson(char *out, size_t cap);
// Applies a flat settings JSON produced by exportJson (unknown keys ignored).
bool importJson(const char *json, size_t len);

// Largest framesize offered to clients: UXGA, or CIF on boards without PSRAM
// (their small JPEG bounce buffer cannot hold bigger frames).
framesize_t maxFrameSize();

}  // namespace settings
