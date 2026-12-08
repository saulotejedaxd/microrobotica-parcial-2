#include <Arduino.h>
#include <Wire.h>
#include <EEPROM.h>
#include <hd44780.h>
#include <hd44780ioClass/hd44780_I2Cexp.h>
#include <util/atomic.h>
#include <math.h>

// ================= CONEXIONES =================

const uint8_t ENC_A = 2;
const uint8_t ENC_B = 3;
const uint8_t BTN_MODO = 4;
const uint8_t ENA = 5;
const uint8_t BTN_MARCHA = 7;
const uint8_t IN1 = 8;
const uint8_t IN2 = 9;
const uint8_t BTN_HOME = 10;
const uint8_t POT = A0;
const uint8_t SENSOR_HOME = 6;       // OUT infrarrojo; VCC 5V, GND comun
const uint8_t SENSOR_CORRIENTE = A1; // OUT ACS712; VCC 5V, GND comun

// ACS712: 0 = NO IDENTIFICADO, 5 = 05B, 20 = 20A, 30 = 30A.
// Tambien se configura desde el panel; se guarda en EEPROM.
const uint8_t ACS_RANGO_INICIAL = 0;
const uint8_t HOME_ACTIVO = LOW;
const int8_t SENTIDO_BUSQUEDA_HOME = -1;
const float RPM_BUSQUEDA_HOME = 12.0f;
const float RPM_APROXIMACION_HOME = 4.0f;
const uint32_t FILTRO_HOME_MS = 15;
const uint32_t PAUSA_HOME_MS = 200;
const float SEPARACION_HOME_GRADOS = 5.0f;


// ================= CALIBRACION =================

const float CUENTAS_POR_VUELTA = 880.0f;
const int8_t SIGNO_ENCODER = 1;
// El HOME queda 20 grados en el sentido negativo del encoder
// respecto al flanco de activacion del sensor infrarrojo.
const float HOME_MENOS_SENSOR_GRADOS = 20.0f;
const uint32_t HOME_MENOS_SENSOR_CUENTAS =
    (uint32_t)(HOME_MENOS_SENSOR_GRADOS * CUENTAS_POR_VUELTA / 360.0f + 0.5f);

const float TOLERANCIA_GRADOS = 2.0f;
const int32_t TOLERANCIA_HOME_CUENTAS = 3;

// ================= CONTROL =================

const float RPM_MAXIMAS = 280.0f;
const float RPM_POSICION = 120.0f;
const float RPM_HOME = 60.0f;

const int PWM_MAXIMO = 255;

const float KP_POSICION = 1.2f;
const float KP_VELOCIDAD = 1.2f;
const float KI_VELOCIDAD = 3.0f;

// AJUSTE PARA PRUEBA CON CARGA: antes era 30.
const float PWM_APOYO = 45.0f;

const float ACELERACION = 240.0f;

// ================= PROTECCIONES =================

const uint32_t PERIODO_CONTROL = 20;
const uint32_t TIEMPO_MAX_HOME = 30000;
const uint32_t TIEMPO_SIN_PULSOS = 1500;
const uint32_t TIEMPO_GUARDAR_HOME = 1500;

const float RPM_VIGILANCIA_PC = 5.0f;
const int PWM_VIGILANCIA_PC = 80;

// ================= ESTADO =================

hd44780_I2Cexp lcd;
bool lcdOK = false;

enum Estado {
  PARADO,
  CONTROL,
  VOLVIENDO_HOME
};

Estado estado = PARADO;

bool modoPosicion = true;
bool homeValido = false;
bool fallo = false;

bool pcMode = false;
bool remoteHome = false;

float pcTarget = 0;
float pcAccel = 240;
float pcDecel = 240;

uint32_t lastSet = 0;
uint32_t lastLink = 0;
bool haveSet = false;

char rxLine[80];
uint8_t rxLen = 0;
bool rxOverflow = false;
uint32_t lastByte = 0;

volatile uint32_t cuentasEncoder = 0;
volatile uint8_t estadoEncoder = 0;

const int8_t TABLA_ENCODER[16] = {
   0, -1,  1,  0,
   1,  0,  0, -1,
  -1,  0,  0,  1,
   0,  1, -1,  0
};

uint32_t cuentasHome = 0;
uint32_t cuentasAnteriores = 0;

uint32_t ultimoControl = 0;
uint32_t ultimoLCD = 0;
uint32_t ultimoSerial = 0;
uint32_t ultimoMovimiento = 0;
uint32_t inicioHome = 0;
uint32_t llegadaHomeDesde = 0;
uint32_t sinPulsosDesde = 0;

