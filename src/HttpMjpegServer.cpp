#include <WiFi.h>

#include "HttpMjpegServer.h"

#include <esp_system.h>
#include <esp32-hal-log.h>
#include <esp_heap_caps.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Auth.h"
#include "Camera.h"
#include "Flashlight.h"
#include "Onvif.h"
#include "Ptz.h"
#include "Settings.h"
#include "mem_caps.h"
#include "webpage.h"

namespace {

constexpr uint32_t kRequestTimeoutMs = 5000;
constexpr uint32_t kNoFrameTimeoutMs = 10000;
constexpr char kBoundary[] = "esp32camframe";
constexpr char kBusy[] = "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";

bool startsWith(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

// "GET /path " or "GET /path?query"
bool isGet(const char *request, const char *path) {
  if (!startsWith(request, "GET ")) return false;
  const size_t n = strlen(path);
  return strncmp(request + 4, path, n) == 0 && (request[4 + n] == ' ' || request[4 + n] == '?');
}

// Value of `name=` in the request query string, or nullptr. Copied into `out`
// (NUL-terminated, truncated at `cap`).
const char *queryParam(const char *request, const char *name, char *out, size_t cap) {
  const char *q = strchr(request, '?');
  if (q == nullptr) return nullptr;
  const size_t n = strlen(name);
  const char *p = q + 1;
  while (*p != '\0' && *p != ' ') {
    if (strncmp(p, name, n) == 0 && p[n] == '=') {
      p += n + 1;
      size_t i = 0;
      while (*p != '\0' && *p != '&' && *p != ' ' && i + 1 < cap) {
        if (*p == '%' && isxdigit(uint8_t(p[1])) && isxdigit(uint8_t(p[2]))) {
          auto hex = [](char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; };
          out[i++] = char(hex(p[1]) * 16 + hex(p[2]));
          p += 3;
        } else {
          out[i++] = *p++;
        }
      }
      out[i] = '\0';
      return out;
    }
    while (*p != '&' && *p != ' ' && *p != '\0') ++p;  // skip this pair
    if (*p == '&') ++p;                               // continue after it
  }
  return nullptr;
}

// "Authorization: <scheme> <credentials>" header value, as a view into `req`.
std::string_view authHeader(const char *req) {
  const char *a = strstr(req, "Authorization:");
  if (a == nullptr) return {};
  const char *v = a + 14;
  const char *e = strstr(v, "\r\n");
  const size_t n = e != nullptr ? size_t(e - v) : strlen(v);
  std::string_view s(v, n);
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
  return s;
}

// Persists a framesize then applies it live; rolls back when the sensor
// rejects the value so settings and hardware never disagree.
bool applyFrameSize(int fs) {
  if (!settings::setFrameSize(fs)) return false;
  if (camera::running() && !camera::setFrameSize(settings::frameSize())) {
    settings::setFrameSize(int(camera::frameSize()));
    return false;
  }
  return true;
}

bool applyQuality(int q) {
  if (!settings::setJpegQuality(q)) return false;
  if (camera::running() && !camera::setQuality(settings::jpegQuality())) {
    settings::setJpegQuality(camera::jpegQuality());
    return false;
  }
  return true;
}

const char *frameSizeName(int fs) {
  switch (framesize_t(fs)) {
    case FRAMESIZE_QVGA: return "QVGA 320x240";
    case FRAMESIZE_320X320: return "320x320";
    case FRAMESIZE_CIF: return "CIF 400x296";
    case FRAMESIZE_HVGA: return "HVGA 480x320";
    case FRAMESIZE_VGA: return "VGA 640x480";
    case FRAMESIZE_SVGA: return "SVGA 800x600";
    case FRAMESIZE_XGA: return "XGA 1024x768";
    case FRAMESIZE_HD: return "HD 1280x720";
    case FRAMESIZE_SXGA: return "SXGA 1280x1024";
    case FRAMESIZE_UXGA: return "UXGA 1600x1200";
    default: return "?";
  }
}

// Sensor output dimensions for a framesize (0,0 when unknown).
void frameSizeDims(int fs, int *w, int *h) {
  *w = *h = 0;
  switch (framesize_t(fs)) {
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
    default: break;
  }
}

// JSON description of the adjustable settings (never exposes the password).
size_t settingsJson(char *out, size_t cap) {
  static const int kSizes[] = {FRAMESIZE_QVGA,  FRAMESIZE_320X320, FRAMESIZE_CIF,
                               FRAMESIZE_HVGA,  FRAMESIZE_VGA,      FRAMESIZE_SVGA,
                               FRAMESIZE_XGA,   FRAMESIZE_HD,      FRAMESIZE_SXGA,
                               FRAMESIZE_UXGA};
  int n = snprintf(out, cap,
                   "{\"frameSize\":%d,\"frameSizeName\":\"%s\",\"quality\":%d,\"auth\":%s,"
                   "\"user\":\"%s\",\"rtspPort\":%u,\"rtspPath\":\"%s\",\"targetFps\":%u,"
                   "\"panPin\":%d,\"tiltPin\":%d,"
                   "\"maxFrameSize\":%d,\"psram\":%s,"
                   "\"frameSizes\":[",
                   int(camera::running() ? camera::frameSize() : settings::frameSize()),
                   frameSizeName(int(camera::running() ? camera::frameSize() : settings::frameSize())),
                   camera::running() ? camera::jpegQuality() : settings::jpegQuality(),
                   settings::streamAuth() ? "true" : "false", settings::rtspUser().c_str(),
                   unsigned(settings::rtspPort()), settings::rtspPath().c_str(),
                   unsigned(settings::targetFps()), settings::panPin(), settings::tiltPin(),
                   int(settings::maxFrameSize()),
                   memcaps::hasPsram() ? "true" : "false");
  for (size_t i = 0; i < sizeof(kSizes) / sizeof(kSizes[0]) && size_t(n) < cap; ++i) {
    n += snprintf(out + n, cap - size_t(n), "%s{\"v\":%d,\"n\":\"%s\"}", i == 0 ? "" : ",", kSizes[i],
                  frameSizeName(kSizes[i]));
  }
  if (size_t(n) < cap) n += snprintf(out + n, cap - size_t(n), "]}");
  return size_t(n);
}

}  // namespace

bool HttpMjpegServer::begin() {
  listener_ = net::listenTcp(cfg::kHttpPort, int(cfg::kMaxHttpClients));
  if (!listener_) return false;
  log_i("HTTP server on port %u (/mjpeg, /jpg)", unsigned(cfg::kHttpPort));
  return true;
}

void HttpMjpegServer::end() {
  for (Client &c : clients_) close(c);
  listener_.reset();
}

bool HttpMjpegServer::wantsFrames() const {
  for (const Client &c : clients_) {
    if (c.sock.valid() && (c.mode == Mode::kStream || c.mode == Mode::kSnapshot)) return true;
  }
  return false;
}

void HttpMjpegServer::close(Client &c, const char *why) {
  if (why != nullptr && (c.mode == Mode::kStream || c.mode == Mode::kSnapshot)) {
    log_w("video client dropped: %s", why);
  }
  c.out.clear();  // first: it may point into the frame slot
  c.frame.reset();
  c.sock.reset();
  c.mode = Mode::kRequest;
  c.rxLen = 0;
  memcaps::free(c.onvifBody);
  c.onvifBody = nullptr;
  c.onvifLen = 0;
  c.onvifGot = 0;
}

void HttpMjpegServer::acceptClients(uint32_t nowMs) {
  for (;;) {
    net::Socket s = net::acceptClient(listener_, nullptr);
    if (!s) return;
    Client *slot = nullptr;
    for (Client &c : clients_) {
      if (!c.sock.valid()) {
        slot = &c;
        break;
      }
    }
    if (slot == nullptr) {
      net::sendSome(s, kBusy, sizeof(kBusy) - 1);
      continue;  // Socket destructor closes it
    }
    slot->sock = static_cast<net::Socket &&>(s);
    slot->mode = Mode::kRequest;
    slot->rxLen = 0;
    slot->lastSequence = 0;
    slot->sinceMs = nowMs;
  }
}

void HttpMjpegServer::handleRequest(Client &c, FrameHub &hub, size_t rtspSessions) {
  char response[768];
  int n = 0;
  // Stream protection (settings): HTTP Basic, same credentials as RTSP Digest.
  // The browser prompts once and then every fetch/<img> carries the header.
  // POST /onvif/ stays open: NVR/ONVIF clients cannot do HTTP auth and the
  // endpoint exposes metadata only, never the video.
  if (settings::streamAuth() && !startsWith(c.rx, "POST /onvif/") &&
      !auth::basicOk(authHeader(c.rx), settings::rtspUser(), settings::rtspPass())) {
    static const char unauth[] =
        "HTTP/1.1 401 Unauthorized\r\nWWW-Authenticate: Basic realm=\"esp32xcam\"\r\n"
        "Connection: close\r\nContent-Length: 0\r\n\r\n";
    c.out.append(unauth, sizeof(unauth) - 1);
    c.mode = Mode::kClosing;
    return;
  }
  if (isGet(c.rx, "/status")) {
    const FrameHub::Stats &t = hub.peekTotals();
    int iw = 0, ih = 0;
    frameSizeDims(int(camera::running() ? camera::frameSize() : settings::frameSize()), &iw, &ih);
    char body[640];
    const int b = snprintf(body, sizeof(body),
                           "{\"camera\":{\"running\":%s,\"pid\":\"0x%04x\",\"initError\":%d},"
                           "\"frames\":{\"captured\":%lu,\"lastSize\":%u,\"captureFailed\":%lu,"
                           "\"rtpRejected\":%lu,\"noFreeSlot\":%lu,\"grabStalls\":%lu,"
                           "\"maxGrabMs\":%lu,\"lastJpegError\":\"%s\"},"
                           "\"mem\":{\"heap\":%u,\"psram\":%u},"
                           "\"net\":{\"rssi\":%d,\"channel\":%d,\"txPower\":%d,\"rtspSessions\":%u},"
                           "\"sys\":{\"uptimeS\":%lu,\"ip\":\"%s\",\"mac\":\"%s\",\"resetReason\":%d},"
                           "\"ptz\":{\"running\":%s,\"pan\":%d,\"tilt\":%d,"
                           "\"panPin\":%d,\"tiltPin\":%d},"
                           "\"flash\":{\"running\":%s,\"on\":%s},"
                           "\"image\":{\"frameSize\":%d,\"quality\":%d,\"auth\":%s,"
                           "\"rtspPort\":%u,\"rtspPath\":\"%s\",\"fps\":%u,\"w\":%d,\"h\":%d}}\n",
                           camera::running() ? "true" : "false", unsigned(camera::sensorPid()),
                           camera::lastInitError(), static_cast<unsigned long>(t.captured),
                           unsigned(t.lastSize), static_cast<unsigned long>(t.captureFailed),
                           static_cast<unsigned long>(t.rtpRejected),
                           static_cast<unsigned long>(t.noFreeSlot),
                           static_cast<unsigned long>(t.grabStalls),
                           static_cast<unsigned long>(t.maxGrabMs),
                           rtpjpeg::toString(hub.lastJpegError()),
                           unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                           unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)), WiFi.RSSI(), int(WiFi.channel()),
                           int(WiFi.getTxPower()), unsigned(rtspSessions),
                           static_cast<unsigned long>(millis() / 1000), WiFi.localIP().toString().c_str(),
                           WiFi.macAddress().c_str(), int(esp_reset_reason()), ptz::running() ? "true" : "false",
                           ptz::pan(), ptz::tilt(), settings::panPin(), settings::tiltPin(),
                           flashlight::running() ? "true" : "false",
                           flashlight::on() ? "true" : "false",
                           int(camera::running() ? camera::frameSize() : settings::frameSize()),
                           camera::running() ? camera::jpegQuality() : settings::jpegQuality(),
                           settings::streamAuth() ? "true" : "false",
                           unsigned(settings::rtspPort()), settings::rtspPath().c_str(),
                           unsigned(settings::targetFps()), iw, ih);
    n = snprintf(response, sizeof(response),
                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n"
                 "Content-Length: %d\r\n\r\n%s",
                 b, body);
    c.mode = Mode::kClosing;
  } else if (isGet(c.rx, "/ptz/home")) {
    ptz::home();
    const int b = snprintf(response + 200, sizeof(response) - 200,
                           "{\"pan\":%d,\"tilt\":%d}\n", ptz::pan(), ptz::tilt());
    n = snprintf(response, 200,
                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n"
                 "Content-Length: %d\r\n\r\n",
                 b);
    memcpy(response + n, response + 200, size_t(b));
    n += b;
    c.mode = Mode::kClosing;
  } else if (isGet(c.rx, "/ptz")) {
    const char *q = strstr(c.rx, "/ptz?");
    if (q != nullptr) {
      const char *pp = strstr(q, "pan=");
      const char *tt = strstr(q, "tilt=");
      const char *pv = strstr(q, "panvel=");
      const char *tv = strstr(q, "tiltvel=");
      if (pp != nullptr) ptz::setPan(atoi(pp + 4));
      if (tt != nullptr) ptz::setTilt(atoi(tt + 5));
      if (pv != nullptr || tv != nullptr) {
        ptz::continuous(pv != nullptr ? float(atof(pv + 7)) : 0.0f,
                        tv != nullptr ? float(atof(tv + 9)) : 0.0f);
      }
    }
    const int b = snprintf(response + 200, sizeof(response) - 200,
                           "{\"pan\":%d,\"tilt\":%d}\n", ptz::pan(), ptz::tilt());
    n = snprintf(response, 200,
                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n"
                 "Content-Length: %d\r\n\r\n",
                 b);
    memcpy(response + n, response + 200, size_t(b));
    n += b;
    c.mode = Mode::kClosing;
  } else if (isGet(c.rx, "/flashlight")) {
    // GET /flashlight        -> {"running":bool,"on":bool}
    // GET /flashlight?on=0|1 -> sets the LED, same JSON reply
    const char *on = strstr(c.rx, "on=");
    if (on != nullptr) flashlight::set(atoi(on + 3) != 0);
    const int b = snprintf(response + 200, sizeof(response) - 200,
                           "{\"running\":%s,\"on\":%s}\n",
                           flashlight::running() ? "true" : "false",
                           flashlight::on() ? "true" : "false");
    n = snprintf(response, 200,
                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n"
                 "Content-Length: %d\r\n\r\n",
                 b);
    memcpy(response + n, response + 200, size_t(b));
    n += b;
    c.mode = Mode::kClosing;
  } else if (startsWith(c.rx, "POST /onvif/")) {
    if (c.onvifBody == nullptr) {
      c.onvifBody = (uint8_t *)memcaps::malloc(3072);
      if (c.onvifBody == nullptr) {
        static const char e[] = "HTTP/1.1 500 Internal Server Error\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
        net::sendSome(c.sock, e, sizeof(e) - 1);
        close(c);
        return;
      }
    }
    const char *cl = strstr(c.rx, "Content-Length:");
    c.onvifLen = cl != nullptr ? uint16_t(atoi(cl + 15)) : 0;
    const char *he = strstr(c.rx, "\r\n\r\n");
    const size_t hdrEnd = he != nullptr ? size_t(he - c.rx) + 4 : c.rxLen;
    size_t already = c.rxLen > hdrEnd ? c.rxLen - hdrEnd : 0;
    if (already > 3072) already = 3072;
    memcpy(c.onvifBody, c.rx + hdrEnd, already);
    c.onvifGot = uint16_t(already);
    c.rxLen = 0;
    c.mode = Mode::kOnvifRx;
    return;
  } else if (isGet(c.rx, "/settings")) {
    // GET /settings                        -> current values as JSON
    // GET /settings?framesize=N&quality=N   -> apply + persist (live)
    // GET /settings?auth=0|1&user=..&pass=.. -> protection toggle + credentials
    char val[80];
    bool ok = true;
    const char *p;
    if ((p = queryParam(c.rx, "framesize", val, sizeof(val))) != nullptr) ok = applyFrameSize(atoi(p));
    if (ok && (p = queryParam(c.rx, "quality", val, sizeof(val))) != nullptr) ok = applyQuality(atoi(p));
    if (ok && (p = queryParam(c.rx, "auth", val, sizeof(val))) != nullptr) {
      settings::setStreamAuth(atoi(p) != 0);
    }
    if (ok && (p = queryParam(c.rx, "rtspport", val, sizeof(val))) != nullptr) {
      const int oldPort = settings::rtspPort();
      if (!settings::setRtspPort(atoi(p))) {
        ok = false;
      } else if (rtspRebind_ && !rtspRebind_()) {
        settings::setRtspPort(oldPort);  // keep settings and listener in sync
        rtspRebind_();
        ok = false;
      }
    }
    if (ok && (p = queryParam(c.rx, "path", val, sizeof(val))) != nullptr) {
      ok = settings::setRtspPath(String(p));
    }
    if (ok && (p = queryParam(c.rx, "fps", val, sizeof(val))) != nullptr) {
      ok = settings::setTargetFps(atoi(p));
    }
    if (ok) {
      char pv[16], tv[16];
      const char *pp = queryParam(c.rx, "panpin", pv, sizeof(pv));
      const char *tp = queryParam(c.rx, "tiltpin", tv, sizeof(tv));
      if (pp != nullptr || tp != nullptr) {
        const int pan = pp != nullptr ? atoi(pp) : settings::panPin();
        const int tilt = tp != nullptr ? atoi(tp) : settings::tiltPin();
        if (!settings::setServoPins(pan, tilt)) {
          ok = false;
        } else {
          ptz::end();
          ptz::begin();  // re-attach LEDC on the new GPIOs and re-home
        }
      }
    }
    if (ok && queryParam(c.rx, "factory", val, sizeof(val)) != nullptr) {
      settings::factoryReset();
      ptz::end();
      ptz::begin();
    }
    if (ok && queryParam(c.rx, "reboot", val, sizeof(val)) != nullptr) {
      const char ack[] = "{\"rebooting\":true}";
      n = snprintf(response, sizeof(response),
                   "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                   "Connection: close\r\nContent-Length: %u\r\n\r\n%s",
                   unsigned(sizeof(ack) - 1), ack);
      c.out.append(response, size_t(n));
      c.mode = Mode::kClosing;
      // Reboot shortly after: gives the ACK a chance to flush first.
      rebootAtMs_ = millis() + 300;
      return;
    }
    if (ok) {
      // user and pass are applied together when either is present
      char u[40], pw[64];
      const char *us = queryParam(c.rx, "user", u, sizeof(u));
      const char *ps = queryParam(c.rx, "pass", pw, sizeof(pw));
      if (us != nullptr || ps != nullptr) {
        settings::setCredentials(us != nullptr ? String(us) : settings::rtspUser(),
                                 ps != nullptr ? String(ps) : settings::rtspPass());
      }
    }
    char body[1024];
    const size_t bl = settingsJson(body, sizeof(body));
    if (!ok || bl == 0 || bl >= sizeof(body)) {
      n = snprintf(response, sizeof(response),
                   "HTTP/1.1 400 Bad Request\r\nContent-Type: application/json\r\n"
                   "Connection: close\r\nContent-Length: 13\r\n\r\n{\"ok\":false}");
    } else {
      n = snprintf(response, sizeof(response),
                   "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n"
                   "Content-Length: %u\r\n\r\n",
                   unsigned(bl));
      c.out.append(response, size_t(n));
      c.out.append(body, bl);
      c.mode = Mode::kClosing;
      return;
    }
  } else if (isGet(c.rx, "/mjpeg")) {
    n = snprintf(response, sizeof(response),
                 "HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=%s\r\n"
                 "Cache-Control: no-store\r\nConnection: close\r\nAccess-Control-Allow-Origin: *\r\n\r\n",
                 kBoundary);
    c.mode = Mode::kStream;
  } else if (isGet(c.rx, "/jpg")) {
    c.mode = Mode::kSnapshot;  // headers go out with the frame (Content-Length)
    return;
  } else if (isGet(c.rx, "/")) {
    // Full control page from PROGMEM: header first, page bytes zero-copy as the
    // outbox's external span (must stay valid until flushed -> static storage).
    const int hn = snprintf(response, sizeof(response),
                            "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                            "Cache-Control: no-store\r\nConnection: close\r\n"
                            "Content-Length: %u\r\n\r\n",
                            unsigned(sizeof(kIndexHtml) - 1));
    c.out.append(response, size_t(hn));
    c.out.appendExternal(reinterpret_cast<const uint8_t *>(kIndexHtml),
                         sizeof(kIndexHtml) - 1);
    c.mode = Mode::kClosing;
    return;
  } else {
    const bool get = startsWith(c.rx, "GET ");
    n = snprintf(response, sizeof(response), "HTTP/1.1 %s\r\nConnection: close\r\nContent-Length: 0\r\n\r\n",
                 get ? "404 Not Found" : "405 Method Not Allowed");
    c.mode = Mode::kClosing;
  }
  if (n <= 0 || size_t(n) >= sizeof(response) || !c.out.append(response, size_t(n))) {
    log_e("HTTP response does not fit");
    c.out.clear();
    c.mode = Mode::kClosing;
  }
}

