// Camera pin map and board-specific peripherals, selected at compile time.
//
// Pick one profile with -DCAMERA_MODEL_* (see platformio.ini envs). The names
// follow esp32-camera / Arduino-ESP32 camera_pins.h so the same macro works in
// both ecosystems. pins:: are the DVP/SCCB signals consumed by Camera.cpp;
// board:: are optional outputs (flash LED, PTZ servos) that stay -1 when the
// board has no such hardware or the pins are unknown.
#pragma once

#if defined(CAMERA_MODEL_AI_THINKER)

namespace pins {
constexpr int kPwdn = 32;
constexpr int kReset = -1;
constexpr int kXclk = 0;
constexpr int kSiod = 26;
constexpr int kSioc = 27;
constexpr int kD7 = 35;
constexpr int kD6 = 34;
constexpr int kD5 = 39;
constexpr int kD4 = 36;
constexpr int kD3 = 21;
constexpr int kD2 = 19;
constexpr int kD1 = 18;
constexpr int kD0 = 5;
constexpr int kVsync = 25;
constexpr int kHref = 23;
constexpr int kPclk = 22;
}  // namespace pins

namespace board {
constexpr const char *kName = "AI-Thinker ESP32-CAM";
constexpr int kFlashLed = 4;
constexpr int kPanServo = 12;
constexpr int kTiltServo = 13;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_WROVER_KIT)

namespace pins {
constexpr int kPwdn = -1;
constexpr int kReset = -1;
constexpr int kXclk = 21;
constexpr int kSiod = 26;
constexpr int kSioc = 27;
constexpr int kD7 = 35;
constexpr int kD6 = 34;
constexpr int kD5 = 39;
constexpr int kD4 = 36;
constexpr int kD3 = 19;
constexpr int kD2 = 18;
constexpr int kD1 = 5;
constexpr int kD0 = 4;
constexpr int kVsync = 25;
constexpr int kHref = 23;
constexpr int kPclk = 22;
}  // namespace pins

namespace board {
constexpr const char *kName = "ESP32 WROVER-KIT";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_ESP_EYE)

namespace pins {
constexpr int kPwdn = -1;
constexpr int kReset = -1;
constexpr int kXclk = 4;
constexpr int kSiod = 18;
constexpr int kSioc = 23;
constexpr int kD7 = 36;
constexpr int kD6 = 37;
constexpr int kD5 = 38;
constexpr int kD4 = 39;
constexpr int kD3 = 35;
constexpr int kD2 = 14;
constexpr int kD1 = 13;
constexpr int kD0 = 34;
constexpr int kVsync = 5;
constexpr int kHref = 27;
constexpr int kPclk = 25;
}  // namespace pins

namespace board {
constexpr const char *kName = "ESP-EYE";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_M5STACK_PSRAM) || defined(CAMERA_MODEL_M5STACK_UNITCAM)

namespace pins {
constexpr int kPwdn = -1;
constexpr int kReset = 15;
constexpr int kXclk = 27;
constexpr int kSiod = 25;
constexpr int kSioc = 23;
constexpr int kD7 = 19;
constexpr int kD6 = 36;
constexpr int kD5 = 18;
constexpr int kD4 = 39;
constexpr int kD3 = 5;
constexpr int kD2 = 34;
constexpr int kD1 = 35;
constexpr int kD0 = 32;
constexpr int kVsync = 22;
constexpr int kHref = 26;
constexpr int kPclk = 21;
}  // namespace pins

namespace board {
constexpr const char *kName =
#if defined(CAMERA_MODEL_M5STACK_UNITCAM)
    "M5Stack UnitCam";
#else
    "M5Stack PSRAM";
#endif
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_M5STACK_V2_PSRAM)