float posicion = 0;
float rpm = 0;
float referencia = 0;
float rpmRef = 0;
float integral = 0;
float potFiltrado = 0;

int pwmAplicado = 0;
int sentidoPIAnterior = 0;

char aviso1[17] = "";
char aviso2[17] = "";
uint32_t inicioAviso = 0;
bool avisoActivo = false;

// HOME usa una maquina de estados; nunca gira al encender.
enum FaseHome { PREPARAR_HOME, BUSCAR_HOME, PAUSA_SALIDA_HOME,
                SALIR_HOME, PAUSA_ENTRADA_HOME, APROXIMAR_HOME,
                ASENTAR_HOME, AJUSTAR_HOME };
FaseHome faseHome = PREPARAR_HOME;
void cambiarFaseHome(FaseHome nueva, uint32_t ahora);
uint32_t inicioFaseHome = 0, recorridoFaseHome = 0;
uint32_t salidaSensorCuenta = 0;
bool salioSensor = false;
bool homeCrudo = false, homeDetectado = false;
uint32_t cambioSensorHome = 0, cuentaCambioHome = 0, cuentaFlancoHome = 0;

uint8_t acsRango = 0;
bool corrienteCalibrada = false;
float ceroCorrienteADC = 512.0f;
float corrienteAmperios = 0, corrienteMediaADC = 0;
uint32_t ultimaMuestraUs = 0;
uint16_t muestrasCorriente = 0;
uint32_t sumaCorriente = 0;

void actualizarSensorHome(uint32_t ahora) {
  bool activo = digitalRead(SENSOR_HOME) == HOME_ACTIVO;
  if (activo != homeCrudo) {
    homeCrudo = activo;
    cambioSensorHome = ahora;
    // Captura el borde inicial; el filtro confirma que no fue ruido.
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { cuentaCambioHome = cuentasEncoder; }
  }
  if (homeDetectado != homeCrudo && ahora - cambioSensorHome >= FILTRO_HOME_MS) {
    homeDetectado = homeCrudo;
    cuentaFlancoHome = cuentaCambioHome;
  }
}

float sensibilidadACS(uint8_t rango) {
  return rango == 5 ? 0.185f : rango == 20 ? 0.100f : rango == 30 ? 0.066f : 0;
}

void calibrarCorriente() {
  // Motor deshabilitado. No mover el eje durante este segundo al encender.
  uint32_t antes;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { antes = cuentasEncoder; }
  delay(400);
  uint32_t suma = 0;
  analogRead(SENSOR_CORRIENTE);
  for (uint16_t i = 0; i < 512; ++i) {
    suma += analogRead(SENSOR_CORRIENTE);
    delayMicroseconds(1000);
  }
  ceroCorrienteADC = suma / 512.0f;
  uint32_t despues;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { despues = cuentasEncoder; }
  corrienteCalibrada = antes == despues && ceroCorrienteADC > 400 && ceroCorrienteADC < 624;
  corrienteAmperios = corrienteMediaADC = 0;
}

void muestrearCorriente() {
  uint32_t ahoraUs = micros();
  // Intervalos variables para no muestrear siempre la misma fase del PWM.
  uint16_t intervalo = 733 + (muestrasCorriente % 7) * 37;
  if (ahoraUs - ultimaMuestraUs < intervalo) return;
  ultimaMuestraUs = ahoraUs;
  analogRead(SENSOR_CORRIENTE); // descarta la primera conversion tras cambiar el multiplexor
  sumaCorriente += analogRead(SENSOR_CORRIENTE);
  if (++muestrasCorriente < 64) return;
  float media = sumaCorriente / 64.0f - ceroCorrienteADC;
  corrienteMediaADC += 0.25f * (media - corrienteMediaADC);
  float sens = sensibilidadACS(acsRango);
  // DEFAULT ADC y ACS comparten 5 V: conversion ratiometrica.
  // Magnitud de corriente media en el cable del MOTOR, no RMS ni corriente de fuente.
  corrienteAmperios = sens > 0 ? fabsf(corrienteMediaADC) * (5.0f / 1024.0f) / sens : 0;
  muestrasCorriente = 0;
  sumaCorriente = 0;
}

// ================= BOTONES =================

struct Boton {
  uint8_t pin;

  bool estable = HIGH;
  bool anterior = HIGH;
  bool pulsado = false;
  bool soltado = false;

