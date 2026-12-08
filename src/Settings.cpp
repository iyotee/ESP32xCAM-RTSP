#include "Settings.h"

#include <Preferences.h>
#include <esp32-hal-log.h>
#include <string_view>

#include "TcpBudget.h"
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
int gPanPin = cfg::kPanServoPin;
int gTiltPin = cfg::kTiltServoPin;
uint16_t gTcpExtra = cfg::kTcpExtraSndBuf;
bool gAuthHttp = false;
String gUser = "admin";
String gPass;
ImageCtl gImage;

constexpr size_t kMaxUserLen = 24;
constexpr size_t kMaxPassLen = 48;
constexpr size_t kMaxPathLen = 48;

String loadString(const char *key, const String &fallback) {
  const String v = prefs.getString(key, "");
  return v.length() != 0 ? v : fallback;
}

void putU8(const char *k, uint8_t v) {
  if (!prefs.isKey(k) || prefs.getUChar(k, uint8_t(v ^ 0xFFu)) != v) prefs.putUChar(k, v);
}
void putI8(const char *k, int8_t v) {
  if (!prefs.isKey(k) || prefs.getChar(k, int8_t(v ^ 0xFF)) != v) prefs.putChar(k, v);
}
void putU16(const char *k, uint16_t v) {
  if (!prefs.isKey(k) || prefs.getUShort(k, uint16_t(v ^ 0xFFFFu)) != v) prefs.putUShort(k, v);
}
void putFlag(const char *k, bool v) {
  if (!prefs.isKey(k) || prefs.getBool(k, !v) != v) prefs.putBool(k, v);
}
void putStr(const char *k, const String &v) {
  if (!prefs.isKey(k) || prefs.getString(k, "") != v) prefs.putString(k, v);
}

void save() {
  putU8("fs", uint8_t(gFrameSize));
  putU8("jq", uint8_t(gJpegQuality));
  putU16("rport", gRtspPort);
  putStr("path", gRtspPath);
  putU16("tcpbuf", gTcpExtra);
  putI8("ppan", int8_t(gPanPin));
  putI8("ptilt", int8_t(gTiltPin));
  putFlag("auth", gAuthHttp);
  putFlag("authhttp", gAuthHttp);
  putStr("user", gUser);
  putStr("pass", gPass);
  putU8("flip", uint8_t(gImage.flipV | (gImage.flipH << 1)));
  putI8("bri", gImage.brightness);
  putI8("con", gImage.contrast);
  putI8("sat", gImage.saturation);
  putI8("shr", gImage.sharpness);
  putI8("fx", gImage.effect);
  putFlag("awb", gImage.awb);
  putFlag("awbg", gImage.awbGain);
  putFlag("aec", gImage.aec);
  putFlag("agc", gImage.agc);
  putI8("ael", gImage.aeLevel);
  putU16("expo", gImage.exposure);
  putU8("gain", gImage.gain);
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
  gTcpExtra = tcpbudget::clampExtra(prefs.getUShort("tcpbuf", cfg::kTcpExtraSndBuf));
  const int pan = prefs.getChar("ppan", int8_t(cfg::kPanServoPin));
  const int tilt = prefs.getChar("ptilt", int8_t(cfg::kTiltServoPin));
  if (pan >= -1 && pan <= 48 && !pinOwnedByBoard(pan)) gPanPin = pan;
  if (tilt >= -1 && tilt <= 48 && !pinOwnedByBoard(tilt)) gTiltPin = tilt;
  // "auth" is the legacy key (it used to protect RTSP too); "authhttp" wins.
  gAuthHttp = prefs.getBool("authhttp", prefs.getBool("auth", false));
  gUser = loadString("user", "admin");
  gPass = loadString("pass", "");
  const int flip = prefs.getUChar("flip", 0);
  gImage.flipV = flip & 1;
  gImage.flipH = flip & 2;
  gImage.brightness = int8_t(prefs.getChar("bri", 0));
  gImage.contrast = int8_t(prefs.getChar("con", 0));
  gImage.saturation = int8_t(prefs.getChar("sat", 0));
  gImage.sharpness = int8_t(prefs.getChar("shr", 0));
  gImage.effect = int8_t(prefs.getChar("fx", 0));
  gImage.awb = prefs.getBool("awb", true);
  gImage.awbGain = prefs.getBool("awbg", true);
  gImage.aec = prefs.getBool("aec", true);
  gImage.agc = prefs.getBool("agc", true);
  gImage.aeLevel = int8_t(prefs.getChar("ael", 0));
  gImage.exposure = prefs.getUShort("expo", 0);
  gImage.gain = prefs.getUChar("gain", 0);
  if (gUser.length() > kMaxUserLen) gUser = gUser.substring(0, kMaxUserLen);
  if (gPass.length() > kMaxPassLen) gPass = gPass.substring(0, kMaxPassLen);
  log_i("settings: framesize %d, quality %d, port %u, path %s, auth %d, user %s",
        int(gFrameSize), gJpegQuality, unsigned(gRtspPort), gRtspPath.c_str(),
        int(gAuthHttp), gUser.c_str());
  return true;
}

