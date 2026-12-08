#include <Arduino.h>
#include <Update.h>
#include <esp_ota_ops.h>

#include "OtaServer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Auth.h"
#include "HttpQuery.h"
#include "Supervisor.h"
#include "config.h"

// Arduino-ESP32 hook (esp32-hal-misc.c): defer the OTA verification that
// initArduino() would otherwise perform immediately at boot.
extern "C" bool verifyRollbackLater() { return true; }

namespace {

constexpr uint32_t kIdleTimeoutMs = 15000;
constexpr char kPage[] =
    "<!DOCTYPE html><html><head><title>ESP32-CAM OTA</title></head><body>"
    "<h1>Firmware update</h1>"
    "<form method=\"POST\" action=\"/upload\" enctype=\"multipart/form-data\">"
    "<input type=\"file\" name=\"firmware\" accept=\".bin\"> <input type=\"submit\" value=\"Upload\">"
    "</form></body></html>";

bool pendingVerify() {
  esp_ota_img_states_t state;
  const esp_partition_t *running = esp_ota_get_running_partition();
  return running != nullptr && esp_ota_get_state_partition(running, &state) == ESP_OK &&
         state == ESP_OTA_IMG_PENDING_VERIFY;
}

bool startsWith(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

bool matchRoute(const char *req, const char *method, const char *path) {
  const size_t mlen = strlen(method);
  const size_t plen = strlen(path);
  return strncmp(req, method, mlen) == 0 && req[mlen] == ' ' &&
         strncmp(req + mlen + 1, path, plen) == 0 &&
         (req[mlen + 1 + plen] == ' ' || req[mlen + 1 + plen] == '?');
}

bool iequalsSlice(const char *a, size_t alen, const char *lit) {
  const size_t blen = strlen(lit);
  if (alen != blen) return false;
  for (size_t i = 0; i < alen; ++i) {
    char x = a[i], y = lit[i];
    if (x >= 'A' && x <= 'Z') x = char(x + 32);
    if (y >= 'A' && y <= 'Z') y = char(y + 32);
    if (x != y) return false;
  }
  return true;
}

}  // namespace

namespace ota {

void confirmImageIfPending() {
  if (!pendingVerify()) return;
  if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
    log_i("new firmware confirmed, rollback cancelled");
  } else {
    log_e("could not confirm the running firmware");
  }
}

void rollbackIfPending(const char *reason) {
  if (!pendingVerify()) return;
  log_e("new firmware failed (%s): rolling back", reason);
  esp_ota_mark_app_invalid_rollback_and_reboot();
}

}  // namespace ota

OtaServer::OtaServer(std::function<void()> stopStreaming)
    : stopStreaming_(std::move(stopStreaming)) {}

void OtaServer::begin() {
  listener_ = net::listenTcp(cfg::kOtaPort, 2);
  if (listener_) {
    log_i("OTA server on port %u", unsigned(cfg::kOtaPort));
  } else {
    log_e("cannot open OTA socket on port %u", unsigned(cfg::kOtaPort));
  }
}

void OtaServer::end() {
  closeClient(true);
  listener_.reset();
}

void OtaServer::acceptClient(uint32_t nowMs) {
  for (;;) {
    net::Socket s = net::acceptClient(listener_, nullptr);
    if (!s) return;
    if (client_.valid()) {
      static const char busy[] =
          "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
      net::sendSome(s, busy, sizeof(busy) - 1);
      continue;
    }
    client_ = static_cast<net::Socket &&>(s);
    mode_ = Mode::kHeaders;
    rxLen_ = 0;
    out_.clear();
    lastActivityMs_ = nowMs;
    multipart_.reset();
    contentRemaining_ = 0;
    hasContentLength_ = false;
    updating_ = false;
    uploadFailed_ = false;
    rebootAfterFlush_ = false;
    written_ = 0;
  }
}

void OtaServer::closeClient(bool abortUpdate) {
  if (abortUpdate && Update.isRunning()) {
    Update.abort();
    log_w("OTA upload aborted");
  }
  client_.reset();
  out_.clear();
  rxLen_ = 0;
  mode_ = Mode::kHeaders;
  multipart_.reset();
  if (abortUpdate && updating_) {
    // Streaming was stopped for the update: reboot cleanly to restore it.
    delay(100);
    ESP.restart();
  }
  updating_ = false;
}