  uint32_t cambio = 0;

  explicit Boton(uint8_t p) : pin(p) {}

  void iniciar() {
    pinMode(pin, INPUT_PULLUP);
    estable = anterior = digitalRead(pin);
    cambio = millis();
  }

  void actualizar(uint32_t ahora) {
    pulsado = false;
    soltado = false;

    bool lectura = digitalRead(pin);

    if (lectura != anterior) {
      anterior = lectura;
      cambio = ahora;
    }

    if (lectura != estable && ahora - cambio >= 30) {
      estable = lectura;
      pulsado = (estable == LOW);
      soltado = (estable == HIGH);
    }
  }

  bool abajo() const {
    return estable == LOW;
  }
};

Boton botonModo(BTN_MODO);
Boton botonMarcha(BTN_MARCHA);
Boton botonHome(BTN_HOME);

uint32_t inicioPulsacion = 0;
bool permitirAccionMarcha = false;
bool largaAtendida = false;

// ================= UTILIDADES =================

float limitar(float valor, float minimo, float maximo) {
  return valor < minimo ? minimo :
         (valor > maximo ? maximo : valor);
}

void encoderISR() {
  uint8_t nuevo = (PIND >> 2) & 0x03;

  int8_t paso =
      TABLA_ENCODER[(estadoEncoder << 2) | nuevo];

  cuentasEncoder += (int8_t)(paso * SIGNO_ENCODER);
  estadoEncoder = nuevo;
}

uint32_t leerCuentas() {
  uint32_t resultado;

  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    resultado = cuentasEncoder;
  }

  return resultado;
}

void aviso(const char *linea1, const char *linea2) {
  snprintf(aviso1, sizeof(aviso1), "%s", linea1);
  snprintf(aviso2, sizeof(aviso2), "%s", linea2);

  inicioAviso = millis();
  avisoActivo = true;
}

// ================= SALIDA AL MOTOR =================

void aplicarMotor(int pwm) {
  pwm = constrain(pwm, -PWM_MAXIMO, PWM_MAXIMO);

  int sentidoNuevo = (pwm > 0) - (pwm < 0);
  int sentidoViejo =
      (pwmAplicado > 0) - (pwmAplicado < 0);

  if (sentidoNuevo != sentidoViejo) {
    analogWrite(ENA, 0);
    digitalWrite(IN1, LOW);
    digitalWrite(IN2, LOW);
    delayMicroseconds(10);
  }

  if (pwm == 0) {
    analogWrite(ENA, 0);
    digitalWrite(IN1, LOW);
    digitalWrite(IN2, LOW);
  } else {
    digitalWrite(IN1, pwm > 0 ? HIGH : LOW);
    digitalWrite(IN2, pwm > 0 ? LOW : HIGH);
    analogWrite(ENA, abs(pwm));
  }

  pwmAplicado = pwm;
}

void reiniciarControl() {
  integral = 0;
  rpmRef = 0;
  sentidoPIAnterior = 0;
  sinPulsosDesde = 0;
}

void detenerMotor() {
  estado = PARADO;
  remoteHome = false;
  pcTarget = 0;
  haveSet = false;

  reiniciarControl();
  llegadaHomeDesde = 0;
  aplicarMotor(0);
}

void declararFallo(const char *motivo) {
  detenerMotor();

  fallo = true;
  homeValido = false;

  aviso("FALLO: detenido", motivo);

  Serial.print(F("FALLO: "));
  Serial.println(motivo);
}

// ================= HOME =================

void guardarHome(uint32_t) {
  // Un cero manual ya no debe desplazar la referencia fisica del sensor.
  aviso("Cero por sensor", "Pulsa HOME D10");
}

void cambiarFaseHome(FaseHome nueva, uint32_t ahora) {
  aplicarMotor(0);
  reiniciarControl();
  faseHome = nueva;
  inicioFaseHome = ahora;
  recorridoFaseHome = 0;
}

void iniciarHome(uint32_t ahora) {
  if (fallo) {
    aviso("Hay un fallo", "D7 para limpiar");
    return;
  }
  detenerMotor();
  homeValido = false;
  modoPosicion = true;
  referencia = 0;
  inicioHome = ahora;
  salioSensor = false;
  cambiarFaseHome(PREPARAR_HOME, ahora);
  estado = VOLVIENDO_HOME;
  avisoActivo = false;
}

