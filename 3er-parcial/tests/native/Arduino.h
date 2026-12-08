
#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <sstream>
#include <algorithm>
using std::isfinite;
#define HIGH 1
#define LOW 0
#define OUTPUT 1
#define INPUT_PULLUP 2
#define CHANGE 3
#define A0 14
#define A1 15
#define INPUT 0
struct __FlashStringHelper {};
#define F(x) reinterpret_cast<const __FlashStringHelper *>(x)
uint32_t fakeTime=1000;
int pins[32], pot=0, adcCurrent=512;
uint8_t PIND=0;
uint32_t millis(){return fakeTime;}
void pinMode(int,int){}
void digitalWrite(int,int){}
int digitalRead(int p){return pins[p];}
int analogRead(int p){return p==A1 ? adcCurrent : pot;}
void analogWrite(int,int){}
void delayMicroseconds(int){}
uint32_t micros(){return fakeTime*1000;}
int digitalPinToInterrupt(int p){return p;}
void attachInterrupt(int,void(*)(),int){}
template<class T>T constrain(T x,T a,T b){return std::max(a,std::min(b,x));}
char *dtostrf(double x,signed char width,unsigned char prec,char *buf){
  sprintf(buf,"%*.*f",width,prec,x);return buf;
}
struct SerialMock{
 std::string input, output;
 void begin(int){}
 int available(){return input.size();}
 char read(){char c=input[0];input.erase(0,1);return c;}
 void print(const __FlashStringHelper *v){output+=reinterpret_cast<const char *>(v);}
 template<class T>void print(T v){std::ostringstream s;s<<v;output+=s.str();}
 void print(float v,int){print(v);}
 template<class T>void println(T v){print(v);output+='\n';}
 void println(float v,int p){print(v,p);output+='\n';}
} Serial;
