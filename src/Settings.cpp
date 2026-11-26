#include "Settings.h"

#include <Preferences.h>
#include <esp32-hal-log.h>

#include "config.h"
#include "mem_caps.h"

namespace settings {
namespace {

Preferences prefs;

framesize_t gFrameSize = cfg::kFrameSize;
int gJpegQuality = cfg::kJpegQuality;
uint16_t gRtspPort = cfg::kRtspPort;
bool gStreamAuth = false;
String gUser = "admin";
String gPass;

constexpr size_t kMaxUserLen = 24;
constexpr size_t kMaxPassLen = 48;

String loadString(const char *key, const String &fallback) {
  const String v = prefs.getString(key, "");
  return v.length() != 0 ? v : fallback;
}

void save() {
  prefs.putUChar("fs", uint8_t(gFrameSize));
  prefs.putUChar("jq", uint8_t(gJpegQuality));
  prefs.putUShort("rport", gRtspPort);
  prefs.putBool("auth", gStreamAuth);
  prefs.putString("user", gUser);
  prefs.putString("pass", gPass);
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
  gStreamAuth = prefs.getBool("auth", false);
  gUser = loadString("user", "admin");
  gPass = loadString("pass", "");
  if (gUser.length() > kMaxUserLen) gUser = gUser.substring(0, kMaxUserLen);
  if (gPass.length() > kMaxPassLen) gPass = gPass.substring(0, kMaxPassLen);
  log_i("settings: framesize %d, quality %d, auth %d, user %s", int(gFrameSize), gJpegQuality,
        int(gStreamAuth), gUser.c_str());
  return true;
}

framesize_t frameSize() { return gFrameSize; }
int jpegQuality() { return gJpegQuality; }
uint16_t rtspPort() { return gRtspPort; }
bool streamAuth() { return gStreamAuth; }
const String &rtspUser() { return gUser; }
const String &rtspPass() { return gPass; }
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

void setStreamAuth(bool enabled) { gStreamAuth = enabled; save(); }

void setCredentials(const String &user, const String &pass) {
  gUser = user.length() > kMaxUserLen ? user.substring(0, kMaxUserLen) : user;
  gPass = pass.length() > kMaxPassLen ? pass.substring(0, kMaxPassLen) : pass;
  save();
}

}  // namespace settings
