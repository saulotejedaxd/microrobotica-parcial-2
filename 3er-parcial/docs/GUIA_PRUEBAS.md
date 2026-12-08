# Secuencia de pruebas y registro

## A. Cero y ganancia

1. Con motor deshabilitado, abrir el panel, calibrar cero sin mover el eje.
2. Anotar offset ADC, ruido ADC y corriente. Verificar con amperímetro que
   la lectura no es consumo de la fuente/driver, sino del cable del motor.
3. Hacer una prueba corta con carga controlada; comparar ACS y amperímetro
   en al menos tres corrientes dentro del rango permitido del montaje.
4. Ajustar A/cuenta con el método del README. Registrar ambos instrumentos,
   duración, temperatura aproximada/estado frío-caliente y tensión de fuente.

## B. Kt efectivo

1. Pesar la carga completa. Los 206 g del iPhone no incluyen funda ni soporte.
2. Medir radio perpendicular y aporte del propio brazo. Poner el brazo
   horizontal para usar directamente m·g·r.
3. Corroborar que sostiene mediante corriente real y no solo fricción/PWM cero.
4. Mantener brevemente cada carga, registrar corriente estable y repetir.
   Completar `datos/plantilla_calibracion.csv` en una copia con nombre propio.
5. Calcular Kt con `calibrar_kt.py`; conservar las medidas crudas y no solo el resultado.

## C. PI de corriente/torque

1. Usar una carga y soporte que no puedan causar caída del teléfono o golpear
   el montaje al cortar PWM. Comenzar con pruebas cortas y referencias pequeñas.
2. Si no alcanza corriente y PWM se satura, revisar tensión disponible,
   fricción/carga y cableado; no asumir que todo se corrige aumentando ganancias.
3. Si oscila, reducir Kp/Ki; ajustar con mediciones y observar el PWM. Si la
   lectura es ruido comparable a la referencia, primero mejorar la medición.
4. Comparar dos o tres referencias y cambiar la carga durante un ensayo.
   El torque no controla posición: el eje puede cambiar de velocidad.
5. Exportar CSV y figuras. Indicar referencia, Kt, ganancia A/cuenta, Kp, Ki,
   límite de corriente, fuente y carga usados en cada prueba.
6. Probar PARAR y desconexión del panel con una carga que quede apoyada al
   cortar potencia. Registrar si el watchdog detuvo la salida.

## Guion del video (después de validar)

- Mostrar montaje y conexiones, placa Uno y ACS712 20 A.
- Mostrar calibración de cero y tabla de Kt con masa/radio/corriente.
- Mostrar referencia de torque, corriente y torque estimado en Teleplot/panel.
- Variar la carga de manera controlada y explicar la respuesta del PI.
- Mostrar paro y explicar que el torque es estimado; mencionar incertidumbre
  de la calibración y que 0.05 A está cerca de la resolución nominal.
- Guardar el enlace accesible y anotarlo en `evidencias/README.md`.

La captura debe incluir objetivo y estimado con unidades y eje temporal.
No usar gráficos de una simulación como si fueran mediciones del equipo.
