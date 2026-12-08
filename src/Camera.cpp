#include "Camera.h"

#include <Arduino.h>
#include <Wire.h>
#include <esp_heap_caps.h>

#include "board_pins.h"
#include "config.h"
#include "mem_caps.h"
#include "Settings.h"

namespace camera {
namespace {

bool gRunning = false;
bool gPsram = false;
framesize_t gFrameSize = cfg::kFrameSize;
int gJpegQuality = cfg::kJpegQuality;
uint16_t gSensorPid = 0;
int gLastInitError = 0;  // ESP_OK until the first esp_camera_init() attempt


// sensor_t is a table of function pointers: a control the sensor does not
// implement stays NULL and calling it faults (reboot loop on foreign modules).
template <typename F, typename A>
int callCtl(F f, sensor_t *s, A a) {
  return f != nullptr ? f(s, a) : -1;
}

void applySensorSettings(sensor_t *s) {
  // Neutral picture settings with automatic exposure, gain and white balance.
  callCtl(s->set_brightness, s, 0);
  callCtl(s->set_contrast, s, 0);
  callCtl(s->set_saturation, s, 0);
  callCtl(s->set_special_effect, s, 0);
  callCtl(s->set_whitebal, s, 1);
  callCtl(s->set_awb_gain, s, 1);
  callCtl(s->set_wb_mode, s, 0);
  callCtl(s->set_exposure_ctrl, s, 1);
  callCtl(s->set_aec2, s, 0);
  callCtl(s->set_gain_ctrl, s, 1);
  // A low gain ceiling forces the AE into very long exposures in moderate
  // light: frames take seconds to arrive and the stream freezes. 8x keeps
  // exposures short; noise stays acceptable for surveillance use.
  callCtl(s->set_gainceiling, s, GAINCEILING_8X);
  callCtl(s->set_bpc, s, 0);
  callCtl(s->set_wpc, s, 1);
  callCtl(s->set_raw_gma, s, 1);
  callCtl(s->set_lenc, s, 1);
  callCtl(s->set_hmirror, s, 0);
  callCtl(s->set_vflip, s, 0);
  callCtl(s->set_dcw, s, 1);
  callCtl(s->set_colorbar, s, 0);
}

// Mounting-dependent corrections mirrored from the Arduino-ESP32 camera example.
void boardBaseFlip(sensor_t *s, bool *vflip, bool *hmirror) {
  *vflip = false;
  *hmirror = false;
#if defined(CAMERA_MODEL_M5STACK_WIDE) || defined(CAMERA_MODEL_M5STACK_ESP32CAM)
  *vflip = true;
  *hmirror = true;
#endif
  if (s->id.PID == OV3660_PID) {
    *vflip = true;  // applied after the board rule, like the corrections below
    callCtl(s->set_brightness, s, 1);
    callCtl(s->set_saturation, s, -2);
  }
}

void applyBoardSensorCorrections(sensor_t *s) {
#if defined(CAMERA_MODEL_M5STACK_WIDE) || defined(CAMERA_MODEL_M5STACK_ESP32CAM)
  callCtl(s->set_vflip, s, 1);
  callCtl(s->set_hmirror, s, 1);
#endif
  if (s->id.PID == OV3660_PID) {
    callCtl(s->set_vflip, s, 1);
    callCtl(s->set_brightness, s, 1);
    callCtl(s->set_saturation, s, -2);
  }
}

// User-tunable image controls from settings (NVS). Applied after the neutral
// and board-mounting values so they always win.
void applyImageCtl(sensor_t *s) {
  const settings::ImageCtl &im = settings::imageCtl();
  callCtl(s->set_brightness, s, im.brightness);
  callCtl(s->set_contrast, s, im.contrast);
  callCtl(s->set_saturation, s, im.saturation);
  callCtl(s->set_sharpness, s, im.sharpness);
  callCtl(s->set_special_effect, s, im.effect);
  callCtl(s->set_whitebal, s, im.awb ? 1 : 0);
  callCtl(s->set_awb_gain, s, im.awbGain ? 1 : 0);
  callCtl(s->set_exposure_ctrl, s, im.aec ? 1 : 0);
  callCtl(s->set_gain_ctrl, s, im.agc ? 1 : 0);
  callCtl(s->set_ae_level, s, im.aeLevel);
  if (!im.aec) callCtl(s->set_aec_value, s, im.exposure);
  if (!im.agc) callCtl(s->set_agc_gain, s, im.gain);
  bool bv, bh;
  boardBaseFlip(s, &bv, &bh);
  callCtl(s->set_vflip, s, (im.flipV ? 1 : 0) ^ (bv ? 1 : 0));
  callCtl(s->set_hmirror, s, (im.flipH ? 1 : 0) ^ (bh ? 1 : 0));
}

const char *sensorName(uint16_t pid) {
  switch (pid) {
    case OV2640_PID:
      return "OV2640";
    case OV3660_PID:
      return "OV3660";
    case OV5640_PID:
      return "OV5640";
    default:
      return "unknown";
  }
}

}  // namespace

bool begin() {
  if (gRunning) return true;

  camera_config_t c = {};  // every field defined: the driver reads them all
  c.pin_pwdn = pins::kPwdn;
  c.pin_reset = pins::kReset;
  c.pin_xclk = pins::kXclk;
  c.pin_sccb_sda = pins::kSiod;
  c.pin_sccb_scl = pins::kSioc;
  c.pin_d7 = pins::kD7;
  c.pin_d6 = pins::kD6;
  c.pin_d5 = pins::kD5;
  c.pin_d4 = pins::kD4;
  c.pin_d3 = pins::kD3;
  c.pin_d2 = pins::kD2;
  c.pin_d1 = pins::kD1;
  c.pin_d0 = pins::kD0;
  c.pin_vsync = pins::kVsync;
  c.pin_href = pins::kHref;
  c.pin_pclk = pins::kPclk;
  c.xclk_freq_hz = cfg::kXclkHz;
  c.ledc_timer = LEDC_TIMER_0;
  c.ledc_channel = LEDC_CHANNEL_0;
  c.pixel_format = PIXFORMAT_JPEG;
  gJpegQuality = settings::jpegQuality();
  c.jpeg_quality = gJpegQuality;
  c.fb_location = CAMERA_FB_IN_PSRAM;
  c.sccb_i2c_port = board::kSccbI2cPort;
  c.jpeg_buffer_size = 0;

  const bool psram = memcaps::hasPsram();
  gPsram = psram;
  if (psram) {
    gFrameSize = settings::frameSize();
    c.frame_size = gFrameSize;
    // Triple-buffering in PSRAM absorbs DMA/PSRAM SPI peaks without dropping EOI.
    c.fb_count = cfg::kFrameBufferCount < 3 ? 3 : cfg::kFrameBufferCount;
    // The driver keeps refilling its buffers: grab() always gets a fresh frame.
    c.grab_mode = CAMERA_GRAB_LATEST;
  } else {
    log_w("PSRAM not detected: falling back to QVGA in internal RAM");
    gFrameSize = FRAMESIZE_QVGA;
    c.frame_size = FRAMESIZE_QVGA;
    c.fb_count = cfg::kNoPsramFrameBufferCount;
    c.jpeg_buffer_size = cfg::kNoPsramJpegBufferSize;
    c.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
    c.fb_location = CAMERA_FB_IN_DRAM;
  }

  // Boards such as the Adafruit PyCamera route SCCB through an already
  // initialized I2C bus instead of dedicated camera SDA/SCL pins.
  if (board::kSccbI2cPort >= 0) {
    if (!Wire.begin(board::kSccbSda, board::kSccbScl)) {
      log_e("failed to initialize I2C port %d for the camera SCCB", board::kSccbI2cPort);
    }
  }

  const esp_err_t err = esp_camera_init(&c);
  gLastInitError = err;
  if (err != ESP_OK) {
    log_e("esp_camera_init failed: 0x%x (%s)", err, esp_err_to_name(err));
    return false;
  }
  sensor_t *s = esp_camera_sensor_get();
  if (s == nullptr) {
    log_e("camera sensor not available");
    esp_camera_deinit();
    gLastInitError = ESP_ERR_INVALID_STATE;
    return false;
  }
  applySensorSettings(s);
  applyBoardSensorCorrections(s);
  applyImageCtl(s);
  gSensorPid = s->id.PID;
  gLastInitError = ESP_OK;
  gRunning = true;
  log_i("camera ready: %s (%s), board %s, framesize %d, quality %d", sensorName(s->id.PID),
        psram ? "PSRAM" : "internal", board::kName, int(c.frame_size), c.jpeg_quality);
  return true;
}

void end() {
  if (!gRunning) return;
  esp_camera_deinit();
  gRunning = false;
  gSensorPid = 0;
  log_i("camera stopped");
}

bool running() { return gRunning; }

uint16_t sensorPid() { return gSensorPid; }

int lastInitError() { return gLastInitError; }

bool setFrameSize(framesize_t frameSize) {
  if (!gRunning) return false;
  sensor_t *s = esp_camera_sensor_get();
  if (s == nullptr) return false;
  if (!gPsram && frameSize > FRAMESIZE_QVGA) return false;
  if (callCtl(s->set_framesize, s, frameSize) != 0) return false;
  gFrameSize = frameSize;
  log_i("frame size -> %d", int(frameSize));
  return true;
}

bool setQuality(int quality) {
  if (!gRunning || quality < 0 || quality > 63) return false;
  sensor_t *s = esp_camera_sensor_get();
  if (s == nullptr) return false;
  if (callCtl(s->set_quality, s, quality) != 0) return false;
  gJpegQuality = quality;
  log_i("jpeg quality -> %d", quality);
  return true;
}

framesize_t frameSize() { return gFrameSize; }
int jpegQuality() { return gJpegQuality; }

// Re-applies the user image controls + flip live (no re-init).
bool applyImage() {
  if (!gRunning) return false;
  sensor_t *s = esp_camera_sensor_get();
  if (s == nullptr) return false;
  applyImageCtl(s);
  return true;
}

CameraFrame grab() {
  if (!gRunning) return CameraFrame();
  return CameraFrame(esp_camera_fb_get());
}

}  // namespace camera