namespace pins {
constexpr int kPwdn = -1;
constexpr int kReset = 15;
constexpr int kXclk = 27;
constexpr int kSiod = 22;
constexpr int kSioc = 23;
constexpr int kD7 = 19;
constexpr int kD6 = 36;
constexpr int kD5 = 18;
constexpr int kD4 = 39;
constexpr int kD3 = 5;
constexpr int kD2 = 34;
constexpr int kD1 = 35;
constexpr int kD0 = 32;
constexpr int kVsync = 25;
constexpr int kHref = 26;
constexpr int kPclk = 21;
}  // namespace pins

namespace board {
constexpr const char *kName = "M5Stack V2 PSRAM";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_M5STACK_WIDE)

namespace pins {
constexpr int kPwdn = -1;
constexpr int kReset = 15;
constexpr int kXclk = 27;
constexpr int kSiod = 22;
constexpr int kSioc = 23;
constexpr int kD7 = 19;
constexpr int kD6 = 36;
constexpr int kD5 = 18;
constexpr int kD4 = 39;
constexpr int kD3 = 5;
constexpr int kD2 = 34;
constexpr int kD1 = 35;
constexpr int kD0 = 32;
constexpr int kVsync = 25;
constexpr int kHref = 26;
constexpr int kPclk = 21;
}  // namespace pins

namespace board {
constexpr const char *kName = "M5Stack Wide";
constexpr int kFlashLed = 2;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_M5STACK_ESP32CAM)

namespace pins {
constexpr int kPwdn = -1;
constexpr int kReset = 15;
constexpr int kXclk = 27;
constexpr int kSiod = 25;
constexpr int kSioc = 23;
constexpr int kD7 = 19;
constexpr int kD6 = 36;
constexpr int kD5 = 18;
constexpr int kD4 = 39;
constexpr int kD3 = 5;
constexpr int kD2 = 34;
constexpr int kD1 = 35;
constexpr int kD0 = 17;
constexpr int kVsync = 22;
constexpr int kHref = 26;
constexpr int kPclk = 21;
}  // namespace pins

namespace board {
constexpr const char *kName = "M5Stack ESP32CAM";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_M5STACK_CAMS3_UNIT)

namespace pins {
constexpr int kPwdn = -1;
constexpr int kReset = 21;
constexpr int kXclk = 11;
constexpr int kSiod = 17;
constexpr int kSioc = 41;
constexpr int kD7 = 13;
constexpr int kD6 = 4;
constexpr int kD5 = 10;
constexpr int kD4 = 5;
constexpr int kD3 = 7;
constexpr int kD2 = 16;
constexpr int kD1 = 15;
constexpr int kD0 = 6;
constexpr int kVsync = 42;
constexpr int kHref = 18;
constexpr int kPclk = 12;
}  // namespace pins

namespace board {
constexpr const char *kName = "M5Stack Unit CamS3";
constexpr int kFlashLed = 14;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_TTGO_T_JOURNAL)

namespace pins {
constexpr int kPwdn = 0;
constexpr int kReset = 15;
constexpr int kXclk = 27;
constexpr int kSiod = 25;
constexpr int kSioc = 23;
constexpr int kD7 = 19;
constexpr int kD6 = 36;
constexpr int kD5 = 18;
constexpr int kD4 = 39;
constexpr int kD3 = 5;
constexpr int kD2 = 34;
constexpr int kD1 = 35;
constexpr int kD0 = 17;
constexpr int kVsync = 22;
constexpr int kHref = 26;
constexpr int kPclk = 21;
}  // namespace pins

namespace board {
constexpr const char *kName = "TTGO T-Journal";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_XIAO_ESP32S3) || defined(CAMERA_MODEL_ESP32S3_XIAO)

namespace pins {
constexpr int kPwdn = -1;
constexpr int kReset = -1;
constexpr int kXclk = 10;
constexpr int kSiod = 40;
constexpr int kSioc = 39;
constexpr int kD7 = 48;
constexpr int kD6 = 11;
constexpr int kD5 = 12;
constexpr int kD4 = 14;
constexpr int kD3 = 16;
constexpr int kD2 = 18;
constexpr int kD1 = 17;
constexpr int kD0 = 15;
constexpr int kVsync = 38;
constexpr int kHref = 47;
constexpr int kPclk = 13;
}  // namespace pins