void HttpMjpegServer::queueFrame(Client &c, FrameHub &hub) {
  c.frame.reset();
  FrameRef f = hub.latestAfter(c.lastSequence);
  if (!f) return;
  char header[200];
  int n;
  if (c.mode == Mode::kStream) {
    // The CRLF ending the previous part is sent as the start of the next
    // delimiter ("\r\n--boundary"), RFC 2046 5.1.1: the JPEG bytes are queued
    // zero-copy and must be the last item of the outbox.
    n = snprintf(header, sizeof(header),
                 "%s--%s\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\nX-Timestamp-Us: %llu\r\n\r\n",
                 c.lastSequence != 0 ? "\r\n" : "", kBoundary, unsigned(f->length),
                 static_cast<unsigned long long>(f->captureUs));
  } else {
    n = snprintf(header, sizeof(header),
                 "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n"
                 "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                 unsigned(f->length));
    c.mode = Mode::kClosing;
  }
  if (n <= 0 || size_t(n) >= sizeof(header) || !c.out.append(header, size_t(n))) {
    c.mode = Mode::kClosing;
    return;
  }
  c.lastSequence = f->sequence;
  c.frame = static_cast<FrameRef &&>(f);
  c.out.appendExternal(c.frame->data, c.frame->length);
}

void HttpMjpegServer::pollClient(Client &c, uint32_t nowMs, FrameHub &hub, size_t rtspSessions) {
  // Read the request; afterwards just drain input to notice a closed peer.
  for (;;) {
    char scratch[64];
    const bool collecting = c.mode == Mode::kRequest;
    const bool onvifRx = c.mode == Mode::kOnvifRx;
    char *dst = collecting ? c.rx + c.rxLen
                           : onvifRx ? (char *)(c.onvifBody + c.onvifGot) : scratch;
    size_t room = collecting ? sizeof(c.rx) - 1 - c.rxLen
                             : onvifRx ? 3072 - c.onvifGot : sizeof(scratch);
    if (room == 0) {
      close(c, "rx buffer full");
      return;
    }
    const net::IoResult r = net::recvSome(c.sock, dst, room);
    if (r.status == net::IoStatus::kWouldBlock) break;
    if (r.status != net::IoStatus::kOk) {
      close(c, r.status == net::IoStatus::kClosed ? "peer closed" : "recv error");
      return;
    }
    if (collecting) c.rxLen += r.bytes;
    if (onvifRx) c.onvifGot += uint16_t(r.bytes);
  }

  if (c.mode == Mode::kOnvifRx && c.onvifLen > 0 && c.onvifGot >= c.onvifLen) {
    const char *action = strstr(c.rx, "SOAPAction:");
    char actBuf[96] = "";
    if (action != nullptr) {
      const char *q1 = strchr(action + 10, '"');
      const char *q2 = q1 != nullptr ? strchr(q1 + 1, '"') : nullptr;
      if (q1 != nullptr && q2 != nullptr && q2 - q1 - 1 < int(sizeof(actBuf))) {
        memcpy(actBuf, q1 + 1, size_t(q2 - q1 - 1));
      }
    }
    // Render the SOAP body into a scratch buffer, then send headers+body.
    static uint8_t *soap = nullptr;
    if (soap == nullptr) soap = (uint8_t *)memcaps::malloc(6144);
    if (soap == nullptr) { close(c); return; }
    const size_t rn = onvif::handle(actBuf[0] ? actBuf : nullptr,
                                    c.onvifBody, c.onvifLen, (char *)soap, 3800);
    if (rn == 0) {
      static const char err[] =
          "HTTP/1.1 500 Internal Server Error\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
      c.out.append(err, sizeof(err) - 1);
      c.mode = Mode::kClosing;
      return;
    }
    char hdr[192];
    const int hn = snprintf(hdr, sizeof(hdr),
                            "HTTP/1.1 200 OK\r\nContent-Type: application/soap+xml\r\n"
                            "Connection: close\r\nContent-Length: %u\r\n\r\n",
                            unsigned(rn));
    c.out.append(hdr, size_t(hn));
    c.out.append(soap, rn);
    c.mode = Mode::kClosing;
    return;
  }

  if (c.mode == Mode::kRequest) {
    c.rx[c.rxLen] = '\0';
    if (strstr(c.rx, "\r\n\r\n") != nullptr) {
      handleRequest(c, hub, rtspSessions);
    } else if (nowMs - c.sinceMs > kRequestTimeoutMs) {
      close(c);
      return;
    }
  }

  // Next frame only once the previous one is completely sent.
  if ((c.mode == Mode::kStream || c.mode == Mode::kSnapshot) && c.out.empty()) {
    const uint32_t before = c.lastSequence;
    queueFrame(c, hub);
    if (c.lastSequence != before) {
      c.sinceMs = nowMs;
    } else if (nowMs - c.sinceMs > kNoFrameTimeoutMs) {
      log_w("HTTP client dropped: no camera frame for %u s", unsigned(kNoFrameTimeoutMs / 1000));
      close(c);
      return;
    }
  }

  // Video clients get a much longer stall budget than plain requests: a few
  // seconds of TCP backpressure (crowded 2.4 GHz, weak antenna) must degrade
  // the stream, not kill it — a dropped MJPEG client freezes the picture
  // forever because browsers never retry a dead <img> stream.
  const bool isVideo = c.mode == Mode::kStream || c.mode == Mode::kSnapshot;
  const uint32_t stallMs = isVideo ? 10000 : cfg::kSendStallTimeoutMs;
  switch (c.out.flush(c.sock, nowMs, stallMs)) {
    case net::FlushResult::kFailed:
      close(c, "tcp send stall/error");
      return;
    case net::FlushResult::kDone:
      if (c.mode == Mode::kClosing) close(c);
      break;
    case net::FlushResult::kPending:
      break;
  }
}

void HttpMjpegServer::poll(uint32_t nowMs, FrameHub &hub, size_t rtspSessions) {
  if (rebootAtMs_ != 0 && (int32_t)(millis() - rebootAtMs_) >= 0) {
    ESP.restart();
  }
  if (!listener_) return;
  acceptClients(nowMs);
  for (Client &c : clients_) {
    if (c.sock.valid()) pollClient(c, nowMs, hub, rtspSessions);
  }
}
