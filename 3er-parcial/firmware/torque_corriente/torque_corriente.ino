#include <Arduino.h>
#include <Wire.h>
#include <hd44780.h>
#include <hd44780ioClass/hd44780_I2Cexp.h>
#include <util/atomic.h>
#include <math.h>
#include "control_pi.h"

// UNO + L298N + ACS712 ELC-20A (confirmado en foto). Control de MAGNITUD.
// Este es el firmware dedicado al tercer parcial; Commit5 permanece archivado.
const uint8_t ENA=5, IN1=8, IN2=9, ACS=A1, POT=A0;
const uint8_t ENC_A=2, ENC_B=3, MODE_BUTTON=4, STOP_START=7, EXTRA_STOP=10;
const float COUNTS_REV=880.0f;
const uint16_t CONTROL_MS=10, TELEMETRY_MS=100;
const uint8_t MAX_PWM=255;
const float PWM_SLEW=100.0f, MAX_RPM=60.0f, HARD_TRIP_A=1.50f;
// Provisional: 0.206 kg * 9.81 m/s^2 * 0.03 m / 0.05 A.
// Kt efectivo del eje de salida; no es la constante intrinseca del rotor.
float kt=1.212516f, currentLimit=0.50f, kp=70.0f, ki=180.0f, rampA=0.50f;
float ampsPerCount=5.0f/(1024.0f*0.100f); // nominal 20 A, ADC ratiometrico
float offsetADC=512, noiseADC=0, rawADC=512, signedAmps=0, measuredAmps=0;
float requested=0, currentReference=0, targetCurrent=0, rpm=0;
bool calibrated=false, calibrating=false, running=false, localMode=false, ampMode=false;
bool freshTarget=false;
int8_t direction=1;
uint8_t faultCode=0, pwm=0;
uint32_t lastSet=0, lastPing=0;
uint32_t lastControl=0, lastTelemetry=0, lastLCD=0, lastSampleUs=0, lastWindow=0;
uint32_t adcSum=0, calSum=0, calSquare=0, calStart=0, calEncoder=0;
uint16_t adcCount=0, calCount=0;
uint8_t railCount=0;
volatile uint32_t encoder=0;
volatile uint8_t encState=0;
uint32_t oldEncoder=0;
const int8_t ENC_TABLE[16]={0,-1,1,0,1,0,0,-1,-1,0,0,1,0,1,-1,0};
CurrentPI regulator;
hd44780_I2Cexp lcd;
bool lcdOK=false;
char line[96]; uint8_t lineLen=0; bool discard=false; uint32_t lastByte=0;

struct Button {
  uint8_t pin; bool raw=HIGH, stable=HIGH; uint32_t changed=0;
  explicit Button(uint8_t p):pin(p) {}
  void begin() {pinMode(pin,INPUT_PULLUP); raw=stable=digitalRead(pin);}
  bool pressed(uint32_t now) {
    bool value=digitalRead(pin);
    if(value!=raw){raw=value;changed=now;}
    if(value!=stable && now-changed>=30){stable=value;return stable==LOW;}
    return false;
  }
};
Button modeButton(MODE_BUTTON), runButton(STOP_START), stopButton(EXTRA_STOP);

