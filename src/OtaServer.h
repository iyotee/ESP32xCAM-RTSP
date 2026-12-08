// Non-blocking HTTP OTA server (port 3232), protected by HTTP Basic auth.
//
//   curl -u admin:<password> -F firmware=@firmware.bin http://<ip>:3232/upload
//
// Built directly on net::Socket + Outbox + MultipartUpload (no Arduino
// WebServer dependency), saving Flash and keeping loop() non-blocking.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <functional>

#include "MultipartStream.h"
#include "net/Outbox.h"
#include "net/Socket.h"

class OtaServer {
 public:
  // `stopStreaming` is called once, right before flash writes begin, to give
  // the update all available RAM and CPU.
  explicit OtaServer(std::function<void()> stopStreaming);
  void begin();
  void end();
  void poll();
  bool updating() const { return updating_; }

  // Socket descriptors for the main loop's select() set (-1 if unused).
  int listenFd() const { return listener_.fd(); }
  int clientFd() const { return client_.fd(); }
  bool wantsWrite() const { return client_.valid() && !out_.empty(); }

 private:
  enum class Mode : uint8_t { kHeaders, kUploadBody, kClosing };

  static constexpr size_t kRxCapacity = 1024;
  static constexpr size_t kTxCapacity = 1024;

  void acceptClient(uint32_t nowMs);
  void closeClient(bool abortUpdate);
  void handleHeaders();
  void feedUpload(const uint8_t *data, size_t len);
  void finishUpload();
  void sendUnauthorized();
  void sendText(int code, const char *reason, const char *contentType, const char *body, size_t len);
  static bool writeChunk(const uint8_t *data, size_t len, void *ctx);

  net::Socket listener_;
  net::Socket client_;
  Mode mode_ = Mode::kHeaders;
  char rx_[kRxCapacity] = {};
  size_t rxLen_ = 0;
  net::Outbox<kTxCapacity> out_;
  uint32_t lastActivityMs_ = 0;

  std::function<void()> stopStreaming_;
  webutil::MultipartUpload multipart_;
  size_t contentRemaining_ = 0;
  bool hasContentLength_ = false;
  bool updating_ = false;
  bool uploadFailed_ = false;
  bool rebootAfterFlush_ = false;
  size_t written_ = 0;
};

// Rollback protection: a freshly flashed image is confirmed only once it has
// proven it works (WiFi up and camera running). Otherwise the bootloader
// returns to the previous image on the next reset (if it supports rollback).
namespace ota {
void confirmImageIfPending();
void rollbackIfPending(const char *reason);
}  // namespace ota
