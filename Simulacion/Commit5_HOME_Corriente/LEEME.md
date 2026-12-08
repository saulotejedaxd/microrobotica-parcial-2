# Commit5: HOME físico y corriente en LCD

Basado en el Commit4 entregado por el usuario. No modifica las carpetas originales.

## Cargar y usar

1. Desconecta el panel del puerto USB. Abre `arduino/motor_perfiles/motor_perfiles.ino` en Arduino IDE y carga en Arduino Uno. Usa la biblioteca **hd44780**, igual que Commit4; EEPROM viene con Arduino AVR.
2. Al encender, deja quieto el eje durante aproximadamente un segundo: se mide el offset del ACS712 con el motor deshabilitado.
3. Pulsa **D10 (HOME)**. Busca la pestaña, sale de ella, se acerca lentamente y vuelve a la cuenta del borde detectado. Termina detenido; entonces D7 permite usar el potenciómetro.
4. Para usar los perfiles, abre el nuevo `panel_motor.py` con el Python/entorno que ya usabas. `instalar_y_abrir.bat` crea un entorno si hay Python 3 instalado. El firmware también mantiene la telemetría compatible con el panel anterior.
5. En el nuevo panel selecciona el rango real en **ACS712 · elegir según chip** y pulsa **Guardar rango**. Esta acción detiene el motor y guarda la selección en EEPROM.

## Falta identificar el rango del ACS712

La foto proporcionada solo muestra ACS712 en la placa por detrás. Ese texto NO distingue las tres variantes:

| Texto del chip | Selección | Sensibilidad nominal a 5 V |
|---|---|---|
| 05B | 5 A | 0.185 V/A |
| 20A | 20 A | 0.100 V/A |
| 30A | 30 A | 0.066 V/A |

No elijas al azar. Hasta identificarlo, el LCD indica **I:---A**; HOME y el control sí funcionan.
Como alternativa al panel, en Monitor Serie a 115200 con nueva línea, estando detenido, manda `ACS,5`, `ACS,20` o `ACS,30`. Debe responder `OK,ACS`. Cierra Monitor Serie antes de conectar el panel.
También se puede fijar `ACS_RANGO_INICIAL` en el sketch (0, 5, 20 o 30). Un valor distinto de 0 tiene prioridad al arrancar sobre EEPROM.

Fuente: https://www.allegromicro.com/-/media/files/datasheets/acs712-datasheet.pdf

## Conexiones nuevas

| Módulo | Terminal | Destino |
|---|---|---|
| Infrarrojo | VCC | 5V Arduino |
| Infrarrojo | GND | GND común |
| Infrarrojo | OUT | D6 |
| ACS712 | VCC | 5V Arduino |
| ACS712 | GND | GND común |
| ACS712 | OUT | A1 |
| ACS712 | Tornillo verde 1 | OUT1 L298N |
| ACS712 | Tornillo verde 2 | Cable del motor antes conectado a OUT1 |

El otro cable de motor sigue en OUT2. Los tornillos verdes NO se conectan entre positivo y GND. El sensor infrarrojo debe detectar una sola pestaña en la pieza que gira, únicamente cerca del cero.

## Controles y LCD

- **D4** cambia posición/velocidad y detiene.
- **D7 corto** arranca/detiene; con fallo, lo limpia sin arrancar.
- **D10** inicia HOME físico, incluso recién encendido y sin cero anterior. D7 puede detenerlo.
- **D7 largo** ya no puede redefinir un cero arbitrario: indica que se use D10. El comando antiguo ZERO también se rechaza para conservar el cero físico. El panel nuevo elimina ese botón.
- El potenciómetro conserva 0..360 grados en posición y velocidad bidireccional. Se conservan 880 cuentas/vuelta, PI y PWM_APOYO=45 del archivo recibido.
- El motor no gira solo al encender. Tras un reinicio o una búsqueda cancelada se requiere HOME para el modo posición. Los perfiles de velocidad y el modo velocidad no necesitan referencia angular.
- LCD: primera línea modo/estado/referencia; durante HOME muestra la fase y `*` si detecta la pestaña. Segunda línea `P:` grados o `V:` RPM e `I:` amperes. Antes de HOME, P muestra `---`. Los avisos temporales tienen prioridad durante 1.8 segundos.
- `I:ERR` significa offset de corriente fuera del rango esperado o movimiento durante la calibración. Revisa alimentación/cableado y reinicia con el eje quieto. La comprobación no detecta todos los posibles fallos de un sensor desconectado.

## Límites y precisión

HOME busca inicialmente en sentido negativo (`SENTIDO_BUSQUEDA_HOME=-1`), a 12 RPM, y aproxima a 4 RPM. La búsqueda admite hasta 1.25 vueltas, la salida hasta 90 grados y el ciclo total hasta 30 segundos. Si hay topes mecánicos, verifica antes el sentido y el recorrido libre; no es un sistema para encontrar el cero chocando con un tope. Sin pulsos del encoder, se mantiene el paro de protección de 1.5 segundos. Sensor siempre activo o nunca activo produce fallo de recorrido/tiempo. Un fallo se limpia con D7 corto y luego se repite D10.

El borde óptico fija el cero; el encoder mide después las posiciones. El filtro confirma el borde y conserva su primera cuenta. La llegada mantiene la tolerancia de 3 cuentas (~1.23°). La repetibilidad real depende de la pestaña, iluminación, sensibilidad, holgura y motor. Ajusta el tornillo del infrarrojo para detectar solo la pestaña.

La corriente es una estimación filtrada de la **magnitud de la corriente media en el cable del motor**, muestreada durante el PWM. No es RMS, corriente de la fuente ni potencia en watts. La sensibilidad se toma de la ficha; no está contrastada con un amperímetro. El ADC de 10 bits y el ruido del ACS712 limitan especialmente las corrientes pequeñas. Se promedian muestras a intervalos variables; todavía debe validarse con el hardware real. No se añadió corte por sobrecorriente porque faltan el rango confirmado y un umbral medido adecuado para este motor.

## Verificación

Compilación/enlazado para ATmega328P (Uno), pruebas del firmware con entradas/salidas simuladas, conversión ADC en los tres rangos, controles del panel con puerto simulado y pruebas existentes de los nueve perfiles. No se cargó ni se probó físicamente en el motor desde esta sesión.
