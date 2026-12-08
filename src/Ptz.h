// Two hobby servos on LEDC PWM (pins come from the selected board profile;
// AI-Thinker defaults: PAN GPIO14, TILT GPIO15).
// Angles are 0-180 degrees; ONVIF callers use the -1..1 space and get
// converted at the HTTP/ONVIF layer.
#pragma once

#include <stdint.h>

namespace ptz {

// Attaches the PWM channels and moves both servos to the home position.
// `settle` waits for them to arrive: boot only, it would stall live streams.
bool begin(bool settle = true);
// Detaches the PWM channels (used when the GPIOs are reconfigured at runtime).
void end();
bool running();
bool moving();

// Absolute position, degrees 0-180 (clamped).
void setPan(int deg);
void setTilt(int deg);
void setPanTilt(int panDeg, int tiltDeg);
int pan();
int tilt();
void home();
void setHome(int panDeg, int tiltDeg);
int homePan();
int homeTilt();

// Continuous motion in ONVIF velocity space (-1..1 per axis); 0 stops that axis.
void continuous(float panVel, float tiltVel);
void stop();
// Advances continuous motion; call once per main-loop iteration.
void poll(uint32_t nowMs);

}  // namespace ptz
