#include "../../firmware/torque_corriente/torque_corriente.ino"

#include <cassert>
#include <iostream>
void cmd(const char*s){strcpy(line,s);command(fakeTime);}
void advance(int ms){for(int i=0;i<ms;i++){fakeTime++;loop();}}
void arm(){cmd("STOP");cmd("CLEAR");cmd("MODE,PC");cmd("SET,0.060626");cmd("RUN");assert(running);}
int main(){
 std::fill(pins,pins+32,HIGH);setup();assert(!running && calibrating && pwm==0);
 cmd("SET,0.060626");cmd("RUN");assert(!running);
 advance(1200);assert(calibrated && !calibrating && noiseADC==0 && offsetADC==512);
 cmd("SET,nan");assert(!running);cmd("SET,,1");assert(!running);
 cmd("CFG,0,.5,70,180,.5");assert(kt>1);cmd("CFG,1.212516,2,70,180,.5");assert(currentLimit==.5f);
 cmd("SET,2");assert(!freshTarget);
 arm();advance(1100);assert(!running && faultCode==5 && pwm==0); // watchdog
 arm();for(int i=0;i<25;i++){cmd("PING");advance(100);}assert(running && faultCode==0); // eje detenido permitido
 cmd("STOP");cmd("SET,.060626");assert(!running && pwm==0); // SET no arranca
 cmd("RUN,1");assert(!running); // formato temporizado antiguo rechazado
 cmd("RUN");for(int i=0;i<400;i++){cmd("PING");advance(100);}assert(running); // supera 15 s
 assert(MAX_PWM==255 && pwm>160); // toda la salida disponible con corriente por debajo del objetivo
 cmd("STOP");assert(!running && pwm==0);
 cmd("MODE,LOCAL");pot=100;cmd("RUN");advance(40000);assert(running); // local sin PING ni temporizador
 pins[EXTRA_STOP]=LOW;advance(40);assert(!running && pwm==0);
 pins[EXTRA_STOP]=HIGH;advance(40);pot=0;cmd("MODE,PC");
 arm();float saved=kt;cmd("CFG,2,.5,70,180,.5");assert(kt==saved);
 adcCurrent=550;cmd("PING");advance(100);assert(!running && faultCode==3 && pwm==0);
 adcCurrent=512;cmd("CLEAR");cmd("ZERO");advance(1200);assert(calibrated);
 arm();adcCurrent=1023;advance(50);assert(!running && !calibrated);adcCurrent=512;
 cmd("ZERO");advance(1200);assert(calibrated);
 // Datos corruptos y linea larga no ejecutan RUN y recuperan en newline.
 arm();Serial.input=std::string(110,'X')+"\nSTOP\n";advance(10);assert(!running && pwm==0);
 cmd("CLEAR");cmd("ZERO");encoder+=5;advance(1200);assert(!calibrated && faultCode==2);
 cmd("ZERO");advance(1200);assert(calibrated);
 // Calibracion ADC en ambos signos: magnitud de la media correcta.
 adcCurrent=514;advance(300);assert(fabs(measuredAmps-2*ampsPerCount)<.001);
 adcCurrent=510;advance(500);assert(fabs(measuredAmps-2*ampsPerCount)<.001);
 adcCurrent=512;advance(300);
 arm();encoder+=880;cmd("PING");advance(20);assert(!running && faultCode==6);
 // Paro fisico gana a serial y no depende de pulsos del encoder.
 cmd("CLEAR");rpm=0;arm();pins[STOP_START]=LOW;advance(40);assert(!running && pwm==0);pins[STOP_START]=HIGH;advance(40);
 // PI puro, planta sintetica SOLO para probar algoritmo (no evidencia del motor).
 CurrentPI pi;float actual=0;
 for(int i=0;i<10000;i++){
   float u=pi.step(.3f,actual,.01f,70,180,160,100);
   actual+=.1f*(u/255.0f*2.0f-actual);
 }
 assert(fabs(actual-.3f)<.01f);
 float previous=pi.output;
 for(int i=0;i<500;i++){
   float u=pi.step(1,0,.01f,70,180,160,100);assert(u<=160 && fabs(u-previous)<=1.001);previous=u;
 }
 assert(pi.integral<=160);assert(pi.step(0,0,.01f,70,180,160,100)==0);
 std::cout<<"PASS: calibracion, parser, PI, saturacion, paro, watchdog, inicio/paro manual continuo, corriente, encoder, torque sin pulsos.\n";
}
