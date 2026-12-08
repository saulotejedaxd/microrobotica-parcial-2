from pathlib import Path
import sys,unittest,time,tempfile,csv,math
from unittest.mock import Mock,patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'software'))
from modelo import calcular_kt,torque_carga,calibrar_ganancia,Medicion,Lineas,guardar_csv
from calibrar_kt import ajustar
from panel_torque import Panel,effort_current,fault_message

DATA='DATA,1000,0.05,0.049,0.06063,0.05941,0,30,1,512,513.004,0.7,0,1'
class ModelTest(unittest.TestCase):
    def test_kt_reportado(self):
        self.assertAlmostEqual(torque_carga(206,3),.0606258)
        self.assertAlmostEqual(calcular_kt(206,3,.05),1.212516)
        self.assertAlmostEqual(torque_carga(206,3,30),.0303129)
    def test_invalid_calibration(self):
        for current in (0,-1,float('nan')):
            with self.assertRaises(ValueError):calcular_kt(206,3,current)
        with self.assertRaises(ValueError):calibrar_ganancia(.05,513,512)
    def test_gain(self):self.assertAlmostEqual(calibrar_ganancia(.5,522,512),.05)
    def test_fit(self):
        result=ajustar([{'masa_g':206,'radio_cm':3,'corriente_A':.05}])
        self.assertTrue(result['corriente_cerca_resolucion_nominal'])
        self.assertAlmostEqual(result['kt_Nm_por_A'],1.212516)
    def test_frame(self):
        m=Medicion.parse(DATA);self.assertEqual(m.pwm,30);self.assertEqual(m.calibrado,1)
        self.assertEqual(Medicion.parse(DATA.replace(',30,1,',',255,1,')).pwm,255)
        self.assertIn(b'torque_estimado_Nm:0.05941',m.teleplot())
        for line in (DATA.replace('0.049','nan'),DATA+',0',DATA.replace(',30,1,',',999,1,')):
            with self.assertRaises(ValueError):Medicion.parse(line)
    def test_fragmented_bytes(self):
        p=Lineas();self.assertEqual(p.feed(b'HELLO,TOR'),[])
        self.assertEqual(p.feed(b'QUE,1\r\n'),['HELLO,TORQUE,1'])
    def test_noise_bounded_and_recovers(self):
        p=Lineas();result=p.feed(b'X'*100000+b'\n'+DATA.encode()+b'\n')
        self.assertIn(None,result);self.assertEqual(result[-1],DATA);self.assertLessEqual(len(p.buffer),200)
        self.assertIn(None,p.feed(b'ERR,PARAM\xff\n'))
    def test_csv(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d)/'registro.csv';guardar_csv(p,[(10,Medicion.parse(DATA)),(11,Medicion.parse(DATA))])
            with p.open() as f:rows=list(csv.DictReader(f))
            self.assertEqual(float(rows[1]['pc_s']),1)
            self.assertEqual(float(rows[0]['torque_estimado_Nm']),.05941)

