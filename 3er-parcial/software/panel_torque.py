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

class Panel:
    def __init__(self, root):
        self.root=root;root.title('3er parcial · Control de torque por corriente · UNO')
        root.geometry('1150x800');root.minsize(900,650)
        self.port=None;self.ready=False;self.last=None;self.last_rx=0;self.last_ping=0;self.connected=0
        self.framer=Lineas();self.commands=deque();self.waiting=None;self.sent_at=0
        self.rows=deque(maxlen=36000);self.live=deque(maxlen=250)
        self.udp=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
        self.status=tk.StringVar(value='Desconectado. Kt preliminar: confirmar calibración con carga.')
        self.readout=tk.StringVar(value='I: — A     Torque: — N·m     PWM: —')
        self.details=tk.StringVar(value='Sensor ACS712 20 A · 0.0488 A/cuenta nominal · cero automático al encender')
        outer=ttk.Frame(root,padding=12);outer.pack(fill='both',expand=True)
        ttk.Label(outer,text='Torque por corriente',font=('Segoe UI',18,'bold')).pack(anchor='w')
        conn=ttk.Frame(outer);conn.pack(fill='x',pady=8)
        self.port_name=tk.StringVar();self.port_box=ttk.Combobox(conn,textvariable=self.port_name,width=12,state='readonly');self.port_box.pack(side='left')
        for text,fn in [('Buscar',self.refresh),('Conectar',self.connect),('Desconectar',self.disconnect)]:ttk.Button(conn,text=text,command=fn).pack(side='left',padx=3)
        tk.Button(conn,text='PARAR · Esc',command=self.stop,bg='#b91c1c',fg='white',font=('Segoe UI',12,'bold')).pack(side='right')
        ttk.Label(outer,textvariable=self.status,wraplength=1050,anchor='w').pack(fill='x')
        body=ttk.Frame(outer);body.pack(fill='both',expand=True,pady=8)
        left=ttk.Frame(body);left.pack(side='left',fill='y',padx=(0,15))
        self.values={}
        defaults=[('Torque objetivo [N·m]','torque','0.060626'),('Kt salida [N·m/A]','kt',f'{KT_PRELIMINAR:.6f}'),
                  ('Límite corriente [0.05–1 A]','imax','0.50'),('Kp [PWM/A]','kp','70'),('Ki [PWM/(A·s)]','ki','180'),
                  ('Rampa de corriente [A/s]','ramp','0.50'),('Ganancia ACS [A/cuenta]','gain','0.048828125'),
                  ('Sentido [1 / −1]','dir','1')]
        box=ttk.LabelFrame(left,text='Prueba PI de corriente',padding=8);box.pack(fill='x')
        for i,(label,key,value) in enumerate(defaults):
            self.values[key]=tk.StringVar(value=value);ttk.Label(box,text=label).grid(row=i,column=0,sticky='w',pady=2)
            ttk.Entry(box,textvariable=self.values[key],width=12).grid(row=i,column=1)
        ttk.Button(left,text='Usar torque del límite configurado',command=self.use_current_limit).pack(fill='x',pady=4)
        ttk.Button(left,text='INICIAR prueba de torque',command=self.start).pack(fill='x',pady=4)
        ttk.Button(left,text='Aplicar torque objetivo en vivo',command=self.apply_target).pack(fill='x')
        ttk.Button(left,text='Calibrar cero (motor detenido)',command=lambda:self.sequence([('STOP','OK,STOP'),('ZERO','OK,ZERO_STARTED')])).pack(fill='x',pady=4)
        ttk.Button(left,text='Borrar fallo (no arranca)',command=lambda:self.sequence([('CLEAR','OK,CLEAR')])).pack(fill='x')
        ttk.Button(left,text='Modo potenciómetro + D7',command=lambda:self.sequence([('STOP','OK,STOP'),('MODE,LOCAL','OK,MODE')])).pack(fill='x',pady=4)
        cal=ttk.LabelFrame(left,text='Kt experimental · carga sostenida',padding=8);cal.pack(fill='x',pady=5)
        self.mass=tk.StringVar(value='206');self.radius=tk.StringVar(value='3');self.holding=tk.StringVar(value='0.05')
        for i,(label,var) in enumerate([('Masa total [g]',self.mass),('Radio perpendicular [cm]',self.radius),('Corriente con carga [A]',self.holding)]):
            ttk.Label(cal,text=label).grid(row=i,column=0,sticky='w');ttk.Entry(cal,textvariable=var,width=10).grid(row=i,column=1)
        ttk.Button(cal,text='Calcular Kt (sin mover motor)',command=self.compute_kt).grid(row=3,column=0,columnspan=2,sticky='ew')
        ttk.Button(left,text='Exportar CSV + gráficas PNG',command=self.export).pack(fill='x',pady=5)
        ttk.Label(left,text='D7/D10 paran. D4 cambia PC/POT.\nSin temporizador: tú inicias y paras.\nTeleplot recibe UDP en localhost:47269.\nNo abras el mismo COM en dos programas.',wraplength=330).pack(anchor='w')
        right=ttk.Frame(body);right.pack(side='left',fill='both',expand=True)
        ttk.Label(right,textvariable=self.readout,font=('Segoe UI',12,'bold'),wraplength=700).pack(anchor='w')
        ttk.Label(right,textvariable=self.details,wraplength=700).pack(anchor='w',pady=5)
        self.canvas=tk.Canvas(right,bg='white',height=400);self.canvas.pack(fill='both',expand=True)
        self.logbox=tk.Text(right,height=7,state='disabled');self.logbox.pack(fill='x',pady=5)
        root.bind('<Escape>',lambda e:self.stop());root.protocol('WM_DELETE_WINDOW',self.close)
        self.refresh();root.after(20,self.tick)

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
        self.commands.clear();self.waiting=None
        port=self.port;self.port=None;self.ready=False
        if port:
            try:port.write(b'\nSTOP\n');port.close()
            except Exception:
                try:port.close()
                except Exception:pass
        self.status.set('Desconectado. El watchdog detiene pruebas PC si se pierde el enlace.')
    def stop(self):
        self.commands.clear();self.waiting=None;self.send('STOP');self.status.set('Paro solicitado; no se reanuda automáticamente.')
    def sequence(self,commands):
        if not self.ready:self.status.set('Conecta primero el firmware del tercer parcial.');return
        if self.waiting:self.status.set('Espera confirmación o pulsa PARAR.');return
        self.commands=deque(commands);self.next_command()
    def next_command(self):
        if not self.commands:self.waiting=None;return
        cmd,expected=self.commands.popleft();self.waiting=expected;self.sent_at=time.monotonic()
        if not self.send(cmd):self.commands.clear();self.waiting=None
    def settings(self):
        v={k:float(x.get().replace(',','.')) for k,x in self.values.items()}
        if (not all(math.isfinite(x) for x in v.values()) or not 0<v['kt']<=10 or not .05<=v['imax']<=1
                or not 0<=v['kp']<=255 or not 0<=v['ki']<=1000 or not .01<=v['ramp']<=2
                or not .001<=v['gain']<=1 or v['dir'] not in (-1,1) or not 0<v['torque']<=v['kt']*v['imax']):
            raise ValueError('Revisa Kt, corriente, PI y torque (máximo Kt × límite A).')
        return v
    def start(self):
        try:v=self.settings()
        except ValueError as e:messagebox.showerror('Parámetros',str(e));return
        if not self.last or not self.last.calibrado or self.last.fallo:self.status.set('Espera calibración válida y borra el fallo antes de iniciar.');return
        self.sequence([('STOP','OK,STOP'),('MODE,PC','OK,MODE'),
            (f"CFG,{v['kt']:.6f},{v['imax']:.4f},{v['kp']:.3f},{v['ki']:.3f},{v['ramp']:.4f}",'OK,CFG'),
            (f"GAIN,{v['gain']:.9f}",'OK,GAIN'),
            (f"DIR,{int(v['dir'])}",'OK,DIR'),(f"SET,{v['torque']:.6f}",'OK,SET'),('RUN','OK,RUN')])
    def use_current_limit(self):
        try:
            k=float(self.values['kt'].get().replace(',','.'))
            limit=float(self.values['imax'].get().replace(',','.'))
            if not math.isfinite(k) or not math.isfinite(limit) or not 0<k<=10 or not .05<=limit<=1:
                raise ValueError('Kt debe estar en (0, 10] y el límite entre 0.05 y 1 A.')
        except ValueError as e:messagebox.showerror('Parámetros',str(e));return
        # Consigna redondeada hacia abajo a la precisión enviada por el protocolo.
        self.values['torque'].set(f'{math.floor(k*limit*1e6)/1e6:.6f}')
        self.status.set('Objetivo al límite configurado. Pulsa INICIAR o Aplicar en vivo; el peso máximo aún requiere medición.')
    def apply_target(self):
        try:v=self.settings()
        except ValueError as e:messagebox.showerror('Parámetros',str(e));return
        self.sequence([(f"SET,{v['torque']:.6f}",'OK,SET')])
        # SET no arranca y no actualiza Kt/limites del firmware durante la prueba.
    def compute_kt(self):
        try:k=calcular_kt(float(self.mass.get()),float(self.radius.get()),float(self.holding.get()))
        except ValueError as e:messagebox.showerror('Calibración',str(e));return
        self.values['kt'].set(f'{k:.6f}')
        self.status.set(f'Kt calculado: {k:.6f} N·m/A. Se aplica al iniciar; valida masa, corriente y brazo horizontal.')
    def receive(self,line,now):
        if line is None:
            if self.ready:self.disconnect();self.status.set('Trama serial corrupta: paro y desconexión. Revisa alimentación/USB y vuelve a conectar.')
            return
        if line=='HELLO,TORQUE,1':
            self.disconnect();self.status.set('Firmware anterior: carga torque_corriente.ino nuevo (versión 2, sin temporizador).');return
        if line=='HELLO,TORQUE,2':
            self.commands.clear();self.waiting=None;self.ready=True;self.last_rx=now;self.send('STOP')
            self.status.set('UNO listo: inicio/paro manual, PWM hasta 255. Espera cero calibrado; Kt es preliminar.');return
        if not self.ready:return
        if line.startswith('>'):return # el CSV usa la trama DATA completa
        if line.startswith('DATA,'):
            try:m=Medicion.parse(line)
            except ValueError:self.receive(None,now);return
            self.last=m;self.last_rx=now;self.rows.append((now,m));self.live.append((now,m))
            self.readout.set(f'I: {m.corriente_A:.3f} A   Torque: {m.torque_estimado_Nm:.4f} N·m   PWM: {m.pwm}')
            self.details.set(f'Objetivo: {m.torque_objetivo_Nm:.4f} N·m · ADC {m.adc:.2f} · cero {m.offset_adc:.2f} · ruido {m.ruido_adc:.2f} cuentas · fallo {m.fallo} · calibrado {m.calibrado}')
            self.udp.sendto(m.teleplot(),('127.0.0.1',47269))
            if m.fallo:self.commands.clear();self.waiting=None
            return
        if line.startswith(('ERR,','FAULT,')):
            self.stop();self.status.set(('Arduino: '+line)[:100]);self.log(line);return
        if line.startswith('OK,') and len(line)<40:
            self.log(line)
            if line==self.waiting:self.waiting=None;self.next_command()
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
        self.draw(now);self.root.after(50,self.tick)
    def draw(self,now):
        c=self.canvas;c.delete('all');w=c.winfo_width();h=c.winfo_height()
        if w<120 or h<120:return
        c.create_text(12,12,anchor='nw',text='Torque [N·m] · objetivo azul / estimado verde · últimos 20 s')
        points=[(t-now,m) for t,m in self.live if t>=now-20 and m.calibrado]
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