framesize_t frameSize() { return gFrameSize; }
int jpegQuality() { return gJpegQuality; }
uint16_t rtspPort() { return gRtspPort; }
const String &rtspPath() { return gRtspPath; }
bool httpAuth() { return gAuthHttp; }
const String &rtspUser() { return gUser; }
const String &rtspPass() { return gPass; }
uint16_t tcpExtra() { return gTcpExtra; }
void setTcpExtra(long bytes) {
  gTcpExtra = tcpbudget::clampExtra(bytes);
  save();
}
int panPin() { return gPanPin; }
int tiltPin() { return gTiltPin; }
const ImageCtl &imageCtl() { return gImage; }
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

static int8_t clamp8(int v, int lo, int hi) { return int8_t(v < lo ? lo : (v > hi ? hi : v)); }

bool setImageCtl(const ImageCtl &v) {
  gImage.flipV = v.flipV;
  gImage.flipH = v.flipH;
  gImage.brightness = clamp8(v.brightness, -2, 2);
  gImage.contrast = clamp8(v.contrast, -2, 2);
  gImage.saturation = clamp8(v.saturation, -2, 2);
  gImage.sharpness = clamp8(v.sharpness, -2, 2);
  gImage.effect = clamp8(v.effect, 0, 6);
  gImage.awb = v.awb;
  gImage.awbGain = v.awbGain;
  gImage.aec = v.aec;
  gImage.agc = v.agc;
  gImage.aeLevel = clamp8(v.aeLevel, -2, 2);
  gImage.exposure = v.exposure;
  gImage.gain = v.gain;
  save();
  return true;
}

void resetImageCtl() { setImageCtl(ImageCtl{}); }

void factoryReset() {
  prefs.clear();
  gFrameSize = cfg::kFrameSize;
  gJpegQuality = cfg::kJpegQuality;
  gRtspPort = cfg::kRtspPort;
  gRtspPath = cfg::kRtspPath;
  gPanPin = cfg::kPanServoPin;
  gTiltPin = cfg::kTiltServoPin;
  gTcpExtra = cfg::kTcpExtraSndBuf;
  gAuthHttp = false;
  gUser = "admin";
  gPass = "";
  gImage = ImageCtl{};
}

void setAuthHttp(bool enabled) { gAuthHttp = enabled; save(); }

void resetAuth() {
  gAuthHttp = false;
  gUser = "admin";
  gPass = "";
  save();
}

void setCredentials(const String &user, const String &pass) {
  gUser = user.length() > kMaxUserLen ? user.substring(0, kMaxUserLen) : user;
  gPass = pass.length() > kMaxPassLen ? pass.substring(0, kMaxPassLen) : pass;
  // An empty username cannot be used in HTTP Basic or RTSP Digest — fall back
  // to the documented default instead of locking everyone out.
  if (gUser.length() == 0) gUser = "admin";
  save();
}

