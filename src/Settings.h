// Runtime settings persisted in NVS (Preferences): camera frame size and JPEG
// quality, plus the stream protection credentials. Everything is applied live
// and survives reboots; compile-time defaults live in config.h.
#pragma once

#include <esp_camera.h>

#include <WString.h>

namespace settings {

bool begin();

framesize_t frameSize();
int jpegQuality();
uint16_t rtspPort();
bool streamAuth();  // when true, RTSP requires Digest and HTTP requires Basic

const String &rtspUser();
const String &rtspPass();

// Update a value and persist it. Returns false when the value is rejected.
bool setFrameSize(int frameSize);
bool setJpegQuality(int quality);
bool setRtspPort(int port);  // 1..65535, persisted; applied by RtspServer::rebind
void setStreamAuth(bool enabled);
void setCredentials(const String &user, const String &pass);

// Largest framesize offered to clients: UXGA, or CIF on boards without PSRAM
// (their small JPEG bounce buffer cannot hold bigger frames).
framesize_t maxFrameSize();

}  // namespace settings
