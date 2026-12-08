# Verificación de software — 2026-12-08

## Resultado

- Compilación y enlazado correctos para **ATmega328P / Arduino Uno, 16 MHz**.
- AVR GCC 7.3.0, núcleo Arduino AVR 1.8.8, Wire y biblioteca hd44780.
- Programa: **22 668 bytes**; RAM estática: **945 bytes de 2 048**.
  La cifra de RAM no incluye la pila en ejecución. No se cargó al Uno.
- **21 pruebas Python aprobadas**: unidades físicas, cálculo de Kt, ganancia,
  CSV, validación de tramas, fragmentación, recuperación de ruido, cancelación
  de comandos tras paro/error, envío de configuración confirmado antes de RUN,
  PWM 255 válido, rechazo del firmware anterior, barra sin envío automático,
  porcentaje limitado a 0..100%, aplicación con el límite efectivamente enviado,
  aplicación de 0% sin reiniciar y mensajes de fallo comprensibles.
- Prueba C++ del PI aprobada: seguimiento de una planta sintética, rampa de
  salida, saturación, reinicio y entradas no finitas.
- Prueba C++ del sketch con periféricos simulados aprobada: calibración,
  parser, inicio/paro manual, watchdog, paro físico, sobrecorriente, ADC en rieles,
  encoder y permiso para sostener torque sin recibir pulsos.
- Se simuló ejecución de 40 s tanto en PC (con PING) como en POT (sin PING),
  superando el antiguo límite de 15 s sin parar. Se verificó que el PWM puede
  superar 160 y que STOP/D10 lo llevan a cero. No es una prueba física de carga.
- Panel Tk construido y revisado visualmente con las dos pestañas Control /
  Ajustes y calibración, barra porcentual, siete ajustes técnicos y gráfica,
  sin abrir ningún puerto del usuario. Se comprobaron bloqueo de configuración
  durante marcha y disponibilidad del paro en ambas pestañas.
- Esta actualización solo cambia el panel y documentación. El firmware es
  idéntico al de la revisión manual PWM255; no requiere recargar el Uno si
  ya identifica `HELLO,TORQUE,2`.
- Exportación CSV → dos PNG + resumen JSON comprobada con datos sintéticos
  de prueba, **fuera del paquete de evidencias**.

## Reproducir pruebas

Desde `3er-parcial`, con Python y las dependencias instaladas:

```text
python -m unittest discover -s tests -v
```

Con un compilador C++17 disponible en PATH:

```text
g++ -std=c++17 tests/test_pi.cpp -o test_pi
g++ -std=c++17 -Itests/native tests/native/test.cpp -o test_firmware
```

Ejecutar ambos binarios (`./test_pi`, `./test_firmware`; en Windows,
`.\test_pi.exe` y `.\test_firmware.exe`). Los encabezados de `tests/native`
simulan Arduino, LCD y reloj; **no se usan al compilar para el Uno**.
Después se pueden borrar esos binarios locales, sin incluirlos en el repo.

Para verificar el binario AVR, abrir el sketch en Arduino IDE, instalar
hd44780 de Bill Perry, seleccionar Uno y pulsar Verificar. La compilación
registrada aquí usó directamente AVR GCC y las mismas bibliotecas, sin
conectar ni mover el motor.

## Lo que estas pruebas no demuestran

No verifican alimentación, cableado, par disponible, corriente real, fricción
del reductor ni estabilidad del PI en el montaje físico. El modelo sintético
no identifica este motor. La prueba nativa tampoco reproduce el ruido ADC,
las interrupciones, el coste de transmisión serie ni los bloqueos de I2C.

La validación física sigue el procedimiento de `docs/GUIA_PRUEBAS.md`.
El Kt inicial y las ganancias PI son provisionales; las capturas y el video
deben registrarse después con el banco funcionando.