void escapeJsonStr(const char *s, char *out, size_t cap) {
  if (cap == 0) return;
  size_t o = 0;
  for (; *s != '\0' && o + 2 < cap; ++s) {
    if (*s == '"' || *s == '\\') out[o++] = '\\';
    out[o++] = *s;
  }
  out[o] = '\0';
}

size_t exportJson(char *out, size_t cap) {
  const ImageCtl &im = gImage;
  char eu[64], ep[112];
  escapeJsonStr(gUser.c_str(), eu, sizeof(eu));
  escapeJsonStr(gPass.c_str(), ep, sizeof(ep));
  return size_t(snprintf(out, cap,
                          "{\"frameSize\":%d,\"quality\":%d,\"rtspPort\":%u,\"rtspPath\":\"%s\","
                          "\"auth\":%s,\"authHttp\":%s,\"authRtsp\":false,\"user\":\"%s\",\"pass\":\"%s\","
                          "\"panPin\":%d,\"tiltPin\":%d,\"tcpbuf\":%u,"
                          "\"flipV\":%s,\"flipH\":%s,\"brightness\":%d,\"contrast\":%d,"
                          "\"saturation\":%d,\"sharpness\":%d,\"effect\":%d,"
                          "\"awb\":%s,\"awbGain\":%s,\"aec\":%s,\"agc\":%s,"
                          "\"aeLevel\":%d,\"exposure\":%u,\"gain\":%u}\n",
                          int(gFrameSize), gJpegQuality, unsigned(gRtspPort), gRtspPath.c_str(),
                          gAuthHttp ? "true" : "false",
                          gAuthHttp ? "true" : "false",
                          eu, ep,
                          gPanPin, gTiltPin, unsigned(gTcpExtra), im.flipV ? "true" : "false",
                          im.flipH ? "true" : "false", int(im.brightness), int(im.contrast),
                          int(im.saturation), int(im.sharpness), int(im.effect),
                          im.awb ? "true" : "false", im.awbGain ? "true" : "false",
                          im.aec ? "true" : "false", im.agc ? "true" : "false",
                          int(im.aeLevel), unsigned(im.exposure), unsigned(im.gain)));
}

namespace {

// Finds `"key"` in a flat JSON object and returns a view of its raw value
// (string contents unquoted, numbers/bools verbatim). Empty view = absent.
std::string_view jsonValue(const char *js, size_t len, const char *key) {
  char pat[40];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  const size_t pn = strlen(pat);
  for (size_t i = 0; i + pn + 1 < len; ++i) {
    if (memcmp(js + i, pat, pn) != 0) continue;
    size_t j = i + pn;
    while (j < len && (js[j] == ' ' || js[j] == '\t' || js[j] == '\r' || js[j] == '\n' || js[j] == ':')) ++j;
    if (j >= len) return {};
    if (js[j] == '"') {
      const char *s = js + j + 1;
      const char *e = static_cast<const char *>(memchr(s, '"', len - size_t(s - js) - 1));
      if (e == nullptr) return {};
      return std::string_view(s, size_t(e - s));
    }
    const char *s = js + j;
    size_t n = 0;
    while (j + n < len && js[j + n] != ',' && js[j + n] != '}' && js[j + n] != ' ' &&
           js[j + n] != '\n' && js[j + n] != '\r') {
      ++n;
    }
    return std::string_view(s, n);
  }
  return {};
}

bool jsonHas(const char *js, size_t len, const char *key) {
  return !jsonValue(js, len, key).empty();
}

void jsonString(const char *js, size_t len, const char *key, char *out, size_t cap) {
  const std::string_view v = jsonValue(js, len, key);
  if (v.empty() || cap == 0) {
    if (cap) out[0] = '\0';
    return;
  }
  size_t n = v.size() < cap - 1 ? v.size() : cap - 1;
  memcpy(out, v.data(), n);
  out[n] = '\0';
}

long jsonInt(const char *js, size_t len, const char *key, long dflt) {
  const std::string_view v = jsonValue(js, len, key);
  if (v.empty()) return dflt;
  char tmp[24];
  const size_t n = v.size() < sizeof(tmp) - 1 ? v.size() : sizeof(tmp) - 1;
  memcpy(tmp, v.data(), n);
  tmp[n] = '\0';
  return strtol(tmp, nullptr, 10);
}

bool jsonBool(const char *js, size_t len, const char *key, bool dflt) {
  const std::string_view v = jsonValue(js, len, key);
  if (v == "true") return true;
  if (v == "false") return false;
  return dflt;
}

}  // namespace

