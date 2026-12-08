#include "../firmware/torque_corriente/control_pi.h"
#include <cassert>
#include <cstdio>

int main() {
  CurrentPI pi;
  float current=0, previous=0;
  // Planta SINTETICA para probar el algoritmo, no identifica el motor real.
  for(int i=0;i<3000;++i) {
    float output=pi.step(.3f,current,.01f,70,180,160,100);
    assert(output>=0 && output<=160);
    assert(fabsf(output-previous)<=1.001f);
    current+=(output*.005f-current)*.01f/.12f;
    previous=output;
  }
  assert(fabsf(current-.3f)<.005f);
  pi.reset();
  for(int i=0;i<2000;++i)pi.step(1,0,.01f,70,180,50,100);
  assert(pi.output<=50 && fabsf(pi.integral)<=50);
  assert(pi.step(0,current,.01f,70,180,160,100)==0);
  assert(pi.integral==0 && pi.output==0);
  assert(pi.step(NAN,0,.01f,70,180,160,100)==0);
  puts("PASS: PI, seguimiento sintetico, rampa, saturacion, reinicio y no finitos.");
}
