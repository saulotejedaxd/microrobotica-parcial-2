# Protocolo del banco de torque

115200 baudios, ASCII, un comando por línea terminada en LF. El panel y el
firmware de posición del segundo parcial usan otra identificación: no mezclarlos.

El panel simplificado conserva este protocolo y el firmware versión 2. Envía
`AMP,porcentaje/100*Imax` al iniciar/aplicar; el torque objetivo de la telemetría
es Kt por esa corriente. `SET` permanece disponible para una consigna en N·m
desde una terminal. Cambiar solo la barra no transmite comandos.

| Comando | Acción |
|---|---|
| `HELLO?` | Responde `HELLO,TORQUE,2` |
| `STOP` | Corta PWM, invalida consigna para un nuevo arranque |
| `ZERO` | Calibra offset con motor detenido; responde ZERO_STARTED y después ZERO o FAULT |
| `CLEAR` | Detiene y borra fallo; no restaura una calibración inválida |
| `MODE,PC` / `MODE,LOCAL` | Detiene y selecciona PC/potenciómetro |
| `CFG,Kt,Imax,Kp,Ki,rampaA` | Configura detenido; RAM, no EEPROM |
| `GAIN,A_por_cuenta` | Ganancia del sensor, detenido; invalida consigna |
| `DIR,1` / `DIR,-1` | Sentido de giro, detenido y RPM baja |
| `SET,torque_Nm` | Magnitud objetivo ≥0; valida ≤Kt·Imax; no arranca |
| `AMP,corriente_A` | Consigna directa de corriente para calibrar Kt; no arranca |
| `RUN` | Arranque sin temporizador; SET/AMP fresco y sensor calibrado |
| `PING` | Renovar watchdog PC cada 250 ms, máximo 1 s sin renovación |

Por ejemplo, con una terminal que permita enviar PING periódicamente:

```text
STOP
MODE,PC
CFG,1.212516,0.5,70,180,0.5
GAIN,0.048828125
DIR,1
SET,0.060626
RUN
```

Sin PING periódico, la prueba PC se detiene al segundo. Para Teleplot serie
directo se puede operar en POT con D4/D7; ese modo continúa hasta paro o fallo.
El formato antiguo `RUN,segundos` se rechaza. Cargar firmware y panel nuevos
juntos: el panel rechaza la identificación TORQUE versión 1 para evitar usar
accidentalmente la versión temporizada. `RUN` durante una prueba activa se
rechaza; para cambiar la consigna en vivo se usa `SET`.

La trama CSV interna es:

```text
DATA,ms,Iobjetivo,Iestimada,Tobjetivo,Testimado,rpm,pwm,estado,offsetADC,ADCpromedio,ruidoADC,fallo,calibrado
```

Estado: 0 detenido, 1 activo, 2 calibrando. Las mediciones durante calibración
no se deben usar como torque. Se emiten también las seis variables Teleplot
por serie. Sentido se configura aparte; corriente/torque son magnitudes.

Fallos:

| Código | Significado |
|---|---|
| 1 | ADC persistente cerca de 0/1023; revisar sensor/alimentación |
| 2 | Cero inválido: movimiento, offset fuera de rango o ruido alto |
| 3 | Corriente por encima del límite de software |
| 4 | Pausa del control o corriente sin actualizar |
| 5 | Pérdida de PING durante prueba PC |
| 6 | Más de 60 RPM; prueba de torque sin restricción suficiente |
| 7 | Comando serial corrupto o demasiado largo durante prueba PC |

Los errores PARAM/MODE/etc. rechazan comandos. La aplicación aborta su cola
de arranque ante error y solicita STOP. El firmware no arranca al recibir SET.