bool importJson(const char *js, size_t len) {
  if (js == nullptr || len == 0 || len > 4096) return false;
  char tmp[96];

  if (jsonHas(js, len, "frameSize")) {
    setFrameSize(int(jsonInt(js, len, "frameSize", int(gFrameSize))));
  }
  if (jsonHas(js, len, "quality")) setJpegQuality(int(jsonInt(js, len, "quality", gJpegQuality)));
  if (jsonHas(js, len, "rtspPort")) setRtspPort(int(jsonInt(js, len, "rtspPort", gRtspPort)));
  if (jsonHas(js, len, "rtspPath")) {
    jsonString(js, len, "rtspPath", tmp, sizeof(tmp));
    setRtspPath(String(tmp));
  }
  if (jsonHas(js, len, "panPin") || jsonHas(js, len, "tiltPin")) {
    setServoPins(int(jsonInt(js, len, "panPin", gPanPin)),
                 int(jsonInt(js, len, "tiltPin", gTiltPin)));
  }
  if (jsonHas(js, len, "tcpbuf")) setTcpExtra(jsonInt(js, len, "tcpbuf", gTcpExtra));
  // RTSP has no authentication anymore; "auth"/"authHttp" both map to the
  // HTTP Basic flag. "authRtsp" in old backups is ignored.
  if (jsonHas(js, len, "authHttp")) {
    setAuthHttp(jsonBool(js, len, "authHttp", gAuthHttp));
  } else if (jsonHas(js, len, "auth")) {
    setAuthHttp(jsonBool(js, len, "auth", gAuthHttp));
  }
  if (jsonHas(js, len, "user")) {
    jsonString(js, len, "user", tmp, sizeof(tmp));
    setCredentials(String(tmp), gPass);
  }
  if (jsonHas(js, len, "pass")) {
    jsonString(js, len, "pass", tmp, sizeof(tmp));
    setCredentials(gUser, String(tmp));
  }

  ImageCtl im = gImage;
  im.flipV = jsonBool(js, len, "flipV", im.flipV);
  im.flipH = jsonBool(js, len, "flipH", im.flipH);
  im.brightness = int8_t(jsonInt(js, len, "brightness", im.brightness));
  im.contrast = int8_t(jsonInt(js, len, "contrast", im.contrast));
  im.saturation = int8_t(jsonInt(js, len, "saturation", im.saturation));
  im.sharpness = int8_t(jsonInt(js, len, "sharpness", im.sharpness));
  im.effect = int8_t(jsonInt(js, len, "effect", im.effect));
  im.awb = jsonBool(js, len, "awb", im.awb);
  im.awbGain = jsonBool(js, len, "awbGain", im.awbGain);
  im.aec = jsonBool(js, len, "aec", im.aec);
  im.agc = jsonBool(js, len, "agc", im.agc);
  im.aeLevel = int8_t(jsonInt(js, len, "aeLevel", im.aeLevel));
  im.exposure = uint16_t(jsonInt(js, len, "exposure", im.exposure));
  im.gain = uint8_t(jsonInt(js, len, "gain", im.gain));
  setImageCtl(im);
  return true;
}

}  // namespace settings