class PanelTest(unittest.TestCase):
    def setUp(self):
        from collections import deque
        self.p=Panel.__new__(Panel);self.p.commands=deque();self.p.waiting=None;self.p.ready=True
        self.p.status=Mock();self.p.log=Mock();self.p.send=Mock(return_value=True)
    def test_command_sequence_ack(self):
        p=self.p;p.sequence([('SET,.06','OK,SET'),('RUN','OK,RUN')])
        self.assertEqual(p.send.call_args.args,('SET,.06',))
        p.receive('OK,SET',time.monotonic());self.assertEqual(p.send.call_args.args,('RUN',))
    def test_stop_cancels_late_ack(self):
        p=self.p;p.sequence([('SET,.06','OK,SET'),('RUN','OK,RUN')]);p.stop();p.send.reset_mock()
        p.receive('OK,SET',time.monotonic());p.send.assert_not_called()
    def test_error_cancels_run(self):
        p=self.p;p.sequence([('SET,.06','OK,SET'),('RUN','OK,RUN')]);p.receive('ERR,PARAM',time.monotonic())
        self.assertEqual(p.send.call_args.args,('STOP',));self.assertFalse(p.commands)
    def test_damaged_data_disconnects(self):
        p=self.p;p.disconnect=Mock();p.receive('DATA,wrong',time.monotonic());p.disconnect.assert_called_once()
    def test_start_configures_before_run(self):
        p=self.p;p.last=Medicion.parse(DATA.replace(',30,1,',',0,0,'))
        p.settings=Mock(return_value=dict(kt=1.212516,imax=.5,kp=70,ki=180,ramp=.5,gain=.048828125,dir=1,current=.05))
        p.start()
        for ack in ('OK,STOP','OK,MODE','OK,CFG','OK,GAIN','OK,DIR','OK,SET'):
            self.assertNotIn('RUN',[c.args[0] for c in p.send.call_args_list])
            p.receive(ack,time.monotonic())
        commands=[c.args[0] for c in p.send.call_args_list]
        self.assertEqual(commands[-1],'RUN')
        self.assertEqual(commands[3],'GAIN,0.048828125')
        self.assertEqual(commands[-2],'AMP,0.050000')
        p.receive('OK,RUN',time.monotonic());self.assertTrue(p.pc_running)
    def test_old_firmware_rejected(self):
        p=self.p;p.disconnect=Mock();p.receive('HELLO,TORQUE,1',time.monotonic())
        p.disconnect.assert_called_once();p.send.assert_not_called()
    def test_effort_within_current_limit(self):
        for limit in (.05,.1,.5,.75,1):
            for percent in range(101):
                self.assertGreaterEqual(effort_current(percent,limit),0)
                self.assertLessEqual(effort_current(percent,limit),limit)
        self.assertAlmostEqual(effort_current(10,.5),.05)
        for percent in (-1,101,float('nan')):
            with self.assertRaises(ValueError):effort_current(percent,.5)
    def test_apply_uses_active_limit(self):
        p=self.p;p.pc_running=True;p.last=Medicion.parse(DATA);p.applied_limit=.5
        p.effort=Mock();p.effort.get.return_value=100
        p.apply_target();p.send.assert_called_once_with('AMP,0.500000')
    def test_apply_zero_allowed_without_restart(self):
        p=self.p;p.pc_running=True;p.last=Medicion.parse(DATA);p.applied_limit=.5
        p.effort=Mock();p.effort.get.return_value=0
        p.apply_target();p.send.assert_called_once_with('AMP,0.000000')
    def test_apply_cannot_start_stopped_motor(self):
        p=self.p;p.pc_running=False;p.apply_target();p.send.assert_not_called()
    def test_fault_explains_speed(self):
        p=self.p;p.receive('FAULT,6',time.monotonic())
        self.assertIn('60 RPM',p.status.set.call_args.args[0]);self.assertFalse(p.pc_running)
    def test_preview_never_sends(self):
        p=self.p;p.pc_running=False;p.effort=Mock();p.effort.get.return_value=50
        p.effort_text=Mock();p.request_text=Mock();p.values={'imax':Mock()};p.values['imax'].get.return_value='.5'
        p.preview();p.send.assert_not_called();self.assertIn('0.250 A',p.request_text.set.call_args.args[0])
    def test_data_updates_speed_and_fault_in_plain_language(self):
        from collections import deque
        p=self.p;p.last=None;p.rows=deque();p.live=deque();p.udp=Mock()
        p.metrics={k:Mock() for k in ('current','torque','rpm')};p.run_state=Mock();p.details=Mock()
        p.receive(DATA.replace(',0,30,1,',',65,0,0,').replace(',0,1',',6,1'),time.monotonic())
        self.assertIn('60 RPM',p.status.set.call_args.args[0])
        p.metrics['rpm'].set.assert_called_once_with('65.0 RPM')
        self.assertFalse(p.pc_running)

if __name__=='__main__':unittest.main()
