"""Genera capturas reproducibles SOLO a partir de un CSV de mediciones."""
from pathlib import Path
import csv, json, math, argparse

def graficar(path, destino=None):
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    path=Path(path);destino=Path(destino) if destino else path.parent
    with path.open(encoding='utf-8-sig',newline='') as f: rows=list(csv.DictReader(f))
    columns=['pc_s','corriente_objetivo_A','corriente_A','torque_objetivo_Nm','torque_estimado_Nm','estado','calibrado']
    data={k:[float(r[k]) for r in rows] for k in columns}
    if len(rows)<2 or any(not math.isfinite(v) for series in data.values() for v in series):
        raise ValueError('Se requieren al menos dos muestras finitas.')
    if any(b<a for a,b in zip(data['pc_s'],data['pc_s'][1:])) or data['pc_s'][-1]<=data['pc_s'][0]:
        raise ValueError('Tiempos no válidos.')
    destino.mkdir(parents=True,exist_ok=True)
    outputs=[]
    for kind, ylabel in [('torque','Torque estimado en el eje de salida [N·m]'),('corriente','Corriente media [A]')]:
        ref=f'{kind}_objetivo_'+('Nm' if kind=='torque' else 'A')
        actual='torque_estimado_Nm' if kind=='torque' else 'corriente_A'
        fig,ax=plt.subplots(figsize=(10,4.8),constrained_layout=True)
        y=[v if data['calibrado'][i] else float('nan') for i,v in enumerate(data[actual])]
        ax.plot(data['pc_s'],data[ref],label='Objetivo',color='#2563eb',linewidth=1.8)
        ax.plot(data['pc_s'],y,label='Estimado por corriente' if kind=='torque' else 'Medido por ACS712',color='#059669',linewidth=1.4)
        ax.set(xlabel='Tiempo del registro [s]',ylabel=ylabel,title=f'Tercer parcial · {kind} · {path.name}')
        ax.grid(alpha=.25);ax.legend();target=destino/f'{kind}_objetivo_vs_estimado.png'
        fig.savefig(target,dpi=180);plt.close(fig);outputs.append(str(target))
    active=[i for i in range(len(rows)) if data['estado'][i]==1 and data['calibrado'][i]==1]
    errors=[data['torque_estimado_Nm'][i]-data['torque_objetivo_Nm'][i] for i in active]
    report={'archivo_origen':path.name,'muestras':len(rows),'muestras_activas':len(active),
            'rmse_torque_activo_Nm':math.sqrt(sum(e*e for e in errors)/len(errors)) if errors else None,
            'nota':'Incluye transitorios. El torque es inferido de corriente con el Kt configurado, no medido con torquímetro.'}
    (destino/'resumen_medicion.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
    return outputs

if __name__=='__main__':
    ap=argparse.ArgumentParser();ap.add_argument('csv');ap.add_argument('--destino');args=ap.parse_args()
    print('\n'.join(graficar(args.csv,args.destino)))
