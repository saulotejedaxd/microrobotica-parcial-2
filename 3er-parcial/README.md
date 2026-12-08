# 3er parcial — Control de torque estimado por corriente

**Materia:** Microrrobótica. **Docente:** José Ramón Navarro Márquez.
**Equipo:** completar los nombres de los integrantes antes de entregar.

**Estado:** software preparado y comprobado por compilación y pruebas simuladas.
Faltan la validación física, capturas obtenidas del motor y el video. El cálculo
de Kt usa una medición reportada por el usuario y una masa nominal; es preliminar.
No se presentan señales sintéticas como evidencia experimental.

Repositorio de entrega: [microrobotica-parcial-2 / 3er-parcial](https://github.com/saulotejedaxd/microrobotica-parcial-2/tree/main/3er-parcial).

**Actualización: panel simplificado.** Es compatible con el firmware TORQUE
versión 2 del ZIP Manual PWM255: si ya está cargado, solo hay que abrir el
panel nuevo. La prueba no termina por tiempo:
INICIAR arranca; PARAR/Escape/D7/D10 detienen. En POT, D7 alterna inicio/paro.
El PI dispone de PWM hasta 255/255, con subida gradual y límite de corriente.

### Uso rápido

1. Ejecutar `instalar_y_abrir.bat` dentro de esta carpeta y conectar el Arduino.
2. Elegir **Esfuerzo de 0 a 100%** y **Sentido A / Sentido contrario**.
3. Pulsar **INICIAR**. Para cambiar mientras funciona, mover la barra y pulsar
   **Aplicar esfuerzo mientras gira**. La barra sola no envía comandos.
4. Pulsar **PARAR**, siempre visible arriba, o Escape para detener.
5. **Guardar datos y gráficas** exporta la prueba. El registro técnico,
   calibración, Kt y ganancias están en **Ajustes y calibración**.

El porcentaje es una fracción del límite de corriente: con límite 0.50 A,
10% solicita 0.05 A, 50% solicita 0.25 A y 100% solicita 0.50 A.
No es un porcentaje del peso máximo del motor. El torque objetivo mostrado
se calcula como Kt·Iobjetivo. Los errores indican su causa y qué revisar;
por ejemplo, fallo 6 muestra que el encoder reportó más de 60 RPM.

## 1. Hardware utilizado y alcance

Se implementa para **Arduino Uno R3 + L298N + ACS712 ELC-20A**, confirmados por
el equipo, y motorreductor GA25-370 rotulado 12 V / 280 RPM con encoder de
880 cuentas/vuelta configuradas. Se conserva LCD I2C, potenciómetro y pulsadores.
La actividad menciona ESP32 y ACS712-05B/IBT-2; aquí se documenta la adaptación
al material disponible. Si la placa ESP32 es un requisito obligatorio del
profesor, esta variante Uno debe acordarse con él: no es firmware ESP32.

El firmware de esta carpeta es un **banco dedicado a control de corriente**.
El proyecto de posición/velocidad/HOME original está conservado íntegro en
[`../Firmware/Commit5_HOME_Corriente`](../Firmware/Commit5_HOME_Corriente/) y
[`../Simulacion/Commit5_HOME_Corriente`](../Simulacion/Commit5_HOME_Corriente/).
Se carga un sketch a la vez. En el banco de torque, D10 es paro adicional;
no ejecuta HOME y los nueve perfiles de velocidad pertenecen a la entrega anterior.

## 2. Conexiones

| Pin Uno | Conexión |
|---|---|
| D2 / D3 | Encoder A / B; alimentación del encoder a 5 V y GND según su placa |
| D5 | ENA del L298N; retirar jumper ENA |
| D8 / D9 | IN1 / IN2 del L298N |
| A1 | OUT del ACS712 ELC-20A |
| 5V / GND | VCC / GND del ACS712; referencia común |
| A0 | Cursor del potenciómetro; extremos 5 V y GND |
| A4 / A5 | SDA / SCL del LCD I2C; LCD alimentado a 5 V |
| D4 a GND | Alterna PC/POT y detiene |
| D7 a GND | Para; en modo POT inicia si está detenido, sin temporizador |
| D10 a GND | Paro adicional en este firmware |
| D6 | Sensor óptico puede permanecer conectado; no se usa para torque |

Potencia, con todo apagado al cablear:

```text
Fuente +12 V ── borne +12V del L298N
Fuente GND  ── GND del L298N ── GND Arduino

OUT1 L298N ── tornillo ACS712 ── tornillo ACS712 ── cable 1 MOTOR
OUT2 L298N ───────────────────────────────────── cable 2 MOTOR

ACS712: VCC → 5V, GND → GND, OUT → A1
```

Los tornillos del ACS712 están **en serie con un cable del motor**, nunca
entre +12 V y GND. Así se observa corriente del devanado y no solo corriente
de entrada al puente. Mantener la alimentación externa de potencia y el USB
del Uno. Para un módulo L298N estándar con regulador y jumper 5V-EN usando
12 V, su borne 5 V se deja sin conectar al 5 V del Uno; comprobar la serigrafía
del módulo concreto. No cambiar ENA D5 por alimentación de 5 V.

## 3. Calibración del ACS712

La foto confirma **ELC-20A**. Su sensibilidad nominal es **100 mV/A a 5 V**,
no 185 mV/A (versión de 5 A). Fuente: [Allegro, ficha ACS712](https://www.allegromicro.com/-/media/files/datasheets/acs712-datasheet.pdf).

Al encender o pulsar **Calibrar cero**, el motor está deshabilitado. Tras
400 ms de espera se promedian 512 conversiones. El eje debe permanecer quieto.
Se registra media y desviación estándar; se rechaza movimiento, media fuera
de 400..624 cuentas o desviación mayor de 3 cuentas. Estas son comprobaciones
de plausibilidad, no garantizan detectar cualquier cable desconectado.

Se calcula:

```text
offset = promedio(ADC sin corriente)
Vout − Voffset = (ADCpromedio − offset) · 5 / 1024
I_firmada = (ADCpromedio − offset) · 5 / (1024 · 0.100)
ganancia nominal = 0.048828125 A/cuenta
```

El sensor y la referencia DEFAULT del ADC comparten 5 V, por lo que la
conversión nominal es ratiométrica. No se debe cambiar la referencia del ADC
sin recalcular la conversión. El muestreo usa intervalos variables de alrededor
de 0.7–1 ms para evitar fijarse siempre a la misma fase del PWM. Se promedia
cada ventana del control y después se aplica un filtro de primer orden de
30 ms. La realimentación es la **magnitud de esa corriente media**; no RMS
ni promedio de valores absolutos de muestras individuales.

### Comprobación de ganancia con amperímetro

1. Calibrar cero con salida deshabilitada; anotar `offset_adc` y `ruido_adc` del CSV.
2. Medir una corriente de referencia con amperímetro apropiado en serie con
   el mismo cable del motor. Registrar el promedio ADC bajo esa condición.
3. `ganancia = I_patron / abs(ADC_carga − ADC_cero)` en A/cuenta.
4. Introducirla en **Ganancia ACS [A/cuenta]** y repetir la medición. Se aplica
   al iniciar una prueba; no se guarda en EEPROM.

La función `calibrar_ganancia` de `software/modelo.py` ayuda al cálculo y
rechaza diferencias menores de dos cuentas. Conviene una diferencia mayor
de diez cuentas si el conjunto permite esa corriente dentro de sus límites;
no aumentar corriente solo para superar ese umbral sin verificar motor/driver.
No se ha realizado esta verificación de ganancia en el hardware del equipo.

## 4. Cálculo de Kt con los datos disponibles

El usuario confirmó el **2026-12-08**:

- Brazo de **3 cm**, del eje al punto donde cuelga el teléfono.
- **0.05 A mientras sostiene el iPhone 17 Pro**.
- Hardware Uno + L298N + ACS712 de 20 A.

Apple publica **206 g** para iPhone 17 Pro sin accesorios:
[especificaciones oficiales](https://support.apple.com/en-us/125090).
Esta masa es nominal, no una pesada de teléfono + funda + sujeción.
Suponiendo brazo horizontal, fuerza perpendicular y sin incluir el peso del
brazo, el cálculo es:

```text
m = 206 g = 0.206 kg
r = 3 cm = 0.03 m
g = 9.81 m/s²
τcarga = m·g·r = 0.206·9.81·0.03 = 0.0606258 N·m
Kt_efectivo ≈ τcarga / I = 0.0606258 / 0.05 = 1.212516 N·m/A
```

Se utiliza inicialmente **Kt ≈ 1.21 N·m/A**. Los dígitos guardados permiten
reproducir el cálculo, no expresan esa precisión experimental. Para otro
ángulo se usa `τ = m·g·r·sin(θ)`, donde θ es el ángulo entre brazo y gravedad.
Debe sumarse el torque del propio brazo y accesorios, o compensarse al calibrar.

Los datos y sus fuentes están en [`datos/kt_reportado.csv`](datos/kt_reportado.csv),
y el resultado reproducible en [`datos/kt_preliminar.json`](datos/kt_preliminar.json).

### Limitación decisiva del punto medido

Con el sensor de 20 A y el ADC de 10 bits, **0.05 A equivale aproximadamente
a 1.024 cuentas ADC**, una señal muy pequeña respecto al ruido y el offset.
Además, un reductor puede sostener carga con fricción aun con PWM cero. Si
ocurre eso, esa prueba no identifica el torque electromagnético del motor.
Antes de considerar validado Kt, comprobar que existe corriente real al
sostener la carga, contrastar con amperímetro, pesar todos los elementos y
repetir al menos tres cargas. El promediado reduce ruido, pero no convierte
por sí solo esta lectura en una medición precisa.

Kt se refiere aquí al **eje de salida del motorreductor**, incluyendo la
aproximación del conjunto. No mezclar torque de salida con Kt intrínseco del
rotor: intervienen relación de transmisión, eficiencia y fricción. No se usó
la antigua ficha SKU114090046 para inventar un torque/corriente de bloqueo,
porque no coincide inequívocamente con el motor con encoder del equipo.

Para repetir el cálculo:

```powershell
python software/calibrar_kt.py datos/kt_reportado.csv --salida datos/kt_preliminar.json
```

Para mediciones nuevas, completar `datos/plantilla_calibracion.csv` y ejecutar
el mismo comando con ese archivo. Con varios puntos, ajusta τ = Kt·I por el
origen y reporta residuo. Un solo punto tiene residuo cero por construcción,
lo que **no** demuestra exactitud.

## 5. Lazo PI de corriente

```text
Torque objetivo ≥ 0 ── ÷ Kt ── límite A ── rampa A/s ── (+)error ── PI ── PWM ── L298N/motor
                                                           ↑ −                 │
                                                           └── I filtrada ← ACS712

Torque estimado = Kt · I filtrada
```

El usuario selecciona esfuerzo como fracción del límite; equivale a una
consigna de torque τ* = porcentaje/100 · Kt · Imax. El panel envía `AMP`
con I* y el firmware calcula τ*; el comando `SET,torque_Nm` sigue disponible
por serie para una referencia numérica directa. El sentido se configura
con **Sentido A / Sentido contrario** (1/−1), únicamente detenido.
No se presenta un torque firmado
independiente de la dirección de corriente. La consigna es `I* = τ*/Kt`.
El PI compara I* con la magnitud de corriente media y actualiza PWM:

```text
e = I* − I
integral += Ki · e · dt
PWM = saturar(Kp · e + integral)
```

Se integra solo cuando la salida no empeora la saturación, incluyendo el
límite de subida de PWM. Hay rampa de corriente de 0.5 A/s inicial y rampa
de salida de 100 PWM/s. El tiempo de control se mide con `millis()`; periodo
nominal 10 ms, con variación por tareas serie/LCD. Kp=70 PWM/A y
Ki=180 PWM/(A·s) son valores iniciales de prueba, **no sintonía validada**.

Límite de corriente inicial: 0.50 A, ajustable de 0.05 a 1 A. PWM disponible:
255/255. La prueba continúa hasta paro manual o un fallo, sin temporizador.
Fallo por corriente filtrada > límite +0.25 A o promedio instantáneo >1.5 A,
ADC en rieles, control sin muestras, velocidad >60 RPM o pérdida del enlace PC.
Estos límites son software y no sustituyen fusible ni límites térmicos reales.
La ficha del [L298](https://www.st.com/resource/en/datasheet/l298.pdf) no garantiza
que un módulo y motor concretos soporten una corriente continua sin calentarse.

**No se dispara “Sin pulsos” al sostener el eje**: una prueba de torque puede
tener velocidad cero. Se mantienen los límites de corriente y velocidad,
los paros físicos y el watchdog PC.
El control de corriente tampoco sostiene una posición angular por sí mismo.

### Probar cargas mayores

Poner la barra al **100%** prepara una consigna de Imax, equivalente a Kt·Imax.
Después se pulsa INICIAR o Aplicar. Si se cambia Imax en Ajustes, detener e
iniciar para enviar la configuración nueva. La barra no calcula ni certifica
el peso máximo físico. El PI usa únicamente el PWM necesario y
puede llegar a 255 cuando la corriente medida no alcanza la consigna.

El tope ajustable de 1 A es un límite de software provisional, no la corriente
nominal demostrada del motor ni permiso de sostenerla indefinidamente. Falta
medir corriente admisible, calentamiento y torque de este montaje; el L298N,
la fuente y el reductor también pueden limitarlo. Supervisar la temperatura
en pruebas largas y detener ante calentamiento excesivo. No hay sensor térmico
ni protección térmica implementada por el Arduino. El máximo peso real se
determina con cargas progresivas, corriente contrastada y radio conocido.

## 6. Cargar y probar

1. Instalar **hd44780 de Bill Perry** en Arduino IDE, seleccionar Uno y abrir
   [`firmware/torque_corriente/torque_corriente.ino`](firmware/torque_corriente/torque_corriente.ino).
   Mantener `control_pi.h` en la misma carpeta. Cerrar programas que usen el COM y cargar.
2. Dejar quieto el eje durante la calibración inicial. No arranca automáticamente.
3. Ejecutar **instalar_y_abrir.bat**; requiere Python 3 con Tcl/Tk y lanzador py.
   Instala pyserial y matplotlib en `.venv` (internet la primera vez).
4. Conectar el puerto del Uno y esperar `calibrado 1`, `fallo 0`.
5. Elegir esfuerzo y sentido. Los ajustes iniciales son 10% de un límite
   de 0.50 A: 0.05 A de referencia, equivalentes a unos 0.0606 N·m con el Kt
   preliminar. Kt, límite A, PI y ganancia están en Ajustes y calibración.
6. Sujetar firmemente el motor y usar carga/polea o brazo con apoyo de seguridad;
   no hace falta frenar el eje con los dedos. Evitar que el teléfono pueda caer.
7. Pulsar INICIAR. El panel espera cada confirmación antes de enviar RUN.
   **Aplicar esfuerzo mientras gira** cambia solo la consigna; para aplicar otro Kt,
   ganancias, sentido o límites, detener e iniciar una prueba nueva.
8. PARAR/Escape/D7/D10 cortan salida. Si aparece fallo, corregir la causa,
   borrar fallo y volver a calibrar si se invalidó el cero. No subir límites
   para esconder un fallo de corriente o de alimentación.

El panel cancela la cola al parar; SET no reinicia el motor. En pruebas PC
envía PING y el firmware para tras 1 s sin PING. La aplicación rechaza tramas
seriales corruptas y no expande la interfaz con texto arbitrario.

## 7. Teleplot, CSV y gráficas

Instalar [Teleplot para VS Code](https://marketplace.visualstudio.com/items?itemName=alexnesnes.teleplot).

**Con el panel:** el panel es el único propietario del COM y reenvía cada
medición por UDP a `127.0.0.1:47269`. Abrir una sesión Teleplot y recibir UDP
en ese puerto. Graficar `corriente_A`, `corriente_objetivo_A`,
`torque_objetivo_Nm` y `torque_estimado_Nm`. No abrir simultáneamente el mismo
COM en Teleplot y en el panel.

**Teleplot directo por serie:** cerrar el panel y leer COM a 115200. El
firmware emite líneas como:

```text
>corriente_A:0.05000
>torque_objetivo_Nm:0.06063
>torque_estimado_Nm:0.06063
```

El bloque anterior ilustra el formato, **no es evidencia de una prueba**.
Para operar sin panel, D4 cambia a POT; D7 inicia sin temporizador y el pot
varía la magnitud de torque de 0 a Kt·límiteA. D7/D10 paran. Bajar primero el
pot al mínimo. Ver [protocolo](docs/PROTOCOLO.md) para comandos manuales.

Después de una prueba real, **Guardar datos y gráficas** guarda las muestras
y dos figuras en una subcarpeta con el nombre del CSV. También se puede usar:

```powershell
python software/graficar.py evidencias/medicion_torque.csv --destino evidencias
```

El panel conserva las últimas 36 000 muestras (aproximadamente una hora a
10 Hz). Para registros más largos, exportar por tramos. La gráfica en vivo
siempre muestra los últimos 20 segundos; ese rango no detiene el ensayo.

La curva de torque es estimada por la corriente; por sí sola no comprueba
un Kt correcto. Contrastarla con la carga mecánica conocida. El cálculo del
error incluye transitorios y se guarda en `resumen_medicion.json`.

## 8. Entrega y rúbrica

| Rubro | Preparado | Pendiente en banco |
|---|---|---|
| Calibración + Kt (30) | Offset/promedio, ganancia nominal y ajustable, cálculo con datos y fuentes | Validar ganancia, pesar montaje, confirmar corriente y repetir cargas |
| PI de torque (40) | Firmware compilado, PI de corriente, límites, pruebas simuladas | Afinar PI y demostrar mantenimiento de corriente/torque con carga |
| Gráficas + video (20) | Teleplot, CSV, exportación PNG y guion | Ejecutar pruebas, agregar capturas reales y enlace del video |
| README (10) | Conexiones, unidades, cálculo, control y procedimiento | Nombres del equipo y resultados finales |

Ver [`evidencias/README.md`](evidencias/README.md) y
[`docs/GUIA_PRUEBAS.md`](docs/GUIA_PRUEBAS.md). Cada integrante debe pulsar
**Entregar** en la plataforma del curso. No se afirma que la entrega física
esté terminada ni que obtendrá una puntuación determinada.

## 9. Verificación y fuentes

`tests/` contiene pruebas de cálculo/protocolo/panel y del PI C++.
El registro de compilación y comprobaciones está en `VERIFICACION.md`.
No se cargó firmware ni se movió el motor del usuario desde esta sesión.

- [Allegro ACS712](https://www.allegromicro.com/-/media/files/datasheets/acs712-datasheet.pdf): sensibilidad, alimentación y salida ratiométrica.
- [ST L298](https://www.st.com/resource/en/datasheet/l298.pdf): puente H y límites del componente.
- [Apple iPhone 17 Pro](https://support.apple.com/en-us/125090): masa nominal 206 g.
- [Maxon: constantes y modelos de motor](https://support.maxongroup.com/hc/en-us/articles/360013761160-Motor-data-and-simulation): relación corriente–torque y límites de una simulación.
- [Teleplot](https://marketplace.visualstudio.com/items?itemName=alexnesnes.teleplot): serie `>nombre:valor` y recepción UDP.
