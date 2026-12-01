import importlib.util
import json
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('baseline', ROOT / 'scripts/openwave_baseline_report.py')
baseline = importlib.util.module_from_spec(spec)
spec.loader.exec_module(baseline)

SERIAL = """BASELINE BEGIN observed=9.10 enforcing=1 warm_rounds=1
BASELINE BOOT wayland_created=8.100 session_published=8.300 init=1.26 appd=4.50 ocean=5.00 session_ready=9.40 ready_before_observation=0 catalogue=9.60 observed=9.10
BASELINE SERVICE name=udevd started=2.100
BASELINE SERVICE name=appd started=4.000
BASELINE CPU window_seconds=10 busy_permille=55 loadavg=0.10 0.20 0.30 1/90 300
BASELINE MEMORY_BEGIN label=idle-after-boot uptime=65.00
MemTotal:        2000000 kB
MemAvailable:    1500000 kB
BASELINE PROC pid=10 comm=appd rss_kb=9000 pss_kb=8000 context=system_u:system_r:openwave_appd_t:s0
BASELINE PROC pid=11 comm=ocean-launcher rss_kb=90000 pss_kb=80000 context=x
BASELINE MEMORY_END label=idle-after-boot unreadable=2
BASELINE LAUNCH id=com.openwave.files kind=cold result=ok request=70.00 accepted=70.10 pid=70.30 frame=71.00 pid_value=500
BASELINE LAUNCH id=com.openwave.files kind=warm result=ok request=80.00 accepted=80.05 pid=80.20 frame=80.50 pid_value=501
BASELINE LAUNCH id=com.openwave.photos kind=warm result=timeout request=90.00 accepted=90.05 pid=90.20 frame=timeout pid_value=502
BASELINE END enforcing=1
"""


class BaselineReportTests(unittest.TestCase):
    def test_summarizes_boot_launch_and_memory(self):
        with tempfile.TemporaryDirectory() as temporary:
            run = Path(temporary) / 'run1'
            run.mkdir()
            (run / 'serial.log').write_text(SERIAL)
            output = Path(temporary) / 'report'
            self.assertEqual(baseline.main([str(run), '--output', str(output)]), 0)
            result = json.loads((output / 'summary.json').read_text())
        self.assertEqual(result['boot']['init_uptime_s']['median'], 1.26)
        self.assertEqual(result['boot']['session_ready_uptime_s']['median'], 9.4)
        self.assertEqual(result['boot']['session_published_uptime_s']['median'], 8.3)
        self.assertEqual(result['boot']['wayland_created_uptime_s']['median'], 8.1)
        cold = result['launch']['com.openwave.files:cold']
        self.assertEqual(cold['request_to_frame_ms']['median'], 1000)
        self.assertEqual(cold['request_to_pid_ms']['median'], 300)
        photos = result['launch']['com.openwave.photos:warm']
        self.assertEqual((photos['attempted'], photos['ok'], photos['timeout']), (1, 0, 1))
        memory = result['memory']['idle-after-boot']
        self.assertAlmostEqual(memory['used_mib(MemTotal-MemAvailable)']['median'], 488.281, places=2)
        self.assertEqual(memory['top_pss_mib_median'][0]['comm'], 'ocean-launcher')
        self.assertEqual(result['cpu']['idle-after-boot_busy_percent']['median'], 5.5)
        self.assertEqual(list(result['services_started_uptime_s']), ['udevd', 'appd'])
        self.assertEqual(result['services_started_uptime_s']['appd']['median'], 4.0)

    def test_incomplete_run_fails(self):
        with tempfile.TemporaryDirectory() as temporary:
            run = Path(temporary) / 'run1'
            run.mkdir()
            (run / 'serial.log').write_text(SERIAL.replace('BASELINE END enforcing=1\n', ''))
            self.assertEqual(baseline.main([str(run), '--output', str(Path(temporary) / 'report')]), 1)

    def test_ready_before_observation_is_not_a_measurement(self):
        with tempfile.TemporaryDirectory() as temporary:
            run = Path(temporary) / 'run1'
            run.mkdir()
            (run / 'serial.log').write_text(SERIAL.replace('ready_before_observation=0', 'ready_before_observation=1'))
            output = Path(temporary) / 'report'
            baseline.main([str(run), '--output', str(output)])
            result = json.loads((output / 'summary.json').read_text())
        self.assertEqual(result['boot']['session_ready_uptime_s'], {'n': 0})
        self.assertEqual(result['boot']['ready_before_observation_runs'], 1)
        self.assertEqual(result['boot']['session_published_uptime_s']['n'], 1)


if __name__ == '__main__':
    unittest.main()
