#include "Settings.h"

#include <Preferences.h>
#include <esp32-hal-log.h>

#include "board_pins.h"
#include "config.h"
#include "mem_caps.h"

namespace settings {
namespace {

Preferences prefs;

framesize_t gFrameSize = cfg::kFrameSize;
int gJpegQuality = cfg::kJpegQuality;
uint16_t gRtspPort = cfg::kRtspPort;
String gRtspPath = cfg::kRtspPath;
uint8_t gTargetFps = cfg::kTargetFps;
int gPanPin = cfg::kPanServoPin;
int gTiltPin = cfg::kTiltServoPin;
bool gStreamAuth = false;
String gUser = "admin";
String gPass;

constexpr size_t kMaxUserLen = 24;
constexpr size_t kMaxPassLen = 48;
constexpr size_t kMaxPathLen = 48;

String loadString(const char *key, const String &fallback) {
  const String v = prefs.getString(key, "");
  return v.length() != 0 ? v : fallback;
}

void save() {
  prefs.putUChar("fs", uint8_t(gFrameSize));
  prefs.putUChar("jq", uint8_t(gJpegQuality));
  prefs.putUShort("rport", gRtspPort);
  prefs.putString("path", gRtspPath);
  prefs.putUChar("fps", gTargetFps);
  prefs.putChar("ppan", int8_t(gPanPin));
  prefs.putChar("ptilt", int8_t(gTiltPin));
  prefs.putBool("auth", gStreamAuth);
  prefs.putString("user", gUser);
  prefs.putString("pass", gPass);
}

// A GPIO is off-limits when the camera module or board fixtures already own
// it on this profile: reusing one would corrupt the video or the flash LED.
bool pinOwnedByBoard(int gpio) {
  if (gpio < 0) return false;
  const int owned[] = {pins::kPwdn,  pins::kReset, pins::kXclk, pins::kSiod, pins::kSioc,
                       pins::kD0,   pins::kD1,   pins::kD2,   pins::kD3,   pins::kD4,
                       pins::kD5,   pins::kD6,   pins::kD7,   pins::kVsync, pins::kHref,
                       pins::kPclk, board::kFlashLed, board::kSccbSda, board::kSccbScl};
  for (int p : owned) {
    if (p == gpio) return true;
  }
  return false;
}

}  // namespace

bool begin() {
  if (!prefs.begin("settings", false)) {
    log_e("NVS open failed: settings are compile-time defaults");
    return false;
  }
  const int fs = prefs.getUChar("fs", uint8_t(cfg::kFrameSize));
  if (fs >= int(FRAMESIZE_QVGA) && fs <= int(FRAMESIZE_UXGA)) gFrameSize = framesize_t(fs);
  const int jq = prefs.getUChar("jq", uint8_t(cfg::kJpegQuality));
  gJpegQuality = jq >= 0 && jq <= 63 ? jq : cfg::kJpegQuality;
  const int rp = prefs.getUShort("rport", cfg::kRtspPort);
  gRtspPort = rp > 0 && rp <= 65535 ? uint16_t(rp) : cfg::kRtspPort;
  gRtspPath = loadString("path", cfg::kRtspPath);
  if (gRtspPath.length() == 0 || gRtspPath.length() > kMaxPathLen) gRtspPath = cfg::kRtspPath;
  const int fps = prefs.getUChar("fps", cfg::kTargetFps);
  gTargetFps = fps >= 1 && fps <= 30 ? uint8_t(fps) : uint8_t(cfg::kTargetFps);
  const int pan = prefs.getChar("ppan", int8_t(cfg::kPanServoPin));
  const int tilt = prefs.getChar("ptilt", int8_t(cfg::kTiltServoPin));
  if (pan >= -1 && pan <= 48 && !pinOwnedByBoard(pan)) gPanPin = pan;
  if (tilt >= -1 && tilt <= 48 && !pinOwnedByBoard(tilt)) gTiltPin = tilt;
  gStreamAuth = prefs.getBool("auth", false);
  gUser = loadString("user", "admin");
  gPass = loadString("pass", "");
  if (gUser.length() > kMaxUserLen) gUser = gUser.substring(0, kMaxUserLen);
  if (gPass.length() > kMaxPassLen) gPass = gPass.substring(0, kMaxPassLen);
  log_i("settings: framesize %d, quality %d, port %u, path %s, fps %u, auth %d, user %s",
        int(gFrameSize), gJpegQuality, unsigned(gRtspPort), gRtspPath.c_str(), unsigned(gTargetFps),
        int(gStreamAuth), gUser.c_str());
  return true;
}

framesize_t frameSize() { return gFrameSize; }
int jpegQuality() { return gJpegQuality; }
uint16_t rtspPort() { return gRtspPort; }
const String &rtspPath() { return gRtspPath; }
uint8_t targetFps() { return gTargetFps; }
uint32_t framePeriodUs() { return 1000000UL / gTargetFps; }
bool streamAuth() { return gStreamAuth; }
const String &rtspUser() { return gUser; }
const String &rtspPass() { return gPass; }
int panPin() { return gPanPin; }
int tiltPin() { return gTiltPin; }
framesize_t maxFrameSize() { return memcaps::hasPsram() ? FRAMESIZE_UXGA : FRAMESIZE_QVGA; }

bool setFrameSize(int frameSize) {
  if (frameSize < int(FRAMESIZE_QVGA) || frameSize > int(FRAMESIZE_UXGA) ||
      framesize_t(frameSize) > maxFrameSize()) {
    return false;
  }
  gFrameSize = framesize_t(frameSize);
  save();
  return true;
}

bool setJpegQuality(int quality) {
  if (quality < 0 || quality > 63) return false;
  gJpegQuality = quality;
  save();
  return true;
}

bool setRtspPort(int port) {
  if (port < 1 || port > 65535) return false;
  gRtspPort = uint16_t(port);
  save();
  return true;
}

bool setRtspPath(const String &path) {
  // Normalize: trim, strip leading/trailing slashes, then validate segments.
  String p = path;
  p.trim();
  while (p.startsWith("/")) p.remove(0, 1);
  while (p.endsWith("/")) p.remove(p.length() - 1);
  if (p.length() == 0 || p.length() > kMaxPathLen) return false;
  int segStart = 0;
  for (size_t i = 0; i <= p.length(); ++i) {
    const char c = i < p.length() ? p[i] : '/';
    const bool okChar = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '~';
    if (c == '/') {
      if (i == size_t(segStart)) return false;  // empty segment ("//" or trailing)
      segStart = int(i) + 1;
    } else if (!okChar) {
      return false;
    }
  }
  if (p.indexOf("..") >= 0) return false;
  gRtspPath = p;
  save();
  return true;
}

bool setTargetFps(int fps) {
  if (fps < 1 || fps > 30) return false;
  gTargetFps = uint8_t(fps);
  save();
  return true;
}

bool setServoPins(int panGpio, int tiltGpio) {
  if (panGpio < -1 || panGpio > 48 || tiltGpio < -1 || tiltGpio > 48) return false;
  if (panGpio >= 0 && pinOwnedByBoard(panGpio)) return false;
  if (tiltGpio >= 0 && pinOwnedByBoard(tiltGpio)) return false;
  if (panGpio >= 0 && panGpio == tiltGpio) return false;
  gPanPin = panGpio;
  gTiltPin = tiltGpio;
  save();
  return true;
}

void factoryReset() {
  prefs.clear();
  gFrameSize = cfg::kFrameSize;
  gJpegQuality = cfg::kJpegQuality;
  gRtspPort = cfg::kRtspPort;
  gRtspPath = cfg::kRtspPath;
  gTargetFps = cfg::kTargetFps;
  gPanPin = cfg::kPanServoPin;
  gTiltPin = cfg::kTiltServoPin;
  gStreamAuth = false;
  gUser = "admin";
  gPass = "";
}

void setStreamAuth(bool enabled) { gStreamAuth = enabled; save(); }

void setCredentials(const String &user, const String &pass) {
  gUser = user.length() > kMaxUserLen ? user.substring(0, kMaxUserLen) : user;
  gPass = pass.length() > kMaxPassLen ? pass.substring(0, kMaxPassLen) : pass;
  save();
}

}  // namespace settings