// Devuelve true solamente durante una fase que necesita velocidad.
bool objetivoHome(uint32_t ahora, uint32_t cuentas, int32_t incremento, float &objetivo) {
  recorridoFaseHome += (uint32_t)labs(incremento);
  uint32_t limite = (uint32_t)(CUENTAS_POR_VUELTA *
                     (faseHome == BUSCAR_HOME ? 1.25f : 0.25f));
  if (recorridoFaseHome > limite) {
    declararFallo("Recorrido HOME");
    return false;
  }
  switch (faseHome) {
    case PREPARAR_HOME:
    case PAUSA_SALIDA_HOME:
    case PAUSA_ENTRADA_HOME:
      aplicarMotor(0);
      if (ahora - inicioFaseHome < PAUSA_HOME_MS || ahora - ultimoMovimiento < 150) return false;
      if (faseHome == PREPARAR_HOME) {
        cambiarFaseHome(homeDetectado ? SALIR_HOME : BUSCAR_HOME, ahora);
      } else if (faseHome == PAUSA_SALIDA_HOME) {
        salioSensor = false;
        cambiarFaseHome(SALIR_HOME, ahora);
      } else {
        cambiarFaseHome(APROXIMAR_HOME, ahora);
      }
      return false;
    case BUSCAR_HOME:
      if (homeDetectado) {
        cambiarFaseHome(PAUSA_SALIDA_HOME, ahora);
        return false;
      }
      objetivo = SENTIDO_BUSQUEDA_HOME * RPM_BUSQUEDA_HOME;
      return true;
    case SALIR_HOME:
      if (homeDetectado) salioSensor = false;
      else if (!salioSensor) { salioSensor = true; salidaSensorCuenta = cuentas; }
      if (salioSensor && labs((int32_t)(cuentas - salidaSensorCuenta)) >=
          (int32_t)(SEPARACION_HOME_GRADOS * CUENTAS_POR_VUELTA / 360.0f)) {
        cambiarFaseHome(PAUSA_ENTRADA_HOME, ahora);
        return false;
      }
      objetivo = -SENTIDO_BUSQUEDA_HOME * RPM_BUSQUEDA_HOME;
      return true;
    case APROXIMAR_HOME:
      if (homeDetectado) {
        // El flanco sigue siendo la referencia fisica. El nuevo cero
        // esta 20 grados antes (en coordenadas del encoder).
        // uint32_t utiliza aritmetica modular igual que el encoder.
        cuentasHome = cuentaFlancoHome - HOME_MENOS_SENSOR_CUENTAS;
        cambiarFaseHome(ASENTAR_HOME, ahora);
        return false;
      }
      objetivo = SENTIDO_BUSQUEDA_HOME * RPM_APROXIMACION_HOME;
      return true;
    case ASENTAR_HOME:
      aplicarMotor(0);
      if (ahora - inicioFaseHome >= PAUSA_HOME_MS && ahora - ultimoMovimiento >= 150) {
        cambiarFaseHome(AJUSTAR_HOME, ahora);
      }
      return false;
    case AJUSTAR_HOME:
      return false; // El regulador de posicion vuelve al HOME desplazado 20 grados.
  }
  return false;
}

// ================= CONTROLES FISICOS =================

void atenderBotones(uint32_t ahora) {
  botonModo.actualizar(ahora);
  botonMarcha.actualizar(ahora);
  botonHome.actualizar(ahora);

  if (botonModo.pulsado) {
    pcMode = false;
    detenerMotor();

    modoPosicion = !modoPosicion;
    permitirAccionMarcha = false;

    aviso(
      modoPosicion ? "Modo POSICION" : "Modo VELOCIDAD",
      "D7 para iniciar"
    );
  }

  if (botonMarcha.pulsado) {
    inicioPulsacion = ahora;
    largaAtendida = false;

    permitirAccionMarcha =
        estado == PARADO &&
        !botonModo.abajo() &&
        !botonHome.abajo();

    if (estado != PARADO) {
      pcMode = false;
      detenerMotor();
      aviso("Motor detenido", "D7 para iniciar");
    }
  }

  if (botonMarcha.abajo() &&
      permitirAccionMarcha &&
      !largaAtendida &&
      ahora - inicioPulsacion >= TIEMPO_GUARDAR_HOME) {

    largaAtendida = true;

    if (fallo) {
      aviso("Hay un fallo", "Pulsa D7 corto");
    } else {
      guardarHome(ahora);
    }
  }

  if (botonMarcha.soltado) {
    if (permitirAccionMarcha && !largaAtendida) {
      if (fallo) {
        fallo = false;
        aviso("Fallo borrado", "Pulsa HOME D10");

      } else if (pcMode) {
        aviso("Modo PC", "Iniciar en panel");

      } else if (modoPosicion && !homeValido) {
        aviso("Falta HOME fisico", "Pulsa HOME D10");

      } else {
        reiniciarControl();
        estado = CONTROL;
        aviso("Motor activo", "D7 para parar");
      }
    }

    permitirAccionMarcha = false;
  }

  if (botonHome.pulsado &&
      !botonMarcha.abajo() &&
      !botonMarcha.soltado &&
      !botonModo.abajo()) {

    if (pcMode) detenerMotor();

    pcMode = false;
    iniciarHome(ahora);
  }
}