uint32_t counts() {uint32_t c; ATOMIC_BLOCK(ATOMIC_RESTORESTATE){c=encoder;} return c;}
void encoderISR(){uint8_t next=(PIND>>2)&3;encoder+=(int8_t)ENC_TABLE[(encState<<2)|next];encState=next;}
void drive(uint8_t value) {
  if(!value){analogWrite(ENA,0);digitalWrite(IN1,LOW);digitalWrite(IN2,LOW);}
  else{digitalWrite(IN1,direction>0?HIGH:LOW);digitalWrite(IN2,direction>0?LOW:HIGH);analogWrite(ENA,value);}
  pwm=value;
}
void stopMotor(){drive(0);running=false;freshTarget=false;requested=targetCurrent=currentReference=0;regulator.reset();}
void trip(uint8_t code){stopMotor();faultCode=code;Serial.print(F("FAULT,"));Serial.println(code);}
void error(const __FlashStringHelper *message){Serial.print(F("ERR,"));Serial.println(message);}
void beginZero(uint32_t now) {
  stopMotor();calibrated=false;calibrating=true;calSum=calSquare=calCount=0;
  adcSum=adcCount=0;calStart=now;calEncoder=counts();signedAmps=measuredAmps=0;
  Serial.println(F("OK,ZERO_STARTED"));
}
void sampleCurrent(uint32_t now) {
  uint32_t us=micros();
  uint16_t interval=733+(adcCount%7)*37;
  if(us-lastSampleUs<interval)return;
  lastSampleUs=us;
  analogRead(ACS); int raw=analogRead(ACS); // descarta cambio de multiplexor de A0
  if(raw<8 || raw>1015){if(railCount<32)++railCount;}else railCount=0;
  if(railCount==32 && faultCode!=1){calibrated=false;calibrating=false;trip(1);}
  adcSum+=raw;++adcCount;
  if(calibrating && now-calStart>=400){
    calSum+=raw;calSquare+=(uint32_t)raw*raw;++calCount;
    if(calCount>=512){
      offsetADC=calSum/512.0f;
      noiseADC=sqrtf(fmaxf(0,calSquare/512.0f-offsetADC*offsetADC));
      calibrating=false;
      calibrated=counts()==calEncoder && offsetADC>400 && offsetADC<624 && noiseADC<3.0f;
      if(!calibrated)trip(2);
      else{faultCode=0;signedAmps=measuredAmps=0;adcSum=adcCount=0;Serial.println(F("OK,ZERO"));}
    }
  }
}
bool startMotor(uint32_t now) {
  if(faultCode || !calibrated || calibrating){error(F("CALIBRATION"));return false;}
  if(!localMode && (!freshTarget || now-lastSet>2000)){error(F("SET_FIRST"));return false;}
  if(!localMode && requested<=0){error(F("TARGET"));return false;}
  regulator.reset();currentReference=0;running=true;lastPing=now;
  Serial.println(F("OK,RUN"));return true;
}
void updateControl(uint32_t now,float dt) {
  uint32_t c=counts();int32_t delta=(int32_t)(c-oldEncoder);oldEncoder=c;
  float instantRPM=delta*60.0f/(COUNTS_REV*dt);
  rpm+=dt/(0.08f+dt)*(instantRPM-rpm);
  if(adcCount>=4){
    rawADC=adcSum/(float)adcCount;adcSum=adcCount=0;lastWindow=now;
    float sample=(rawADC-offsetADC)*ampsPerCount;
    signedAmps+=dt/(0.03f+dt)*(sample-signedAmps);
    measuredAmps=fabsf(signedAmps); // magnitud de la media, NO promedio de |muestras|
    if(calibrated && running && fabsf(sample)>HARD_TRIP_A){trip(3);return;}
  }
  if(!running){drive(0);return;}
  if(dt>0.10f || now-lastWindow>50){trip(4);return;}
  if(!localMode && now-lastPing>1000){trip(5);return;}
  if(fabsf(rpm)>MAX_RPM){trip(6);return;}
  // Una prueba de torque puede sostener el eje SIN pulsos: no es una averia.
  if(localMode){analogRead(POT);requested=analogRead(POT)/1023.0f*kt*currentLimit;ampMode=false;}
  targetCurrent=ampMode?requested:requested/kt;
  targetCurrent=clampf(targetCurrent,0,currentLimit);
  currentReference+=clampf(targetCurrent-currentReference,-rampA*dt,rampA*dt);
  if(measuredAmps>currentLimit+0.25f){trip(3);return;}
  drive((uint8_t)roundf(regulator.step(currentReference,measuredAmps,dt,kp,ki,MAX_PWM,PWM_SLEW)));
}
// Parser por campos: no omite campos vacios; un mensaje corrupto nunca arranca.
char *cursor=nullptr;
char *token(){if(!cursor)return nullptr;char *s=cursor;char *comma=strchr(cursor,',');if(comma){*comma=0;cursor=comma+1;}else cursor=nullptr;return s;}
bool number(float &v){char *s=token();if(!s || !*s)return false;char *end;v=strtod(s,&end);return *end==0 && isfinite(v);}
void command(uint32_t now) {
  cursor=line;char *cmd=token();if(!cmd || !*cmd)return;
  if(!strcmp(cmd,"SET") || !strcmp(cmd,"AMP")){
    float value;bool amps=!strcmp(cmd,"AMP");
    if(!number(value)||token()||value<0||value>(amps?currentLimit:kt*currentLimit)){error(F("PARAM"));return;}
    if(localMode||faultCode||calibrating){error(F("MODE"));return;}
    requested=value;ampMode=amps;freshTarget=true;lastSet=now;
    Serial.println(F("OK,SET"));return; // NO arranca
  }
  if(!strcmp(cmd,"CFG")){
    float k,lim,p,i,r;
    bool good=number(k);good=number(lim)&&good;good=number(p)&&good;good=number(i)&&good;good=number(r)&&good;
    if(!good||token()||k<=0||k>10||lim<0.05f||lim>1||p<0||p>255||i<0||i>1000||r<0.01f||r>2){error(F("PARAM"));return;}
    if(running||calibrating){error(F("STOP_FIRST"));return;}
    kt=k;currentLimit=lim;kp=p;ki=i;rampA=r;freshTarget=false;Serial.println(F("OK,CFG"));return;
  }
  if(!strcmp(cmd,"GAIN")){
    float v;if(!number(v)||token()||v<0.001f||v>1){error(F("PARAM"));return;}
    if(running||calibrating){error(F("STOP_FIRST"));return;}
    ampsPerCount=v;signedAmps=measuredAmps=0;freshTarget=false;Serial.println(F("OK,GAIN"));return;
  }
  if(!strcmp(cmd,"DIR")){
    float v;if(!number(v)||token()||(v!=1 && v!=-1)){error(F("PARAM"));return;}
    if(running||fabsf(rpm)>1){error(F("STOP_FIRST"));return;}
    direction=(int8_t)v;freshTarget=false;Serial.println(F("OK,DIR"));return;
  }
  if(!strcmp(cmd,"RUN")){
    if(token()){error(F("PARAM"));return;}
    if(running){error(F("STOP_FIRST"));return;}
    startMotor(now);return;
  }
  if(!strcmp(cmd,"MODE")){
    char *v=token();if(!v||token()||(strcmp(v,"PC")&&strcmp(v,"LOCAL"))){error(F("PARAM"));return;}
    stopMotor();localMode=!strcmp(v,"LOCAL");Serial.println(F("OK,MODE"));return;
  }
  if(token()){error(F("PARAM"));return;}
  if(!strcmp(cmd,"HELLO?")){Serial.println(F("HELLO,TORQUE,2"));return;}
  if(!strcmp(cmd,"PING")){lastPing=now;return;}
  if(!strcmp(cmd,"STOP")){stopMotor();Serial.println(F("OK,STOP"));return;}
  if(!strcmp(cmd,"ZERO")){
    if(running||fabsf(rpm)>1){error(F("STOP_FIRST"));return;}beginZero(now);return;
  }
  if(!strcmp(cmd,"CLEAR")){stopMotor();faultCode=0;Serial.println(F("OK,CLEAR"));return;}
  error(F("COMMAND"));
}
void readSerial(uint32_t now){
  if(lineLen && now-lastByte>250){lineLen=0;discard=true;if(running&&!localMode)trip(7);}
  uint8_t budget=64;
  while(Serial.available()&&budget--){
    char ch=Serial.read();lastByte=now;
    if(ch=='\r')continue;
    if(ch=='\n'){
      if(discard)error(F("LINE"));else{line[lineLen]=0;command(now);}
      lineLen=0;discard=false;
    }else if(ch<32||ch>126||lineLen>=sizeof(line)-1){
      discard=true;lineLen=0;if(running&&!localMode)trip(7);
    }else if(!discard)line[lineLen++]=ch;
  }
}
void variable(const __FlashStringHelper *name,float value){Serial.print('>');Serial.print(name);Serial.print(':');Serial.println(value,5);}
void telemetry(uint32_t now){
  float goal=running?targetCurrent:0;
  float tau=calibrated?kt*measuredAmps:0;
  // Teleplot directo por puerto serie. Un solo propietario del COM.
  variable(F("corriente_objetivo_A"),goal);
  variable(F("corriente_A"),calibrated?measuredAmps:0);
  variable(F("torque_objetivo_Nm"),kt*goal);
  variable(F("torque_estimado_Nm"),tau);
  variable(F("rpm"),rpm);variable(F("pwm"),pwm);
  // Trama para registrar CSV/reenviar a Teleplot desde Python.
  Serial.print(F("DATA,"));Serial.print(now);Serial.print(',');
  Serial.print(goal,5);Serial.print(',');Serial.print(measuredAmps,5);Serial.print(',');
  Serial.print(kt*goal,5);Serial.print(',');Serial.print(tau,5);Serial.print(',');
  Serial.print(rpm,2);Serial.print(',');Serial.print(pwm);Serial.print(',');
  Serial.print(calibrating?2:running?1:0);Serial.print(',');Serial.print(offsetADC,3);Serial.print(',');
  Serial.print(rawADC,3);Serial.print(',');Serial.print(noiseADC,3);Serial.print(',');
  Serial.print(faultCode);Serial.print(',');Serial.println(calibrated?1:0);
}
void updateLCD(){
  if(!lcdOK)return;
  char a[17],b[17],v[10],w[10];
  dtostrf(clampf(measuredAmps,0,99),4,2,v);dtostrf(clampf(kt*measuredAmps,0,99),5,3,w);
  snprintf(a,sizeof(a),"I:%s T:%s",v,w);
  if(calibrating)snprintf(b,sizeof(b),"Calibrando cero");
  else if(faultCode)snprintf(b,sizeof(b),"Fallo %u D7:stop",faultCode);
  else {dtostrf(running?kt*targetCurrent:0,5,3,w);snprintf(b,sizeof(b),"%s %c Ref:%s",localMode?"POT":"PC",running?'R':'S',w);}
  char padded[17];snprintf(padded,sizeof(padded),"%-16.16s",a);lcd.setCursor(0,0);lcd.print(padded);
  snprintf(padded,sizeof(padded),"%-16.16s",b);lcd.setCursor(0,1);lcd.print(padded);
}
void setup(){
  pinMode(ENA,OUTPUT);pinMode(IN1,OUTPUT);pinMode(IN2,OUTPUT);drive(0);
  pinMode(ENC_A,INPUT_PULLUP);pinMode(ENC_B,INPUT_PULLUP);
  modeButton.begin();runButton.begin();stopButton.begin();
  encState=(PIND>>2)&3;attachInterrupt(digitalPinToInterrupt(ENC_A),encoderISR,CHANGE);attachInterrupt(digitalPinToInterrupt(ENC_B),encoderISR,CHANGE);
  Serial.begin(115200);Wire.begin();
#if defined(WIRE_HAS_TIMEOUT)
  Wire.setWireTimeout(3000,true);
#endif
  lcdOK=lcd.begin(16,2)==0;if(lcdOK)lcd.backlight();
  lastControl=lastWindow=millis();oldEncoder=counts();
  Serial.println(F("HELLO,TORQUE,2"));beginZero(millis());
}
void loop(){
  uint32_t now=millis();sampleCurrent(now);readSerial(now);
  // Botones se atienden DESPUES de serial: el paro fisico tiene prioridad.
  if(modeButton.pressed(now)){stopMotor();localMode=!localMode;}
  if(runButton.pressed(now)){
    if(running)stopMotor();else if(localMode){startMotor(now);}
    else stopMotor();
  }
  if(stopButton.pressed(now))stopMotor();
  if(now-lastControl>=CONTROL_MS){float dt=(now-lastControl)*0.001f;lastControl=now;updateControl(now,dt);}
  if(now-lastTelemetry>=TELEMETRY_MS){lastTelemetry=now;telemetry(now);}
  if(now-lastLCD>=250){lastLCD=now;updateLCD();}
}