void OtaServer::sendUnauthorized() {
  static const char unauth[] =
      "HTTP/1.1 401 Unauthorized\r\n"
      "WWW-Authenticate: Basic realm=\"ESP32-CAM OTA\"\r\n"
      "Connection: close\r\nContent-Length: 0\r\n\r\n";
  out_.append(unauth, sizeof(unauth) - 1);
  mode_ = Mode::kClosing;
}

void OtaServer::sendText(int code, const char *reason, const char *contentType, const char *body, size_t len) {
  char hdr[224];
  const int hn = snprintf(hdr, sizeof(hdr),
                          "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nConnection: close\r\n"
                          "Content-Length: %u\r\n\r\n",
                          code, reason, contentType, unsigned(len));
  if (hn > 0 && size_t(hn) < sizeof(hdr) && out_.append(hdr, size_t(hn))) {
    if (len > 0) out_.append(body, len);
  }
  mode_ = Mode::kClosing;
}

bool OtaServer::writeChunk(const uint8_t *data, size_t len, void *ctx) {
  OtaServer *self = static_cast<OtaServer *>(ctx);
  if (len == 0) return true;
  if (!self->updating_) {
    self->updating_ = true;
    self->written_ = 0;
    log_i("OTA upload started");
    if (self->stopStreaming_) self->stopStreaming_();
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
      log_e("Update.begin: %s", Update.errorString());
      self->uploadFailed_ = true;
      return false;
    }
  }
  supervisor::feed();
  if (Update.write(const_cast<uint8_t *>(data), len) != len) {
    log_e("Update.write: %s", Update.errorString());
    Update.abort();
    self->uploadFailed_ = true;
    return false;
  }
  self->written_ += len;
  return true;
}

void OtaServer::feedUpload(const uint8_t *data, size_t len) {
  if (hasContentLength_) {
    if (len > contentRemaining_) len = contentRemaining_;
    contentRemaining_ -= len;
  }
  if (!uploadFailed_ && len > 0) {
    if (!multipart_.feed(data, len, writeChunk, this)) uploadFailed_ = true;
  }
  if (uploadFailed_ || multipart_.finished() || (hasContentLength_ && contentRemaining_ == 0)) {
    finishUpload();
  }
}

void OtaServer::finishUpload() {
  if (updating_ && !uploadFailed_ && Update.isRunning()) {
    if (!Update.end(true)) {
      log_e("Update.end: %s", Update.errorString());
      uploadFailed_ = true;
    }
  }
  const bool ok = updating_ && !uploadFailed_ && Update.isFinished() && !Update.hasError();
  if (ok) {
    log_i("OTA success (%u bytes), rebooting", unsigned(written_));
    static const char msg[] = "Update successful, rebooting\n";
    sendText(200, "OK", "text/plain", msg, sizeof(msg) - 1);
  } else {
    char msg[160];
    const char *err = updating_ ? Update.errorString() : "invalid multipart firmware upload";
    const int n = snprintf(msg, sizeof(msg), "Update failed: %s\n", err);
    log_e("OTA failed: %s", err);
    sendText(500, "Internal Server Error", "text/plain", msg, n > 0 ? size_t(n) : 0);
  }
  if (updating_) rebootAfterFlush_ = true;
}