// ================= REGULADOR PI =================

// La integral se almacena directamente en unidades de PWM.
// Se conserva anti-windup y reinicio al cambiar de sentido.
int calcularPWM(float objetivoRPM, float medidaRPM, float dt) {
  int sentido =
      (objetivoRPM > 0.01f) - (objetivoRPM < -0.01f);

  if (sentido != sentidoPIAnterior) {
    integral = 0;
    sentidoPIAnterior = sentido;
  }

  if (sentido == 0) {
    integral = 0;
    return 0;
  }

  float errorRPM = objetivoRPM - medidaRPM;
  float apoyo = sentido * PWM_APOYO;

  float integralNueva =
      integral + KI_VELOCIDAD * errorRPM * dt;

  float propuesta =
      apoyo + KP_VELOCIDAD * errorRPM + integralNueva;

  bool noSaturada =
      propuesta >= -PWM_MAXIMO &&
      propuesta <= PWM_MAXIMO;

  bool recupera =
      (propuesta > PWM_MAXIMO && errorRPM < 0) ||
      (propuesta < -PWM_MAXIMO && errorRPM > 0);

  if (noSaturada || recupera) {
    integral = limitar(
        integralNueva, -PWM_MAXIMO, PWM_MAXIMO);
  }

  float salida =
      apoyo + KP_VELOCIDAD * errorRPM + integral;

  return (int)roundf(
      limitar(salida, -PWM_MAXIMO, PWM_MAXIMO));
}

// ================= CONTROL PRINCIPAL =================

