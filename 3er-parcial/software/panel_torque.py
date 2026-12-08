"""Banco UNO de torque: un propietario del COM; reenvío UDP a Teleplot."""
import math, socket, time, tkinter as tk
from collections import deque
from pathlib import Path
from tkinter import ttk, messagebox, filedialog
from modelo import Medicion, Lineas, guardar_csv, calcular_kt, calibrar_ganancia, KT_PRELIMINAR
try:
    import serial
    from serial.tools import list_ports
except ImportError:
    serial=None;list_ports=None

def effort_current(percent,limit):
    if not all(math.isfinite(v) for v in (percent,limit)) or not 0<=percent<=100 or not .05<=limit<=1:
        raise ValueError('Esfuerzo entre 0 y 100%; límite de corriente entre 0.05 y 1 A.')
    return math.floor(percent/100*limit*1e6)/1e6

def fault_message(code):
    return {
        1:'Sensor sin lectura válida. Revisa VCC, GND y OUT a A1; después calibra el cero.',
        2:'No se pudo calibrar el cero. Deja el eje quieto y usa Calibrar cero en Ajustes.',
        3:'Detenido por exceso de corriente. Revisa carga y cableado antes de reintentar.',
        4:'Detenido: se interrumpió el control o la lectura del sensor. Revisa alimentación y conexiones.',
        5:'Detenido: se perdió la comunicación con la PC. Revisa USB y vuelve a conectar.',
        6:'Detenido: el encoder reportó más de 60 RPM. Revisa carga y sentido; si el eje estaba quieto, revisa el encoder.',
        7:'Detenido: llegaron datos dañados por USB. Revisa alimentación y conexión.',
    }.get(code,'Fallo no reconocido. Detén la prueba y revisa el registro en Ajustes.')

def device_message(line):
    if line.startswith('FAULT,'):
        try:return fault_message(int(line.split(',')[1]))
        except ValueError:return 'Mensaje de fallo inválido. Revisa el registro en Ajustes.'
    code=line.split(',')[-1]
    return {'PARAM':'El Arduino rechazó un ajuste. Revisa los rangos en Ajustes y vuelve a iniciar.',
            'STOP_FIRST':'Detén el motor antes de cambiar ese ajuste; espera a que el eje deje de girar.',
            'CALIBRATION':'El sensor necesita calibración. Abre Ajustes y calibra el cero con el eje quieto.',
            'MODE':'Ese cambio no está disponible en el modo actual. Detén y vuelve a iniciar desde PC.',
            'SET_FIRST':'Faltó enviar el esfuerzo. Pulsa INICIAR de nuevo.',
            'TARGET':'Elige un esfuerzo mayor que cero para iniciar.'}.get(code,'No se aceptó el comando. Revisa el registro en Ajustes.')