void OtaServer::handleHeaders() {
  rx_[rxLen_] = '\0';
  const char *eoh = strstr(rx_, "\r\n\r\n");
  if (eoh == nullptr) return;
  const size_t bodyOff = size_t(eoh - rx_) + 4;

  size_t authLen = 0;
  const char *authHdr = httpquery::headerValue(rx_, "Authorization", &authLen);
  const bool authed = authHdr != nullptr &&
                      auth::basicOk(std::string_view(authHdr, authLen), String(OTA_USERNAME), String(OTA_PASSWORD));
  if (!authed) {
    log_w("OTA request rejected: bad credentials");
    sendUnauthorized();
    return;
  }

  if (matchRoute(rx_, "GET", "/")) {
    sendText(200, "OK", "text/html", kPage, sizeof(kPage) - 1);
    return;
  }

  if (matchRoute(rx_, "POST", "/rollback")) {
    const esp_partition_t *previous = esp_ota_get_next_update_partition(nullptr);
    esp_app_desc_t desc;
    if (previous == nullptr || esp_ota_get_partition_description(previous, &desc) != ESP_OK ||
        esp_ota_set_boot_partition(previous) != ESP_OK) {
      log_w("rollback refused: no bootable previous image");
      static const char msg[] = "No bootable previous image\n";
      sendText(409, "Conflict", "text/plain", msg, sizeof(msg) - 1);
      return;
    }
    log_w("rolling back to the image in %s, rebooting", previous->label);
    static const char msg[] = "Rolling back, rebooting\n";
    sendText(200, "OK", "text/plain", msg, sizeof(msg) - 1);
    rebootAfterFlush_ = true;
    return;
  }

  if (matchRoute(rx_, "POST", "/upload")) {
    size_t ctLen = 0;
    const char *ct = httpquery::headerValue(rx_, "Content-Type", &ctLen);
    if (ct == nullptr || !multipart_.begin(ct, ctLen)) {
      static const char msg[] = "Missing multipart boundary\n";
      sendText(400, "Bad Request", "text/plain", msg, sizeof(msg) - 1);
      return;
    }
    size_t clLen = 0;
    const char *cl = httpquery::headerValue(rx_, "Content-Length", &clLen);
    if (cl != nullptr) {
      char num[16];
      const size_t cp = clLen < sizeof(num) - 1 ? clLen : sizeof(num) - 1;
      memcpy(num, cl, cp);
      num[cp] = '\0';
      contentRemaining_ = size_t(strtoul(num, nullptr, 10));
      hasContentLength_ = true;
    }
    size_t expLen = 0;
    const char *exp = httpquery::headerValue(rx_, "Expect", &expLen);
    if (exp != nullptr && iequalsSlice(exp, expLen, "100-continue")) {
      static const char cont[] = "HTTP/1.1 100 Continue\r\n\r\n";
      out_.append(cont, sizeof(cont) - 1);
    }
    mode_ = Mode::kUploadBody;
    const size_t initialBody = rxLen_ > bodyOff ? rxLen_ - bodyOff : 0;
    rxLen_ = 0;
    if (initialBody > 0) {
      feedUpload(reinterpret_cast<const uint8_t *>(rx_ + bodyOff), initialBody);
    } else if (hasContentLength_ && contentRemaining_ == 0) {
      finishUpload();
    }
    return;
  }

  const char *msg = startsWith(rx_, "GET ") || startsWith(rx_, "POST ") ? "Not found" : "Method not allowed";
  const int code = startsWith(rx_, "GET ") || startsWith(rx_, "POST ") ? 404 : 405;
  sendText(code, code == 404 ? "Not Found" : "Method Not Allowed", "text/plain", msg, strlen(msg));
}

void OtaServer::poll() {
  if (!listener_) return;
  const uint32_t nowMs = millis();
  acceptClient(nowMs);
  if (!client_.valid()) return;

  if (mode_ == Mode::kHeaders) {
    for (;;) {
      const size_t room = sizeof(rx_) - 1 - rxLen_;
      if (room == 0) {
        closeClient(false);
        return;
      }
      const net::IoResult r = net::recvSome(client_, rx_ + rxLen_, room);
      if (r.status == net::IoStatus::kWouldBlock) break;
      if (r.status != net::IoStatus::kOk) {
        closeClient(false);
        return;
      }
      lastActivityMs_ = nowMs;
      rxLen_ += r.bytes;
      rx_[rxLen_] = '\0';
      if (strstr(rx_, "\r\n\r\n") != nullptr) {
        handleHeaders();
        break;
      }
    }
  }

  if (mode_ == Mode::kUploadBody) {
    uint8_t buf[2048];
    for (int iter = 0; iter < 8 && mode_ == Mode::kUploadBody; ++iter) {
      const net::IoResult r = net::recvSome(client_, buf, sizeof(buf));
      if (r.status == net::IoStatus::kWouldBlock) break;
      if (r.status != net::IoStatus::kOk) {
        closeClient(true);
        return;
      }
      lastActivityMs_ = nowMs;
      feedUpload(buf, r.bytes);
    }
  }

  if (mode_ == Mode::kClosing) {
    char scratch[64];
    while (net::recvSome(client_, scratch, sizeof(scratch)).status == net::IoStatus::kOk) {
    }
  }

  if (mode_ != Mode::kClosing && nowMs - lastActivityMs_ > kIdleTimeoutMs) {
    closeClient(true);
    return;
  }

  switch (out_.flush(client_, nowMs, cfg::kSendStallTimeoutMs)) {
    case net::FlushResult::kFailed:
      closeClient(updating_);
      return;
    case net::FlushResult::kDone:
      if (mode_ == Mode::kClosing) {
        const bool reboot = rebootAfterFlush_;
        closeClient(false);
        if (reboot) {
          delay(200);
          ESP.restart();
        }
      }
      break;
    case net::FlushResult::kPending:
      break;
  }
}