void actualizarControl(uint32_t ahora, float dt) {
  uint32_t cuentas = leerCuentas();

  int32_t incremento =
      (int32_t)(cuentas - cuentasAnteriores);

  cuentasAnteriores = cuentas;

  int32_t desdeHome =
      (int32_t)(cuentas - cuentasHome);

  if (incremento != 0) {
    ultimoMovimiento = ahora;
  }

  posicion =
      (float)desdeHome * 360.0f / CUENTAS_POR_VUELTA;

  float rpmInstantaneas =
      (float)incremento * 60.0f /
      (CUENTAS_POR_VUELTA * dt);

  rpm +=
      dt / (0.08f + dt) * (rpmInstantaneas - rpm);

  analogRead(POT); // descarta conversion tras A1
  potFiltrado +=
      dt / (0.06f + dt) *
      (analogRead(POT) - potFiltrado);

  float fraccion =
      limitar((potFiltrado - 5.0f) / 1013.0f, 0, 1);

  if (pcMode) {
    referencia = pcTarget;

  } else if (estado == VOLVIENDO_HOME) {
    referencia = 0;

  } else if (modoPosicion) {
    referencia = fraccion * 360.0f;

  } else {
    float mando = fraccion * 2.0f - 1.0f;

    if (fabsf(mando) < 0.03f) {
      mando = 0;
    } else {
      mando =
          (mando > 0 ? 1.0f : -1.0f) *
          (fabsf(mando) - 0.03f) / 0.97f;
    }

    referencia = mando * RPM_MAXIMAS;
  }

  if (estado == PARADO) {
    aplicarMotor(0);
    return;
  }

  if (estado == VOLVIENDO_HOME &&
      ahora - inicioHome >= TIEMPO_MAX_HOME) {
    declararFallo("Tiempo HOME");
    return;
  }

  if ((pcMode &&
       (!haveSet || ahora - lastSet > 1000)) ||
      (remoteHome && ahora - lastLink > 1000)) {
    declararFallo("Sin enlace PC");
    return;
  }

  float objetivoRPM = 0;

  if (estado == VOLVIENDO_HOME && faseHome != AJUSTAR_HOME) {
    if (!objetivoHome(ahora, cuentas, incremento, objetivoRPM)) return;
  } else if (!pcMode && modoPosicion) {
    float errorPosicion = referencia - posicion;

    bool dentro =
        estado == VOLVIENDO_HOME
        ? (desdeHome >= -TOLERANCIA_HOME_CUENTAS &&
           desdeHome <= TOLERANCIA_HOME_CUENTAS)
        : fabsf(errorPosicion) <= TOLERANCIA_GRADOS;

    if (dentro) {
      aplicarMotor(0);
      reiniciarControl();

      if (estado == VOLVIENDO_HOME) {
        if (llegadaHomeDesde == 0) {
          llegadaHomeDesde = ahora;
        }

        if (ahora - llegadaHomeDesde >= 300 &&
            ahora - ultimoMovimiento >= 150) {
          detenerMotor();
          homeValido = true;
          aviso("HOME -20 grados", "D7: usar pot");
        }
      }

      return;
    }

    llegadaHomeDesde = 0;

    float limiteRPM =
        estado == VOLVIENDO_HOME
        ? RPM_APROXIMACION_HOME : RPM_POSICION;

    objetivoRPM = limitar(
        KP_POSICION * errorPosicion,
        -limiteRPM,
        limiteRPM
    );

    float limiteFrenado = sqrtf(
        2.0f * ACELERACION *
        fabsf(errorPosicion) / 6.0f
    );

    objetivoRPM = limitar(
        objetivoRPM, -limiteFrenado, limiteFrenado);

  } else {
    objetivoRPM = referencia;
  }

  float tasa = estado == VOLVIENDO_HOME ? 30.0f : ACELERACION;

  if (pcMode) {
    if (rpmRef * objetivoRPM < 0) {
      objetivoRPM = 0;
      tasa = pcDecel;
    } else {
      tasa =
          fabsf(objetivoRPM) < fabsf(rpmRef)
          ? pcDecel : pcAccel;
    }
  }

  float paso = tasa * dt;

  rpmRef += limitar(
      objetivoRPM - rpmRef, -paso, paso);

  aplicarMotor(calcularPWM(rpmRef, rpm, dt));

  // Protecciones conservadas.
  bool vigilarMovimiento = fabsf(rpmRef) >= 0.1f;

  if (pcMode) {
    vigilarMovimiento =
        fabsf(rpmRef) >= RPM_VIGILANCIA_PC ||
        abs(pwmAplicado) >= PWM_VIGILANCIA_PC;
  }

  if (incremento != 0 ||
      abs(pwmAplicado) < 20 ||
      !vigilarMovimiento) {

    sinPulsosDesde = 0;

  } else {
    if (sinPulsosDesde == 0) {
      sinPulsosDesde = ahora;
    }

    if (ahora - sinPulsosDesde >= TIEMPO_SIN_PULSOS) {
      declararFallo("Sin pulsos");
    }
  }
}

// ================= LCD =================

void escribirLCD(uint8_t fila, const char *texto) {
  char linea[17];

  snprintf(linea, sizeof(linea), "%-16.16s", texto);

  lcd.setCursor(0, fila);
  lcd.print(linea);
}

void actualizarLCD(uint32_t ahora) {
  if (!lcdOK) return;

  if (avisoActivo && ahora - inicioAviso < 1800) {
    escribirLCD(0, aviso1);
    escribirLCD(1, aviso2);
    return;
  }

  avisoActivo = false;

  char linea[17];
  char numero[24];

  char estadoLetra =
      fallo ? 'F' :
      (estado == PARADO ? 'S' :
      (estado == VOLVIENDO_HOME ? 'H' : 'R'));

  const char *modo =
      pcMode ? "PC " :
      (estado == VOLVIENDO_HOME ? "HOM" :
      (modoPosicion ? "POS" : "VEL"));

  dtostrf(referencia, 6, 1, numero);

  snprintf(
      linea, sizeof(linea),
      "%s %c R:%s", modo, estadoLetra, numero);

  escribirLCD(0, linea);

  if (estado == VOLVIENDO_HOME) {
    const char *fase = faseHome == BUSCAR_HOME ? "Buscando" :
      faseHome == SALIR_HOME ? "Saliendo" :
      faseHome == APROXIMAR_HOME ? "Acercando" : "Ajustando";
    snprintf(linea, sizeof(linea), "HOME %-9s %c", fase, homeDetectado ? '*' : '-');
    escribirLCD(0, linea);
  }
  float actual = !pcMode && modoPosicion ? posicion : rpm;
  dtostrf(limitar(actual, -9999, 99999), 5, 0, numero);
  if (!pcMode && modoPosicion && !homeValido) strcpy(numero, "  ---");
  char amperios[10];
  if (!corrienteCalibrada) strcpy(amperios, "ERR");
  else if (!sensibilidadACS(acsRango)) strcpy(amperios, "---");
  else dtostrf(limitar(corrienteAmperios, 0, 99.99f), 4, 2, amperios);
  snprintf(linea, sizeof(linea), "%c:%s I:%sA",
           !pcMode && modoPosicion ? 'P' : 'V', numero, amperios);

  escribirLCD(1, linea);
}

