#include "Onvif.h"

#include <Preferences.h>
#include <WiFi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Camera.h"
#include "Ptz.h"
#include "Settings.h"
#include "WifiLink.h"
#include "config.h"
#include "mem_caps.h"

namespace onvif {
namespace {

// ONVIF position space is -1..1 on each axis; servos are 0..180 deg.
float posToOnvif(int deg) { return deg / 90.0f - 1.0f; }
int onvifToDeg(float v) {
  const int deg = int((v + 1.0f) * 90.0f + (v >= 0 ? 0.5f : -0.5f));
  return deg < 0 ? 0 : (deg > 180 ? 180 : deg);
}

struct Preset {
  char token[24];
  int pan;
  int tilt;
};
constexpr int kMaxPresets = 8;
Preset gPresets[kMaxPresets];
int gPresetCount = 0;
bool gPresetsLoaded = false;

void loadPresets() {
  if (gPresetsLoaded) return;
  gPresetsLoaded = true;
  Preferences p;
  if (!p.begin("onvif", true)) return;
  const int hp = p.getInt("hpan", -1);
  const int ht = p.getInt("htilt", -1);
  if (hp >= 0 && hp <= 180 && ht >= 0 && ht <= 180) ptz::setHome(hp, ht);
  gPresetCount = p.getInt("cnt", 0);
  if (gPresetCount < 0 || gPresetCount > kMaxPresets) gPresetCount = 0;
  for (int i = 0; i < gPresetCount; ++i) {
    char kt[12], kp[12], kl[12];
    snprintf(kt, sizeof(kt), "t%d", i);
    snprintf(kp, sizeof(kp), "p%d", i);
    snprintf(kl, sizeof(kl), "l%d", i);
    String tok = p.getString(kt, "");
    snprintf(gPresets[i].token, sizeof(gPresets[i].token), "%s", tok.c_str());
    gPresets[i].pan = p.getInt(kp, cfg::kServoHomeDeg);
    gPresets[i].tilt = p.getInt(kl, cfg::kServoHomeDeg);
  }
  p.end();
}

void savePresets() {
  Preferences p;
  if (!p.begin("onvif", false)) return;
  p.putInt("hpan", ptz::homePan());
  p.putInt("htilt", ptz::homeTilt());
  p.putInt("cnt", gPresetCount);
  for (int i = 0; i < gPresetCount; ++i) {
    char kt[12], kp[12], kl[12];
    snprintf(kt, sizeof(kt), "t%d", i);
    snprintf(kp, sizeof(kp), "p%d", i);
    snprintf(kl, sizeof(kl), "l%d", i);
    p.putString(kt, gPresets[i].token);
    p.putInt(kp, gPresets[i].pan);
    p.putInt(kl, gPresets[i].tilt);
  }
  p.end();
}

void ipString(char *out, size_t n) { snprintf(out, n, "%s", WiFi.localIP().toString().c_str()); }

void videoDims(int *w, int *h) {
  const framesize_t fs = camera::running() ? camera::frameSize() : settings::frameSize();
  switch (fs) {
    case FRAMESIZE_QVGA: *w = 320; *h = 240; break;
    case FRAMESIZE_320X320: *w = 320; *h = 320; break;
    case FRAMESIZE_CIF: *w = 400; *h = 296; break;
    case FRAMESIZE_HVGA: *w = 480; *h = 320; break;
    case FRAMESIZE_VGA: *w = 640; *h = 480; break;
    case FRAMESIZE_SVGA: *w = 800; *h = 600; break;
    case FRAMESIZE_XGA: *w = 1024; *h = 768; break;
    case FRAMESIZE_HD: *w = 1280; *h = 720; break;
    case FRAMESIZE_SXGA: *w = 1280; *h = 1024; break;
    case FRAMESIZE_UXGA: *w = 1600; *h = 1200; break;
    default: *w = 800; *h = 600; break;
  }
}

const char *findAttr(const char *elem, const char *name) {
  const char *tagEnd = strchr(elem, '>');
  char pat[32];
  snprintf(pat, sizeof(pat), "%s=\"", name);
  const size_t plen = strlen(pat);
  const char *p = elem;
  while ((p = strstr(p, pat)) != nullptr) {
    if (tagEnd != nullptr && p >= tagEnd) return nullptr;
    if (p > elem && (p[-1] == ' ' || p[-1] == '\t' || p[-1] == '\r' || p[-1] == '\n')) {
      return p + plen;
    }
    p += plen;
  }
  return nullptr;
}

double attrDouble(const char *body, const char *name, double dflt) {
  const char *p = findAttr(body, name);
  return p == nullptr ? dflt : strtod(p, nullptr);
}

// Element text: <ns:Name>VALUE</ns:Name> or <Name>VALUE</Name> (prefix-agnostic).
bool elemText(const char *body, const char *name, char *out, size_t outSize) {
  if (outSize == 0) return false;
  const size_t nlen = strlen(name);
  const char *p = body;
  while ((p = strstr(p, name)) != nullptr) {
    const bool validLeft = p > body && (p[-1] == '<' || p[-1] == ':');
    const char after = p[nlen];
    if (validLeft && (after == '>' || after == ' ')) {
      const char *gt = strchr(p + nlen, '>');
      if (gt == nullptr) return false;
      ++gt;
      const char *end = strstr(gt, "</");
      if (end == nullptr) return false;
      const size_t len = size_t(end - gt);
      if (len >= outSize) return false;
      memcpy(out, gt, len);
      out[len] = '\0';
      return true;
    }
    p += nlen;
  }
  return false;
}

// Finds first opening tag matching <prefix:tagName ...> or <tagName ...>.
const char *findElem(const char *body, const char *tagName) {
  const size_t tlen = strlen(tagName);
  const char *p = body;
  while ((p = strstr(p, tagName)) != nullptr) {
    const bool validLeft = p > body && (p[-1] == '<' || p[-1] == ':');
    const char after = p[tlen];
    if (validLeft && (after == '>' || after == ' ' || after == '/' || after == '\t' || after == '\r' || after == '\n')) {
      return p;
    }
    p += tlen;
  }
  return nullptr;
}

size_t wrapEnvelope(char *out, size_t outSize, const char *nsPrefix, const char *method,
                    const char *responseXml) {
  const char *nsUri = "http://www.onvif.org/ver10/device/wsdl";
  if (strcmp(nsPrefix, "trt") == 0) {
    nsUri = "http://www.onvif.org/ver10/media/wsdl";
  } else if (strcmp(nsPrefix, "tptz") == 0) {
    nsUri = "http://www.onvif.org/ver20/ptz/wsdl";
  }
  const int n = snprintf(
      out, outSize,
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
      "<s:Envelope xmlns:s=\"http://www.w3.org/2003/05/soap-envelope\" "
      "xmlns:tds=\"http://www.onvif.org/ver10/device/wsdl\" "
      "xmlns:trt=\"http://www.onvif.org/ver10/media/wsdl\" "
      "xmlns:tptz=\"http://www.onvif.org/ver20/ptz/wsdl\" "
      "xmlns:tt=\"http://www.onvif.org/ver10/schema\">"
      "<s:Body><%s:%sResponse xmlns:%s=\"%s\">%s</%s:%sResponse></s:Body></s:Envelope>",
      nsPrefix, method, nsPrefix, nsUri, responseXml, nsPrefix, method);
  return (n > 0 && size_t(n) < outSize) ? size_t(n) : 0;
}

// ---- Device service -------------------------------------------------------

size_t getDeviceInformation(char *out, size_t n) {
  char xml[384];
  snprintf(xml, sizeof(xml),
           "<tds:Manufacturer>ESP32xCAM</tds:Manufacturer>"
           "<tds:Model>ESP32-CAM</tds:Model>"
           "<tds:FirmwareVersion>%s</tds:FirmwareVersion>"
           "<tds:SerialNumber>%s</tds:SerialNumber>"
           "<tds:HardwareId>ESP32CAM</tds:HardwareId>",
           cfg::kServerName, wifilink::hostname());
  return wrapEnvelope(out, n, "tds", "GetDeviceInformation", xml);
}

size_t getServices(char *out, size_t n) {
  char ip[16];
  ipString(ip, sizeof(ip));
  char xml[1024];
  snprintf(xml, sizeof(xml),
           "<tds:Service><tds:Namespace>http://www.onvif.org/ver10/device/wsdl</tds:Namespace>"
           "<tds:XAddr>http://%s/onvif/device_service</tds:XAddr>"
           "<tds:Version><tt:Major>2</tt:Major><tt:Minor>5</tt:Minor></tds:Version></tds:Service>"
           "<tds:Service><tds:Namespace>http://www.onvif.org/ver10/media/wsdl</tds:Namespace>"
           "<tds:XAddr>http://%s/onvif/media_service</tds:XAddr>"
           "<tds:Version><tt:Major>2</tt:Major><tt:Minor>5</tt:Minor></tds:Version></tds:Service>"
           "<tds:Service><tds:Namespace>http://www.onvif.org/ver20/ptz/wsdl</tds:Namespace>"
           "<tds:XAddr>http://%s/onvif/ptz_service</tds:XAddr>"
           "<tds:Version><tt:Major>2</tt:Major><tt:Minor>5</tt:Minor></tds:Version></tds:Service>",
           ip, ip, ip);
  return wrapEnvelope(out, n, "tds", "GetServices", xml);
}

size_t getCapabilities(char *out, size_t n) {
  char ip[16];
  ipString(ip, sizeof(ip));
  char xml[1600];
  snprintf(xml, sizeof(xml),
           "<tds:Capabilities><tds:Device><tt:Network><tt:IPFilter>false</tt:IPFilter>"
           "<tt:ZeroConfiguration>false</tt:ZeroConfiguration><tt:IPVersion6>false</tt:IPVersion6>"
           "<tt:DynDNS>false</tt:DynDNS></tt:Network><tt:System><tt:DiscoveryResolve>false</tt:DiscoveryResolve>"
           "<tt:RemoteDiscovery>false</tt:RemoteDiscovery></tt:System><tt:IO>false</tt:IO>"
           "<tt:Security><tt:TLS1.1>false</tt:TLS1.1><tt:TLS1.2>false</tt:TLS1.2>"
           "<tt:OnboardKeyGeneration>false</tt:OnboardKeyGeneration>"
           "<tt:AccessPolicyConfig>false</tt:AccessPolicyConfig><tt:XAddr>http://%s/onvif/device_service</tt:XAddr>"
           "</tt:Security></tds:Device>"
           "<tds:Media><tt:XAddr>http://%s/onvif/media_service</tt:XAddr><tt:StreamingCapabilities>"
           "<tt:RTP_RTSP_TCP>true</tt:RTP_RTSP_TCP><tt:RTP_RTSP_UDP>true</tt:RTP_RTSP_UDP>"
           "<tt:RTSP>true</tt:RTSP></tt:StreamingCapabilities></tds:Media>"
           "<tds:PTZ><tt:XAddr>http://%s/onvif/ptz_service</tt:XAddr></tds:PTZ></tds:Capabilities>",
           ip, ip, ip);
  return wrapEnvelope(out, n, "tds", "GetCapabilities", xml);
}

// ---- Media service --------------------------------------------------------

size_t getVideoSources(char *out, size_t n) {
  int w = 0, h = 0;
  videoDims(&w, &h);
  char xml[384];
  snprintf(xml, sizeof(xml),
           "<trt:VideoSources token=\"vs_0\">"
           "<tt:Framerate>%u</tt:Framerate>"
           "<tt:Resolution><tt:Width>%d</tt:Width><tt:Height>%d</tt:Height></tt:Resolution>"
           "</trt:VideoSources>",
           unsigned(cfg::kTargetFps), w, h);
  return wrapEnvelope(out, n, "trt", "GetVideoSources", xml);
}

size_t getVideoSourceConfigurations(char *out, size_t n) {
  int w = 0, h = 0;
  videoDims(&w, &h);
  char xml[384];
  snprintf(xml, sizeof(xml),
           "<trt:Configurations token=\"vsc_0\"><tt:Name>Camera</tt:Name>"
           "<tt:UseCount>1</tt:UseCount><tt:SourceToken>vs_0</tt:SourceToken>"
           "<tt:Bounds x=\"0\" y=\"0\" width=\"%d\" height=\"%d\"/></trt:Configurations>",
           w, h);
  return wrapEnvelope(out, n, "trt", "GetVideoSourceConfigurations", xml);
}

size_t getVideoEncoderConfigurations(char *out, size_t n) {
  int w = 0, h = 0;
  videoDims(&w, &h);
  const int q = camera::running() ? camera::jpegQuality() : settings::jpegQuality();
  char xml[512];
  snprintf(xml, sizeof(xml),
           "<trt:Configurations token=\"vec_0\"><tt:Name>MJPEG</tt:Name>"
           "<tt:UseCount>1</tt:UseCount><tt:Encoding>JPEG</tt:Encoding>"
           "<tt:Resolution><tt:Width>%d</tt:Width><tt:Height>%d</tt:Height></tt:Resolution>"
           "<tt:Quality>%d</tt:Quality>"
           "<tt:RateControl><tt:FrameRateLimit>%u</tt:FrameRateLimit>"
           "<tt:EncodingInterval>1</tt:EncodingInterval><tt:BitrateLimit>4096</tt:BitrateLimit></tt:RateControl>"
           "</trt:Configurations>",
           w, h, q, unsigned(cfg::kTargetFps));
  return wrapEnvelope(out, n, "trt", "GetVideoEncoderConfigurations", xml);
}

size_t getProfiles(char *out, size_t n, bool single) {
  int w = 0, h = 0;
  videoDims(&w, &h);
  const int q = camera::running() ? camera::jpegQuality() : settings::jpegQuality();
  const char *tag = single ? "trt:Profile" : "trt:Profiles";
  char xml[1280];
  snprintf(xml, sizeof(xml),
           "<%s token=\"Profile_1\" fixed=\"true\"><tt:Name>MainStream</tt:Name>"
           "<tt:VideoSourceConfiguration token=\"vsc_0\"><tt:Name>Camera</tt:Name>"
           "<tt:UseCount>1</tt:UseCount><tt:SourceToken>vs_0</tt:SourceToken>"
           "<tt:Bounds x=\"0\" y=\"0\" width=\"%d\" height=\"%d\"/></tt:VideoSourceConfiguration>"
           "<tt:VideoEncoderConfiguration token=\"vec_0\"><tt:Name>MJPEG</tt:Name>"
           "<tt:UseCount>1</tt:UseCount><tt:Encoding>JPEG</tt:Encoding>"
           "<tt:Resolution><tt:Width>%d</tt:Width><tt:Height>%d</tt:Height></tt:Resolution>"
           "<tt:Quality>%d</tt:Quality>"
           "<tt:RateControl><tt:FrameRateLimit>%u</tt:FrameRateLimit>"
           "<tt:EncodingInterval>1</tt:EncodingInterval><tt:BitrateLimit>4096</tt:BitrateLimit></tt:RateControl>"
           "</tt:VideoEncoderConfiguration>"
           "<tt:PTZConfiguration token=\"ptz\"><tt:Name>PTZ</tt:Name><tt:UseCount>1</tt:UseCount>"
           "<tt:NodeToken>ptz</tt:NodeToken>"
           "<tt:DefaultPTZSpeed><tt:PanTilt x=\"0.5\" y=\"0.5\"/><tt:Zoom x=\"0\"/></tt:DefaultPTZSpeed>"
           "</tt:PTZConfiguration></%s>",
           tag, w, h, w, h, q, unsigned(cfg::kTargetFps), tag);
  return wrapEnvelope(out, n, "trt", single ? "GetProfile" : "GetProfiles", xml);
}

size_t getStreamUri(char *out, size_t n) {
  char ip[16];
  ipString(ip, sizeof(ip));
  char xml[384];
  snprintf(xml, sizeof(xml),
           "<trt:MediaUri><tt:Uri>rtsp://%s:%u/%s</tt:Uri>"
           "<tt:InvalidAfterConnect>false</tt:InvalidAfterConnect>"
           "<tt:InvalidAfterReboot>false</tt:InvalidAfterReboot>"
           "<tt:Timeout>PT60S</tt:Timeout></trt:MediaUri>",
           ip, unsigned(settings::rtspPort()), settings::rtspPath().c_str());
  return wrapEnvelope(out, n, "trt", "GetStreamUri", xml);
}

size_t getSnapshotUri(char *out, size_t n) {
  char ip[16];
  ipString(ip, sizeof(ip));
  char xml[256];
  snprintf(xml, sizeof(xml),
           "<trt:MediaUri><tt:Uri>http://%s/jpg</tt:Uri>"
           "<tt:InvalidAfterConnect>false</tt:InvalidAfterConnect>"
           "<tt:InvalidAfterReboot>false</tt:InvalidAfterReboot>"
           "<tt:Timeout>PT0S</tt:Timeout></trt:MediaUri>",
           ip);
  return wrapEnvelope(out, n, "trt", "GetSnapshotUri", xml);
}

// ---- PTZ service ----------------------------------------------------------

const char *ptzNodeXml() {
  return "<tptz:PTZNode token=\"ptz\"><tt:Name>PTZ</tt:Name>"
         "<tt:SupportedPTZSpaces>"
         "<tt:AbsolutePanTiltPositionSpace><tt:URI>http://www.onvif.org/ver10/tptz/PanTiltSpaces/PositionGenericSpace</tt:URI>"
         "<tt:XRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:XRange>"
         "<tt:YRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:YRange></tt:AbsolutePanTiltPositionSpace>"
         "<tt:RelativePanTiltTranslationSpace><tt:URI>http://www.onvif.org/ver10/tptz/PanTiltSpaces/TranslationGenericSpace</tt:URI>"
         "<tt:XRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:XRange>"
         "<tt:YRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:YRange></tt:RelativePanTiltTranslationSpace>"
         "<tt:ContinuousPanTiltVelocitySpace><tt:URI>http://www.onvif.org/ver10/tptz/PanTiltSpaces/VelocityGenericSpace</tt:URI>"
         "<tt:XRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:XRange>"
         "<tt:YRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:YRange></tt:ContinuousPanTiltVelocitySpace>"
         "<tt:PanTiltSpeedSpace><tt:URI>http://www.onvif.org/ver10/tptz/PanTiltSpaces/GenericSpeedSpace</tt:URI>"
         "<tt:XRange><tt:Min>0</tt:Min><tt:Max>1</tt:Max></tt:XRange></tt:PanTiltSpeedSpace>"
         "</tt:SupportedPTZSpaces>"
         "<tt:MaximumNumberOfPresets>8</tt:MaximumNumberOfPresets>"
         "<tt:HomeSupported>true</tt:HomeSupported></tptz:PTZNode>";
}

size_t getNodes(char *out, size_t n, bool single) {
  return wrapEnvelope(out, n, "tptz", single ? "GetNode" : "GetNodes", ptzNodeXml());
}

size_t getConfiguration(char *out, size_t n, bool plural) {
  const char *tag = plural ? "tptz:PTZConfigurations" : "tptz:PTZConfiguration";
  char xml[1024];
  snprintf(xml, sizeof(xml),
           "<%s token=\"ptz\"><tt:Name>PTZ</tt:Name><tt:UseCount>1</tt:UseCount>"
           "<tt:NodeToken>ptz</tt:NodeToken>"
           "<tt:DefaultPTZSpeed><tt:PanTilt x=\"0.5\" y=\"0.5\"/><tt:Zoom x=\"0\"/></tt:DefaultPTZSpeed>"
           "<tt:DefaultPTZTimeout>PT10S</tt:DefaultPTZTimeout>"
           "<tt:PanTiltLimits><tt:Range><tt:URI>http://www.onvif.org/ver10/tptz/PanTiltSpaces/PositionGenericSpace</tt:URI>"
           "<tt:XRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:XRange>"
           "<tt:YRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:YRange></tt:Range></tt:PanTiltLimits>"
           "<tt:ZoomLimits><tt:Range><tt:URI>http://www.onvif.org/ver10/tptz/ZoomSpaces/PositionGenericSpace</tt:URI>"
           "<tt:XRange><tt:Min>0</tt:Min><tt:Max>0</tt:Max></tt:XRange></tt:Range></tt:ZoomLimits></%s>",
           tag, tag);
  return wrapEnvelope(out, n, "tptz", plural ? "GetConfigurations" : "GetConfiguration", xml);
}

size_t getConfigurationOptions(char *out, size_t n) {
  static const char xml[] =
      "<tptz:PTZConfigurationOptions><tt:Spaces>"
      "<tt:AbsolutePanTiltPositionSpace><tt:URI>http://www.onvif.org/ver10/tptz/PanTiltSpaces/PositionGenericSpace</tt:URI>"
      "<tt:XRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:XRange>"
      "<tt:YRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:YRange></tt:AbsolutePanTiltPositionSpace>"
      "<tt:RelativePanTiltTranslationSpace><tt:URI>http://www.onvif.org/ver10/tptz/PanTiltSpaces/TranslationGenericSpace</tt:URI>"
      "<tt:XRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:XRange>"
      "<tt:YRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:YRange></tt:RelativePanTiltTranslationSpace>"
      "<tt:ContinuousPanTiltVelocitySpace><tt:URI>http://www.onvif.org/ver10/tptz/PanTiltSpaces/VelocityGenericSpace</tt:URI>"
      "<tt:XRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:XRange>"
      "<tt:YRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:YRange></tt:ContinuousPanTiltVelocitySpace>"
      "</tt:Spaces><tt:PTZTimeout><tt:Min>PT1S</tt:Min><tt:Max>PT60S</tt:Max></tt:PTZTimeout>"
      "</tptz:PTZConfigurationOptions>";
  return wrapEnvelope(out, n, "tptz", "GetConfigurationOptions", xml);
}

size_t getStatus(char *out, size_t n) {
  const char *moveState = ptz::moving() ? "MOVING" : "IDLE";
  char xml[512];
  snprintf(xml, sizeof(xml),
           "<tptz:PTZStatus><tt:Position><tt:PanTilt x=\"%.4f\" y=\"%.4f\"/><tt:Zoom x=\"0\"/></tt:Position>"
           "<tt:MoveStatus><tt:PanTilt>%s</tt:PanTilt><tt:Zoom>IDLE</tt:Zoom></tt:MoveStatus>"
           "<tt:UtcTime>2026-01-01T00:00:00Z</tt:UtcTime></tptz:PTZStatus>",
           posToOnvif(ptz::pan()), posToOnvif(ptz::tilt()), moveState);
  return wrapEnvelope(out, n, "tptz", "GetStatus", xml);
}

size_t getPresets(char *out, size_t n) {
  loadPresets();
  char xml[2048];
  size_t used = snprintf(xml, sizeof(xml),
                         "<tptz:Preset token=\"home\"><tt:Name>Home</tt:Name>"
                         "<tt:PTZPosition><tt:PanTilt x=\"%.4f\" y=\"%.4f\"/><tt:Zoom x=\"0\"/>"
                         "</tt:PTZPosition></tptz:Preset>",
                         posToOnvif(ptz::homePan()), posToOnvif(ptz::homeTilt()));
  for (int i = 0; i < gPresetCount && used + 280 < sizeof(xml); ++i) {
    used += snprintf(xml + used, sizeof(xml) - used,
                     "<tptz:Preset token=\"%s\"><tt:Name>%s</tt:Name>"
                     "<tt:PTZPosition><tt:PanTilt x=\"%.4f\" y=\"%.4f\"/><tt:Zoom x=\"0\"/>"
                     "</tt:PTZPosition></tptz:Preset>",
                     gPresets[i].token, gPresets[i].token, posToOnvif(gPresets[i].pan),
                     posToOnvif(gPresets[i].tilt));
  }
  return wrapEnvelope(out, n, "tptz", "GetPresets", xml);
}

size_t absoluteMove(char *out, size_t n, const char *body) {
  const char *p = findElem(body, "AbsoluteMove");
  if (p == nullptr) return 0;
  const char *pt = findElem(p, "PanTilt");
  if (pt == nullptr) return 0;
  ptz::setPanTilt(onvifToDeg(float(attrDouble(pt, "x", 0.0))),
                  onvifToDeg(float(attrDouble(pt, "y", 0.0))));
  return wrapEnvelope(out, n, "tptz", "AbsoluteMove", "");
}

size_t relativeMove(char *out, size_t n, const char *body) {
  const char *p = findElem(body, "RelativeMove");
  if (p == nullptr) return 0;
  const char *pt = findElem(p, "PanTilt");
  if (pt == nullptr) return 0;
  const int dx = int(attrDouble(pt, "x", 0.0) * 90.0);
  const int dy = int(attrDouble(pt, "y", 0.0) * 90.0);
  ptz::setPanTilt(ptz::pan() + dx, ptz::tilt() + dy);
  return wrapEnvelope(out, n, "tptz", "RelativeMove", "");
}

size_t continuousMove(char *out, size_t n, const char *body) {
  const char *p = findElem(body, "ContinuousMove");
  if (p == nullptr) return 0;
  const char *v = findElem(p, "Velocity");
  const char *pt = findElem(v != nullptr ? v : p, "PanTilt");
  if (pt == nullptr) return 0;
  ptz::continuous(float(attrDouble(pt, "x", 0.0)), float(attrDouble(pt, "y", 0.0)));
  return wrapEnvelope(out, n, "tptz", "ContinuousMove", "");
}

size_t stopMove(char *out, size_t n, const char *body) {
  if (findElem(body, "Stop") == nullptr) return 0;
  ptz::stop();
  return wrapEnvelope(out, n, "tptz", "Stop", "");
}

size_t gotoHomePosition(char *out, size_t n, const char *body) {
  if (findElem(body, "GotoHomePosition") == nullptr) return 0;
  ptz::home();
  return wrapEnvelope(out, n, "tptz", "GotoHomePosition", "");
}

size_t setHomePosition(char *out, size_t n, const char *body) {
  if (findElem(body, "SetHomePosition") == nullptr) return 0;
  loadPresets();
  ptz::setHome(ptz::pan(), ptz::tilt());
  savePresets();
  return wrapEnvelope(out, n, "tptz", "SetHomePosition", "");
}

size_t gotoPreset(char *out, size_t n, const char *body) {
  if (findElem(body, "GotoPreset") == nullptr) return 0;
  loadPresets();
  char tok[24] = "home";
  elemText(body, "PresetToken", tok, sizeof(tok));
  if (strcmp(tok, "home") == 0) {
    ptz::home();
  } else {
    for (int i = 0; i < gPresetCount; ++i) {
      if (strcmp(gPresets[i].token, tok) == 0) {
        ptz::setPanTilt(gPresets[i].pan, gPresets[i].tilt);
        break;
      }
    }
  }
  return wrapEnvelope(out, n, "tptz", "GotoPreset", "");
}

size_t setPreset(char *out, size_t n, const char *body) {
  if (findElem(body, "SetPreset") == nullptr) return 0;
  loadPresets();
  char tok[24] = "";
  if (!elemText(body, "PresetToken", tok, sizeof(tok)) || tok[0] == '\0') {
    if (!elemText(body, "PresetName", tok, sizeof(tok)) || tok[0] == '\0') {
      snprintf(tok, sizeof(tok), "p%d", gPresetCount + 1);
    }
  }
  bool updated = false;
  for (int i = 0; i < gPresetCount; ++i) {
    if (strcmp(gPresets[i].token, tok) == 0) {
      gPresets[i].pan = ptz::pan();
      gPresets[i].tilt = ptz::tilt();
      updated = true;
      break;
    }
  }
  if (!updated && gPresetCount < kMaxPresets) {
    Preset &p = gPresets[gPresetCount++];
    snprintf(p.token, sizeof(p.token), "%s", tok);
    p.pan = ptz::pan();
    p.tilt = ptz::tilt();
  }
  savePresets();
  char xml[64];
  snprintf(xml, sizeof(xml), "<tptz:PresetToken>%s</tptz:PresetToken>", tok);
  return wrapEnvelope(out, n, "tptz", "SetPreset", xml);
}

size_t removePreset(char *out, size_t n, const char *body) {
  if (findElem(body, "RemovePreset") == nullptr) return 0;
  loadPresets();
  char tok[24] = "";
  if (elemText(body, "PresetToken", tok, sizeof(tok))) {
    for (int i = 0; i < gPresetCount; ++i) {
      if (strcmp(gPresets[i].token, tok) == 0) {
        memmove(&gPresets[i], &gPresets[i + 1], size_t(gPresetCount - i - 1) * sizeof(Preset));
        --gPresetCount;
        savePresets();
        break;
      }
    }
  }
  return wrapEnvelope(out, n, "tptz", "RemovePreset", "");
}

}  // namespace

size_t handle(const char *soapAction, const uint8_t *body, size_t bodyLen, char *out,
              size_t outSize) {
  static char *req = nullptr;
  if (req == nullptr) req = static_cast<char *>(memcaps::malloc(3200));
  if (req == nullptr || bodyLen >= 3200) return 0;
  memcpy(req, body, bodyLen);
  req[bodyLen] = '\0';

  if (findElem(req, "GetDeviceInformation") != nullptr) return getDeviceInformation(out, outSize);
  if (findElem(req, "GetServiceCapabilities") != nullptr) {
    return wrapEnvelope(out, outSize, "tds", "GetServiceCapabilities",
                        "<tds:Capabilities><tds:System/><tds:Security/></tds:Capabilities>");
  }
  if (findElem(req, "GetCapabilities") != nullptr) return getCapabilities(out, outSize);
  if (findElem(req, "GetServices") != nullptr) return getServices(out, outSize);

  // Media service
  if (findElem(req, "GetVideoSources") != nullptr) return getVideoSources(out, outSize);
  if (findElem(req, "GetVideoSourceConfigurations") != nullptr) {
    return getVideoSourceConfigurations(out, outSize);
  }
  if (findElem(req, "GetVideoEncoderConfigurations") != nullptr) {
    return getVideoEncoderConfigurations(out, outSize);
  }
  if (findElem(req, "GetProfiles") != nullptr) return getProfiles(out, outSize, false);
  if (findElem(req, "GetProfile") != nullptr) return getProfiles(out, outSize, true);
  if (findElem(req, "GetStreamUri") != nullptr) return getStreamUri(out, outSize);
  if (findElem(req, "GetSnapshotUri") != nullptr) return getSnapshotUri(out, outSize);

  // PTZ service
  size_t n = 0;
  if ((n = absoluteMove(out, outSize, req)) != 0) return n;
  if ((n = relativeMove(out, outSize, req)) != 0) return n;
  if ((n = continuousMove(out, outSize, req)) != 0) return n;
  if ((n = stopMove(out, outSize, req)) != 0) return n;
  if ((n = gotoHomePosition(out, outSize, req)) != 0) return n;
  if ((n = setHomePosition(out, outSize, req)) != 0) return n;
  if (findElem(req, "GetNodes") != nullptr) return getNodes(out, outSize, false);
  if (findElem(req, "GetNode") != nullptr) return getNodes(out, outSize, true);
  if (findElem(req, "GetConfigurationOptions") != nullptr) return getConfigurationOptions(out, outSize);
  if (findElem(req, "GetConfigurations") != nullptr) return getConfiguration(out, outSize, true);
  if (findElem(req, "GetConfiguration") != nullptr) return getConfiguration(out, outSize, false);
  if (findElem(req, "GetStatus") != nullptr) return getStatus(out, outSize);
  if (findElem(req, "GetPresets") != nullptr) return getPresets(out, outSize);
  if ((n = gotoPreset(out, outSize, req)) != 0) return n;
  if ((n = setPreset(out, outSize, req)) != 0) return n;
  if ((n = removePreset(out, outSize, req)) != 0) return n;

  // Common metadata / empty-ack calls
  static const char *const kEmptyAcks[] = {
      "GetEndpointReference", "GetScopes", "GetSystemDateAndTime", "GetWsdlUrl",
  };
  for (const char *m : kEmptyAcks) {
    if (findElem(req, m) != nullptr) return wrapEnvelope(out, outSize, "tds", m, "");
  }
  (void)soapAction;
  return 0;
}

}  // namespace onvif