namespace board {
constexpr const char *kName = "XIAO ESP32S3";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_ESP32_CAM_BOARD)

namespace pins {
constexpr int kPwdn = 32;
constexpr int kReset = 33;
constexpr int kXclk = 4;
constexpr int kSiod = 18;
constexpr int kSioc = 23;
constexpr int kD7 = 36;
constexpr int kD6 = 19;
constexpr int kD5 = 21;
constexpr int kD4 = 39;
constexpr int kD3 = 35;
constexpr int kD2 = 14;
constexpr int kD1 = 13;
constexpr int kD0 = 34;
constexpr int kVsync = 5;
constexpr int kHref = 27;
constexpr int kPclk = 25;
}  // namespace pins

namespace board {
constexpr const char *kName = "ESP32 CAM Board";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_ESP32S3_CAM_LCD)

namespace pins {
constexpr int kPwdn = -1;
constexpr int kReset = -1;
constexpr int kXclk = 40;
constexpr int kSiod = 17;
constexpr int kSioc = 18;
constexpr int kD7 = 39;
constexpr int kD6 = 41;
constexpr int kD5 = 42;
constexpr int kD4 = 12;
constexpr int kD3 = 3;
constexpr int kD2 = 14;
constexpr int kD1 = 47;
constexpr int kD0 = 13;
constexpr int kVsync = 21;
constexpr int kHref = 38;
constexpr int kPclk = 11;
}  // namespace pins

namespace board {
constexpr const char *kName = "ESP32S3 CAM LCD";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_ESP32S2_CAM_BOARD)

namespace pins {
constexpr int kPwdn = 1;
constexpr int kReset = 2;
constexpr int kXclk = 42;
constexpr int kSiod = 41;
constexpr int kSioc = 18;
constexpr int kD7 = 16;
constexpr int kD6 = 39;
constexpr int kD5 = 40;
constexpr int kD4 = 15;
constexpr int kD3 = 13;
constexpr int kD2 = 5;
constexpr int kD1 = 12;
constexpr int kD0 = 14;
constexpr int kVsync = 38;
constexpr int kHref = 4;
constexpr int kPclk = 3;
}  // namespace pins

namespace board {
constexpr const char *kName = "ESP32S2 CAM Board";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_ESP32S3_WROOM) || defined(CAMERA_MODEL_ESP32S3_GOOUUU)

namespace pins {
constexpr int kPwdn =
#if defined(CAMERA_MODEL_ESP32S3_GOOUUU)
    -1;
#else
    38;
#endif
constexpr int kReset = -1;
constexpr int kXclk = 15;
constexpr int kSiod = 4;
constexpr int kSioc = 5;
constexpr int kD7 = 16;
constexpr int kD6 = 17;
constexpr int kD5 = 18;
constexpr int kD4 = 12;
constexpr int kD3 = 10;
constexpr int kD2 = 8;
constexpr int kD1 = 9;
constexpr int kD0 = 11;
constexpr int kVsync = 6;
constexpr int kHref = 7;
constexpr int kPclk = 13;
}  // namespace pins

namespace board {
constexpr const char *kName =
#if defined(CAMERA_MODEL_ESP32S3_GOOUUU)
    "ESP32S3 GOOUUU";
#else
    "ESP32S3 WROOM";
#endif
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_ESP32S3_EYE_IDF)

namespace pins {
constexpr int kPwdn = 43;
constexpr int kReset = 44;
constexpr int kXclk = 15;
constexpr int kSiod = 4;
constexpr int kSioc = 5;
constexpr int kD7 = 16;
constexpr int kD6 = 17;
constexpr int kD5 = 18;
constexpr int kD4 = 12;
constexpr int kD3 = 11;
constexpr int kD2 = 10;
constexpr int kD1 = 9;
constexpr int kD0 = 8;
constexpr int kVsync = 6;
constexpr int kHref = 7;
constexpr int kPclk = 13;
}  // namespace pins