// ================= PROTOCOLO PC =================

void hello() {
  Serial.println(F("HELLO,MOTOR9,1,880"));
}

bool numberToken(char *token, float &out) {
  if (!token || !*token) return false;

  char *end;
  out = strtod(token, &end);

  return *end == '\0' && isfinite(out);
}

void commandError(const __FlashStringHelper *why) {
  Serial.print(F("ERR,"));
  Serial.println(why);
}

void serialCommand(uint32_t now) {
  char *cmd = strtok(rxLine, ",");
  if (!cmd) return;

  if (!strcmp(cmd, "SET")) {
    float target, acc, dec;

    bool valid = numberToken(strtok(NULL, ","), target);
    valid = numberToken(strtok(NULL, ","), acc) && valid;
    valid = numberToken(strtok(NULL, ","), dec) && valid;

    if (!valid ||
        strtok(NULL, ",") ||
        fabsf(target) > RPM_MAXIMAS ||
        acc < 1 || acc > 1000 ||
        dec < 1 || dec > 1000) {
      commandError(F("PARAM"));
      return;
    }

    if (!pcMode || fallo) {
      commandError(F("MODE"));
      return;
    }

    pcTarget = target;
    pcAccel = acc;
    pcDecel = dec;
    lastSet = lastLink = now;
    haveSet = true;

    return;
  }

  if (!strcmp(cmd, "MODE")) {
    char *mode = strtok(NULL, ",");

    if (!mode ||
        strtok(NULL, ",") ||
        (strcmp(mode, "PC") && strcmp(mode, "LOCAL"))) {
      commandError(F("MODE"));
      return;
    }

    detenerMotor();
    pcMode = !strcmp(mode, "PC");

    Serial.println(F("OK,MODE"));
    return;
  }

  if (!strcmp(cmd, "ACS")) {
    float rango;
    if (!numberToken(strtok(NULL, ","), rango) || strtok(NULL, ",") ||
        (rango != 5 && rango != 20 && rango != 30)) {
      commandError(F("PARAM")); return;
    }
    if (estado != PARADO) { commandError(F("STOP_FIRST")); return; }
    acsRango = (uint8_t)rango;
    EEPROM.update(100, 0xAC);
    EEPROM.update(101, acsRango);
    EEPROM.update(102, (uint8_t)~acsRango);
    aviso("Rango ACS listo", "Lectura en amperes");
    Serial.println(F("OK,ACS"));
    return;
  }

  if (strtok(NULL, ",")) {
    commandError(F("PARAM"));
    return;
  }

  if (!strcmp(cmd, "HELLO?")) {
    hello();
    return;
  }

  if (!strcmp(cmd, "PING")) {
    lastLink = now;
    return;
  }

  if (!strcmp(cmd, "STOP")) {
    detenerMotor();
    Serial.println(F("OK,STOP"));

  } else if (!strcmp(cmd, "RUN")) {
    if (fallo ||
        !pcMode ||
        !haveSet ||
        now - lastSet > 500) {
      commandError(F("START"));
      return;
    }

    reiniciarControl();
    estado = CONTROL;

    Serial.println(F("OK,RUN"));

  } else if (!strcmp(cmd, "ZERO")) {
    commandError(F("USE_HOME")); // Solo el borde fisico establece el cero.

  } else if (!strcmp(cmd, "HOME")) {
    if (fallo) {
      commandError(F("NO_HOME"));
      return;
    }

    pcMode = false;
    iniciarHome(now);

    remoteHome = true;
    lastLink = now;

    Serial.println(F("OK,HOME"));

  } else if (!strcmp(cmd, "CLEAR")) {
    detenerMotor();
    fallo = false;

    Serial.println(F("OK,CLEAR"));

  } else {
    commandError(F("COMMAND"));
  }
}

