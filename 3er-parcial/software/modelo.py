"""Unidades SI, calibración y protocolo; sin conexión automática al motor."""
from dataclasses import dataclass
import csv
import math

G = 9.81
KT_PRELIMINAR = .206 * G * .03 / .05

def torque_carga(masa_g, radio_cm, angulo_grados=90):
    values = (masa_g, radio_cm, angulo_grados)
    if not all(math.isfinite(v) for v in values) or masa_g <= 0 or radio_cm <= 0 or not 0 < angulo_grados <= 90:
        raise ValueError('Masa y radio positivos; ángulo entre brazo y gravedad en (0, 90].')
    return masa_g / 1000 * G * radio_cm / 100 * math.sin(math.radians(angulo_grados))

def calcular_kt(masa_g, radio_cm, corriente_a, angulo_grados=90):
    if not math.isfinite(corriente_a) or corriente_a <= 0:
        raise ValueError('Se requiere corriente medida con carga, mayor que cero.')
    return torque_carga(masa_g, radio_cm, angulo_grados) / corriente_a

def calibrar_ganancia(corriente_patron_a, adc_carga, adc_cero):
    if not all(math.isfinite(v) for v in (corriente_patron_a, adc_carga, adc_cero)):
        raise ValueError('Datos no finitos.')
    diferencia = abs(adc_carga-adc_cero)
    if corriente_patron_a <= 0 or diferencia < 2:
        raise ValueError('Usa una corriente patrón positiva y al menos 2 cuentas ADC de diferencia; preferible >10.')
    return corriente_patron_a / diferencia

@dataclass(frozen=True)
class Medicion:
    ms: int
    corriente_objetivo_A: float
    corriente_A: float
    torque_objetivo_Nm: float
    torque_estimado_Nm: float
    rpm: float
    pwm: int
    estado: int
    offset_adc: float
    adc: float
    ruido_adc: float
    fallo: int
    calibrado: int

    @classmethod
    def parse(cls, line):
        p=line.split(',')
        if len(p)!=14 or p[0]!='DATA': raise ValueError('Trama DATA inválida.')
        v=[float(x) for x in p[1:]]
        if not all(math.isfinite(x) for x in v): raise ValueError('Dato no finito.')
        for i in (0,6,7,11,12):
            if v[i]!=int(v[i]): raise ValueError('Campo entero inválido.')
        if not (0<=v[0]<=4294967295 and 0<=v[6]<=255 and v[7] in (0,1,2)
                and v[11] in range(8) and v[12] in (0,1) and 0<=v[8]<=1023
                and 0<=v[9]<=1023 and v[10]>=0): raise ValueError('Trama fuera de rango.')
        if any(v[i]<0 for i in (1,2,3,4)): raise ValueError('Magnitud negativa.')
        return cls(int(v[0]),*v[1:6],int(v[6]),int(v[7]),*v[8:11],int(v[11]),int(v[12]))

    def teleplot(self):
        names=('corriente_objetivo_A','corriente_A','torque_objetivo_Nm','torque_estimado_Nm','rpm','pwm')
        return '\n'.join(f'{name}:{getattr(self,name)}' for name in names).encode('ascii')

class Lineas:
    """Delimita ASCII con memoria acotada; no convierte basura a texto visible."""
    def __init__(self): self.buffer=bytearray();self.discard=False
    def feed(self, data):
        lines=[]
        for c in data:
            if c==13: continue
            if c==10:
                if self.discard: lines.append(None)
                elif self.buffer: lines.append(self.buffer.decode('ascii'))
                self.buffer.clear();self.discard=False
            elif c<32 or c>126 or len(self.buffer)>=200:
                if not self.discard: lines.append(None)
                self.discard=True;self.buffer.clear()
            elif not self.discard:self.buffer.append(c)
        return lines

CSV_FIELDS=['pc_s',*Medicion.__dataclass_fields__]
def guardar_csv(path, rows):
    if not rows: raise ValueError('No hay mediciones reales recibidas.')
    with open(path,'w',newline='',encoding='utf-8') as f:
        writer=csv.writer(f);writer.writerow(CSV_FIELDS)
        initial=rows[0][0]
        for stamp, m in rows:
            writer.writerow([stamp-initial,*[getattr(m,k) for k in Medicion.__dataclass_fields__]])
