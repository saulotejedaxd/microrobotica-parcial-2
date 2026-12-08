from pathlib import Path
import sys,unittest,time,tempfile,csv,math
from unittest.mock import Mock,patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'software'))
from modelo import calcular_kt,torque_carga,calibrar_ganancia,Medicion,Lineas,guardar_csv
from calibrar_kt import ajustar
from panel_torque import Panel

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
        p=self.p;p.last=Medicion.parse(DATA)
        p.settings=Mock(return_value=dict(kt=1.212516,imax=.5,kp=70,ki=180,ramp=.5,gain=.048828125,dir=1,torque=.060626))
        p.start()
        for ack in ('OK,STOP','OK,MODE','OK,CFG','OK,GAIN','OK,DIR','OK,SET'):
            self.assertNotIn('RUN',[c.args[0] for c in p.send.call_args_list])
            p.receive(ack,time.monotonic())
        commands=[c.args[0] for c in p.send.call_args_list]
        self.assertEqual(commands[-1],'RUN')
        self.assertEqual(commands[3],'GAIN,0.048828125')
    def test_old_firmware_rejected(self):
        p=self.p;p.disconnect=Mock();p.receive('HELLO,TORQUE,1',time.monotonic())
        p.disconnect.assert_called_once();p.send.assert_not_called()
    def test_use_limit_does_not_start_or_send(self):
        p=self.p;p.values={k:Mock() for k in ('kt','imax','torque')}
        p.values['kt'].get.return_value='1.212516';p.values['imax'].get.return_value='1'
        p.use_current_limit();p.send.assert_not_called()
        value=float(p.values['torque'].set.call_args.args[0])
        self.assertLessEqual(value,1.212516);self.assertGreater(value,1.212514)

if __name__=='__main__':unittest.main()