void readSerial(uint32_t now) {
  if ((rxLen || rxOverflow) && now - lastByte > 250) {
    rxLen = 0;
    rxOverflow = false;
  }

  uint8_t budget = 64;

  while (Serial.available() && budget--) {
    char c = Serial.read();
    lastByte = now;

    if (c == '\r') continue;

    if (c == '\n') {
      if (rxOverflow) {
        commandError(F("LINE"));
      } else {
        rxLine[rxLen] = '\0';
        serialCommand(now);
      }

      rxLen = 0;
      rxOverflow = false;

    } else if (rxLen < sizeof(rxLine) - 1 && !rxOverflow) {
      rxLine[rxLen++] = c;

    } else {
      rxOverflow = true;
    }
  }
}

// ================= TELEMETRIA =================

void telemetry(uint32_t now) {
  Serial.print(F("T,1,"));
  Serial.print(now);
  Serial.print(',');

  Serial.print(
      pcMode ? 2 :
      (estado == VOLVIENDO_HOME ? 3 :
      (modoPosicion ? 0 : 1)));

  Serial.print(',');
  Serial.print((int)estado);
  Serial.print(',');
  Serial.print(homeValido);
  Serial.print(',');
  Serial.print(fallo);

  float request =
      pcMode ? pcTarget :
      (modoPosicion
        ? KP_POSICION * (referencia - posicion)
        : referencia);

  if (estado == VOLVIENDO_HOME) request = rpmRef;
  if (estado == PARADO) request = 0;

  Serial.print(',');
  Serial.print(request, 2);
  Serial.print(',');
  Serial.print(rpmRef, 2);
  Serial.print(',');
  Serial.print(rpm, 2);
  Serial.print(',');
  Serial.print(posicion, 2);
  Serial.print(',');
  Serial.println(pwmAplicado);
}

// ================= INICIO =================

void setup() {
  pinMode(ENA, OUTPUT);
  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);

  aplicarMotor(0);

  pinMode(SENSOR_HOME, INPUT_PULLUP);
  pinMode(SENSOR_CORRIENTE, INPUT);
  pinMode(ENC_A, INPUT_PULLUP);
  pinMode(ENC_B, INPUT_PULLUP);

  botonModo.iniciar();
  botonMarcha.iniciar();
  botonHome.iniciar();

  estadoEncoder = (PIND >> 2) & 0x03;

  attachInterrupt(
      digitalPinToInterrupt(ENC_A),
      encoderISR,
      CHANGE);

  attachInterrupt(
      digitalPinToInterrupt(ENC_B),
      encoderISR,
      CHANGE);

  Serial.begin(115200);
  Wire.begin();

#if defined(WIRE_HAS_TIMEOUT)
  Wire.setWireTimeout(3000, true);
#endif

  lcdOK = lcd.begin(16, 2) == 0;
  if (lcdOK) lcd.backlight();

  acsRango = ACS_RANGO_INICIAL;
  uint8_t guardado = EEPROM.read(101);
  if (!sensibilidadACS(acsRango) && EEPROM.read(100) == 0xAC &&
      EEPROM.read(102) == (uint8_t)~guardado && sensibilidadACS(guardado)) acsRango = guardado;
  if (lcdOK) { escribirLCD(0, "Calibrando ACS"); escribirLCD(1, "No mover el eje"); }
  calibrarCorriente();
  homeCrudo = homeDetectado = digitalRead(SENSOR_HOME) == HOME_ACTIVO;
  cambioSensorHome = millis();
  cuentaCambioHome = cuentaFlancoHome = leerCuentas();
  cuentasAnteriores = cuentasHome = leerCuentas();
  potFiltrado = analogRead(POT);

  ultimoControl = ultimoMovimiento = millis();

  aviso("Cero por sensor", "Pulsa HOME D10");
  hello();
}

// ================= BUCLE =================

void loop() {
  uint32_t ahora = millis();

  actualizarSensorHome(ahora);
  muestrearCorriente();
  readSerial(ahora);
  atenderBotones(ahora);

  uint32_t transcurrido = ahora - ultimoControl;

  if (transcurrido >= PERIODO_CONTROL) {
    ultimoControl = ahora;

    if (transcurrido > 250 && estado != PARADO) {
      declararFallo("Pausa de control");
    }

    actualizarControl(ahora, transcurrido * 0.001f);
  }

  if (ahora - ultimoLCD >= 250) {
    ultimoLCD = ahora;
    actualizarLCD(ahora);
  }

  if (ahora - ultimoSerial >= 100) {
    ultimoSerial = ahora;
    telemetry(ahora);
  }
}