namespace board {
constexpr const char *kName = "ESP32-S3-EYE (IDF)";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_ESP32S3_EYE)

namespace pins {
constexpr int kPwdn = -1;
constexpr int kReset = -1;
constexpr int kXclk = 15;
constexpr int kSiod = 4;
constexpr int kSioc = 5;
constexpr int kD7 = 16;
constexpr int kD6 = 17;
constexpr int kD5 = 18;
constexpr int kD4 = 12;
constexpr int kD3 = 10;
constexpr int kD2 = 8;
constexpr int kD1 = 9;
constexpr int kD0 = 11;
constexpr int kVsync = 6;
constexpr int kHref = 7;
constexpr int kPclk = 13;
}  // namespace pins

namespace board {
constexpr const char *kName = "ESP32-S3 camera board (40-pin)";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_DFRobot_FireBeetle2_ESP32S3) || \
    defined(CAMERA_MODEL_DFRobot_Romeo_ESP32S3)

namespace pins {
constexpr int kPwdn = -1;
constexpr int kReset = -1;
constexpr int kXclk = 45;
constexpr int kSiod = 1;
constexpr int kSioc = 2;
constexpr int kD7 = 48;
constexpr int kD6 = 46;
constexpr int kD5 = 8;
constexpr int kD4 = 7;
constexpr int kD3 = 4;
constexpr int kD2 = 41;
constexpr int kD1 = 40;
constexpr int kD0 = 39;
constexpr int kVsync = 6;
constexpr int kHref = 42;
constexpr int kPclk = 5;
}  // namespace pins

namespace board {
constexpr const char *kName =
#if defined(CAMERA_MODEL_DFRobot_Romeo_ESP32S3)
    "DFRobot Romeo ESP32S3";
#else
    "DFRobot FireBeetle2 ESP32S3";
#endif
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_LILYGO_T_CAMERA_S3)

namespace pins {
constexpr int kPwdn = -1;
constexpr int kReset = 39;
constexpr int kXclk = 38;
constexpr int kSiod = 5;
constexpr int kSioc = 4;
constexpr int kD7 = 14;
constexpr int kD6 = 48;
constexpr int kD5 = 47;
constexpr int kD4 = 21;
constexpr int kD3 = 13;
constexpr int kD2 = 11;
constexpr int kD1 = 10;
constexpr int kD0 = 9;
constexpr int kVsync = 8;
constexpr int kHref = 18;
constexpr int kPclk = 12;
}  // namespace pins

namespace board {
constexpr const char *kName = "LilyGO T-Camera S3";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = -1;
constexpr int kSccbSda = -1;
constexpr int kSccbScl = -1;
}  // namespace board

#elif defined(CAMERA_MODEL_ADAFRUIT_PYCAMERA_S3) || defined(CAMERA_MODEL_ADAFRUIT_MEMENTO)

namespace pins {
constexpr int kPwdn = 21;
constexpr int kReset = 47;
constexpr int kXclk = 8;
constexpr int kSiod = -1;
constexpr int kSioc = -1;
constexpr int kD7 = 7;
constexpr int kD6 = 9;
constexpr int kD5 = 10;
constexpr int kD4 = 12;
constexpr int kD3 = 14;
constexpr int kD2 = 16;
constexpr int kD1 = 15;
constexpr int kD0 = 13;
constexpr int kVsync = 5;
constexpr int kHref = 6;
constexpr int kPclk = 11;
}  // namespace pins

namespace board {
constexpr const char *kName = "Adafruit PyCamera S3 / MEMENTO";
constexpr int kFlashLed = -1;
constexpr int kPanServo = -1;
constexpr int kTiltServo = -1;
constexpr int kSccbI2cPort = 0;
constexpr int kSccbSda = 34;
constexpr int kSccbScl = 33;
}  // namespace board

#else

#error "No camera board profile selected: define -DCAMERA_MODEL_* (see platformio.ini)."

#endif
