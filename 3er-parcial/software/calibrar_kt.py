"""Calcula Kt efectivo con datos documentados; nunca fabrica mediciones."""
from pathlib import Path
import csv,json,argparse,math
from modelo import torque_carga

def ajustar(rows):
    points=[]
    for row in rows:
        current=float(row['corriente_A'])
        if not math.isfinite(current) or current<=0:raise ValueError('Corriente con carga debe ser positiva.')
        torque=torque_carga(float(row['masa_g']),float(row['radio_cm']),float(row.get('angulo_grados',90)))
        points.append((current,torque))
    if not points:raise ValueError('Faltan mediciones.')
    kt=sum(i*t for i,t in points)/sum(i*i for i,t in points)
    residual=[t-kt*i for i,t in points]
    return {'kt_Nm_por_A':kt,'puntos':len(points),'ajuste':'tau = Kt * I, minimos cuadrados por el origen',
            'rmse_Nm':math.sqrt(sum(e*e for e in residual)/len(residual)),
            'estado':'PRELIMINAR; requiere validacion independiente',
            'corriente_cerca_resolucion_nominal':any(i<2*0.048828125 for i,_ in points),
            'nota':'Kt efectivo del eje de salida. Una lectura de cero PWM sostenida por friccion no calibra torque electromagnetico.'}

if __name__=='__main__':
    ap=argparse.ArgumentParser();ap.add_argument('csv');ap.add_argument('--salida',default='kt_calculado.json');args=ap.parse_args()
    with open(args.csv,encoding='utf-8-sig',newline='') as f:rows=list(csv.DictReader(f))
    result=ajustar(rows);result['datos']=rows
    Path(args.salida).write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(result,ensure_ascii=False,indent=2))