class Panel:
    def __init__(self, root):
        self.root=root;self.port=None;self.ready=False;self.last=None
        self.last_rx=0;self.last_ping=0;self.connected=0
        self.framer=Lineas();self.commands=deque();self.waiting=None;self.sent_at=0
        self.rows=deque(maxlen=36000);self.live=deque(maxlen=250)
        self.pc_running=False;self.applied_limit=None
        self.udp=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
        from interfaz import construir
        construir(self,root,KT_PRELIMINAR)
        root.bind('<Escape>',lambda e:self.stop());root.protocol('WM_DELETE_WINDOW',self.close)
        self.refresh();self.refresh_controls();root.after(20,self.tick)

    def preview(self,*args):
        percent=round(max(0,min(100,float(self.effort.get()))))
        self.effort.set(percent)
        self.effort_text.set(f'{percent:.0f}%')
        try:
            limit=self.applied_limit if self.pc_running else float(self.values['imax'].get().replace(',','.'))
            if not math.isfinite(limit) or not .05<=limit<=1:raise ValueError()
            self.request_text.set(f'Corriente solicitada: {percent*limit/100:.3f} A\nLímite configurado: {limit:.2f} A')
        except (ValueError,TypeError):self.request_text.set('Revisa el límite de corriente en Ajustes.')

    def refresh_controls(self):
        busy=bool(self.waiting or self.commands)
        running=bool(self.last and self.last.estado==1)
        usable=bool(self.ready and self.last and self.last.calibrado and not self.last.fallo and self.last.estado!=2)
        self.start_button.configure(state='normal' if usable and not busy and not running else 'disabled')
        self.apply_button.configure(state='normal' if usable and running and self.pc_running and not busy else 'disabled')
        self.clear_button.configure(state='normal' if self.ready and self.last and self.last.fallo and not busy else 'disabled')
        self.local_button.configure(state='normal' if usable and not busy else 'disabled')
        self.zero_button.configure(state='normal' if self.ready and not busy and not running and self.last and self.last.estado!=2 else 'disabled')
        self.kt_button.configure(state='disabled' if busy or running else 'normal')
        for widget in self.config_widgets+self.direction_widgets:widget.configure(state='disabled' if busy or running else 'normal')

    def local_mode(self):
        self.pc_running=False;self.applied_limit=None
        self.sequence([('STOP','OK,STOP'),('MODE,LOCAL','OK,MODE')])
        self.status.set('Potenciómetro físico: D7 inicia/para. Para volver a PC, pulsa INICIAR.')

    def log(self,message):
        text=' '.join(str(message).split())[:180]
        self.logbox.configure(state='normal');self.logbox.insert('end',time.strftime('%H:%M:%S ')+text+'\n')
        if int(self.logbox.index('end-1c').split('.')[0])>100:self.logbox.delete('1.0','20.0')
        self.logbox.see('end');self.logbox.configure(state='disabled')
    def refresh(self):
        ports=[p.device for p in list_ports.comports()] if list_ports else []
        self.port_box['values']=ports
        if ports and self.port_name.get() not in ports:self.port_name.set(ports[0])
    def connect(self):
        if self.port:return
        if serial is None:messagebox.showerror('Dependencia','Ejecuta instalar_y_abrir.bat');return
        try:self.port=serial.Serial(self.port_name.get(),115200,timeout=0,write_timeout=.2)
        except Exception as e:self.status.set(('No se pudo abrir el puerto: '+str(e))[:160]);return
        self.framer=Lineas();self.ready=False;self.last=None;self.connected=self.last_rx=time.monotonic();self.last_ping=0
        self.rows.clear();self.live.clear();self.status.set('Esperando firmware TORQUE; al reiniciar calibra el cero sin mover el eje.')
    def send(self,cmd):
        if not self.port:return False
        try:self.port.write((cmd+'\n').encode('ascii'));return True
        except Exception:self.disconnect();self.status.set('Error de escritura; desconectado.');return False
    def disconnect(self):
        self.commands.clear();self.waiting=None;self.pc_running=False;self.applied_limit=None
        port=self.port;self.port=None;self.ready=False
        if port:
            try:port.write(b'\nSTOP\n');port.close()
            except Exception:
                try:port.close()
                except Exception:pass
        self.status.set('Desconectado. El watchdog detiene pruebas PC si se pierde el enlace.')
        self.run_state.set('Desconectado · valores mostrados de la última lectura')
    def stop(self):
        self.commands.clear();self.waiting=None;self.pc_running=False;self.send('STOP');self.status.set('Paro solicitado. Para volver a moverlo, pulsa INICIAR.')
    def sequence(self,commands):
        if not self.ready:self.status.set('Conecta primero el firmware del tercer parcial.');return
        if self.waiting:self.status.set('Espera confirmación o pulsa PARAR.');return
        self.commands=deque(commands);self.next_command()
    def next_command(self):
        if not self.commands:self.waiting=None;return
        cmd,expected=self.commands.popleft();self.waiting=expected;self.sent_at=time.monotonic()
        if not self.send(cmd):self.commands.clear();self.waiting=None
    def settings(self):
        limits={'kt':(0.000001,10,'Kt'), 'imax':(.05,1,'Límite de corriente [A]'),
                'kp':(0,255,'Kp'), 'ki':(0,1000,'Ki'), 'ramp':(.01,2,'Subida de corriente [A/s]'),
                'gain':(.001,1,'Ganancia ACS [A/cuenta]'), 'dir':(-1,1,'Sentido')}
        v={}
        for key,(lo,hi,label) in limits.items():
            try:value=float(self.values[key].get().replace(',','.'))
            except ValueError:raise ValueError(f'{label}: escribe un número válido en Ajustes.')
            if not math.isfinite(value) or not lo<=value<=hi or (key=='dir' and value not in (-1,1)):
                raise ValueError(f'{label}: debe estar entre {lo:g} y {hi:g}. Revisa Ajustes.')
            v[key]=value
        # La referencia usa el mismo límite redondeado que recibe Arduino.
        v['imax']=float(f"{v['imax']:.4f}")
        v['current']=effort_current(self.effort.get(),v['imax'])
        return v
    def start(self):
        if not self.ready or self.waiting:return
        try:v=self.settings()
        except ValueError as e:self.status.set(str(e));return
        if v['current']<=0:self.status.set('Sube la barra por encima de 0% antes de iniciar.');return
        if not self.last or not self.last.calibrado or self.last.fallo or self.last.estado!=0:
            self.status.set('Primero detén el motor y resuelve el aviso del sensor o fallo.');return
        self.pc_running=False;self.applied_limit=v['imax']
        self.sequence([('STOP','OK,STOP'),('MODE,PC','OK,MODE'),
            (f"CFG,{v['kt']:.6f},{v['imax']:.4f},{v['kp']:.3f},{v['ki']:.3f},{v['ramp']:.4f}",'OK,CFG'),
            (f"GAIN,{v['gain']:.9f}",'OK,GAIN'),
            (f"DIR,{int(v['dir'])}",'OK,DIR'),(f"AMP,{v['current']:.6f}",'OK,SET'),('RUN','OK,RUN')])
        self.status.set('Preparando el motor… espera la confirmación de arranque.')
    def apply_target(self):
        if not self.pc_running or not self.last or self.last.estado!=1 or self.waiting:
            self.status.set('Primero inicia una prueba desde esta pantalla.');return
        try:current=effort_current(self.effort.get(),self.applied_limit)
        except ValueError as e:self.status.set(str(e));return
        self.sequence([(f"AMP,{current:.6f}",'OK,SET')])

    def compute_kt(self):
        if self.waiting or (self.last and self.last.estado==1):return
        try:k=calcular_kt(float(self.mass.get()),float(self.radius.get()),float(self.holding.get()))
        except ValueError as e:self.status.set(str(e));return
        self.values['kt'].set(f'{k:.6f}')
        self.status.set(f'Kt calculado: {k:.6f} N·m/A. Se aplica al iniciar; valida masa, corriente y brazo horizontal.')
    def receive(self,line,now):
        if line is None:
            if self.ready:self.disconnect();self.status.set('Trama serial corrupta: paro y desconexión. Revisa alimentación/USB y vuelve a conectar.')
            return
        if line=='HELLO,TORQUE,1':
            self.disconnect();self.status.set('Firmware anterior: carga torque_corriente.ino nuevo (versión 2, sin temporizador).');return
        if line=='HELLO,TORQUE,2':
            self.commands.clear();self.waiting=None;self.pc_running=False;self.applied_limit=None;self.ready=True;self.last_rx=now;self.send('STOP')
            self.status.set('Arduino conectado. Espera a que termine de preparar el sensor.');return
        if not self.ready:return
        if line.startswith('>'):return # el CSV usa la trama DATA completa
        if line.startswith('DATA,'):
            try:m=Medicion.parse(line)
            except ValueError:self.receive(None,now);return
            previous=self.last
            self.last=m;self.last_rx=now;self.rows.append((now,m));self.live.append((now,m))
            self.metrics['current'].set(f'{m.corriente_A:.3f} A')
            self.metrics['torque'].set(f'{m.torque_estimado_Nm:.3f} N·m')
            self.metrics['rpm'].set(f'{abs(m.rpm):.1f} RPM')
            state='Preparando sensor' if m.estado==2 else 'En marcha' if m.estado==1 else 'Detenido'
            self.run_state.set(f'{state} · PWM {m.pwm}/255 · Torque solicitado {m.torque_objetivo_Nm:.3f} N·m')
            self.details.set(f'ADC {m.adc:.2f} · cero {m.offset_adc:.2f} · ruido {m.ruido_adc:.2f} cuentas\nCalibrado: {"sí" if m.calibrado else "no"} · fallo {m.fallo} · RPM firmadas {m.rpm:.1f}')
            try:self.udp.sendto(m.teleplot(),('127.0.0.1',47269))
            except OSError:pass  # Un visor UDP opcional no controla el motor.
            if m.fallo:
                self.commands.clear();self.waiting=None;self.pc_running=False
                if previous is None or previous.fallo!=m.fallo:self.status.set(fault_message(m.fallo))
            elif m.calibrado and (previous is None or not previous.calibrado):
                self.status.set('Sensor listo. Elige el esfuerzo y pulsa INICIAR.')
            if m.estado==0 and not self.waiting and not self.commands:self.pc_running=False
            return
        if line.startswith(('ERR,','FAULT,')):
            self.stop()
            self.status.set(device_message(line));self.log(line);return
        if line.startswith('OK,') and len(line)<40:
            self.log(line)
            if line==self.waiting:
                self.waiting=None
                if line=='OK,RUN':self.pc_running=True;self.status.set('Motor activo. Ajusta la barra y pulsa Aplicar; PARAR lo detiene.')
                elif line=='OK,CLEAR':self.status.set('Fallo borrado. Corrige su causa antes de volver a iniciar.')
                elif line=='OK,SET':self.status.set('Esfuerzo enviado al motor.')
                self.next_command()
            elif line=='OK,ZERO':self.status.set('Sensor listo. Elige el esfuerzo y pulsa INICIAR.')
            return
        self.receive(None,now)
    def tick(self):
        now=time.monotonic()
        if self.port:
            try:
                data=self.port.read(min(self.port.in_waiting,4096))
                for line in self.framer.feed(data):
                    self.receive(line,now)
                    if not self.port:break
            except Exception as e:self.disconnect();self.status.set(('Error de enlace: '+str(e))[:160])
            if self.port:
                if self.ready and now-self.last_rx>2:self.disconnect();self.status.set('Sin telemetría; detenido y desconectado.')
                elif not self.ready and now-self.connected>8:self.disconnect();self.status.set('No se encontró firmware TORQUE. Carga torque_corriente.ino.')
                elif now-self.last_ping>.25:self.last_ping=now;self.send('PING' if self.ready else 'HELLO?')
        if self.waiting and now-self.sent_at>2:self.stop();self.status.set('Sin confirmación de comando; prueba cancelada.')
        self.refresh_controls();self.draw(now);self.root.after(50,self.tick)
    def draw(self,now):
        c=self.canvas;c.delete('all');w=c.winfo_width();h=c.winfo_height()
        if w<120 or h<120:return
        c.create_text(12,12,anchor='nw',text='Torque [N·m] · solicitado azul / estimado verde · últimos 20 s')
        points=[(t-now,m) for t,m in self.live if t>=now-20 and m.calibrado]
        if not points:c.create_text(w/2,h/2,text='La gráfica aparecerá al conectar el Arduino.',fill='#64748b',font=('Segoe UI',12))
        maximum=max([.1]+[max(m.torque_objetivo_Nm,m.torque_estimado_Nm) for _,m in points])*1.1
        left,top,right,bottom=65,40,w-15,h-30
        for j in range(5):
            value=maximum*j/4;y=bottom-(bottom-top)*j/4
            c.create_line(left,y,right,y,fill='#ddd');c.create_text(left-5,y,text=f'{value:.3f}',anchor='e')
        for field,color in [('torque_objetivo_Nm','#2563eb'),('torque_estimado_Nm','#059669')]:
            coords=[]
            for t,m in points:coords.extend((left+(t+20)/20*(right-left),bottom-getattr(m,field)/maximum*(bottom-top)))
            if len(coords)>=4:c.create_line(*coords,fill=color,width=2)
        c.create_text(left,bottom+15,text='−20 s');c.create_text(right,bottom+15,text='0 s')
    def export(self):
        if not self.rows:messagebox.showinfo('Sin datos','Primero registra una prueba real.');return
        path=filedialog.asksaveasfilename(defaultextension='.csv',initialfile='medicion_torque.csv')
        if not path:return
        guardar_csv(path,list(self.rows))
        try:
            from graficar import graficar
            graficar(path,Path(path).with_suffix(''))
            self.status.set('CSV y gráficas PNG guardados a partir de tus mediciones.')
        except Exception as e:self.status.set(('CSV guardado; no se generaron PNG: '+str(e))[:170])
    def close(self):self.disconnect();self.udp.close();self.root.destroy()

if __name__=='__main__':
    root=tk.Tk();Panel(root);root.mainloop()
