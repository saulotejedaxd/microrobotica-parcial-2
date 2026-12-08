#pragma once
#include <math.h>

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

// I en amperes, salida en PWM 0..255. ki se expresa en PWM/(A*s).
struct CurrentPI {
  float integral = 0, output = 0;
  void reset() { integral = output = 0; }
  float step(float reference, float measured, float dt, float kp, float ki,
             float maxPWM, float slewPWM) {
    if (reference <= 0 || dt <= 0 || !isfinite(reference) || !isfinite(measured)) {
      reset(); return 0;
    }
    const float error = reference - measured;
    const float lo = fmaxf(0, output - slewPWM * dt);
    const float hi = fminf(maxPWM, output + slewPWM * dt);
    const float proposedI = integral + ki * error * dt;
    const float proposed = kp * error + proposedI;
    // Anti-windup frente a saturacion Y limite de cambio de PWM.
    if ((proposed >= lo && proposed <= hi) ||
        (proposed > hi && error < 0) || (proposed < lo && error > 0))
      integral = clampf(proposedI, -maxPWM, maxPWM);
    output = clampf(kp * error + integral, lo, hi);
    return output;
  }
};
