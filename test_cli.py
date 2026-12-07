import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

BASE = Path(__file__).resolve().parent
CAL = "serial,calibrated_on,result,interval_days,certificate\n"
RUN = "run_id,serial,started_on,ended_on\n"
EXC = "serial,valid_from,valid_through,approval_ref\n"


class CalibrationAudit(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        work = tempfile.TemporaryDirectory()
        cls.addClassCleanup(work.cleanup)
        cls.clipath = Path(work.name)/"calibration-audit"
        subprocess.run([os.environ.get("CXX","c++"),"-std=c++17","-O2","-Wall","-Wextra",
                        "-Wpedantic","-Werror",BASE/"main.cpp","-o",cls.clipath],check=True)

    def run_cli(self,cal=None,runs=None,exc=None,*flags):
        with tempfile.TemporaryDirectory() as d:
            args = [self.clipath]
            for name,content in [('calibrations',cal),('runs',runs),('exceptions',exc)]:
                path = Path(d)/(name+'.csv')
                if content is None:
                    content = (BASE/'examples'/path.name).read_text(encoding='utf-8')
                path.write_text(content,encoding='utf-8')
                args += ['--'+name,path]
            return subprocess.run(args + list(flags),capture_output=True,text=True,timeout=5)

    def test_demo_and_gate(self):
        result = self.run_cli(None,None,None,'--json','--fail-on-gap')
        self.assertEqual(result.returncode,2,result.stderr)
        data=json.loads(result.stdout)
        self.assertEqual(data['summary'],{'calibrated':1,'with_exception':1,'broken_coverage':2})
        self.assertEqual([r['uncovered_days'] for r in data['runs']],[0,3,0,1])
        pressure=data['runs'][1]
        self.assertEqual([s['state'] for s in pressure['segments']],
                         ['calibrated','uncovered','exception','uncovered','calibrated'])
        self.assertEqual(pressure['segments'][2]['approval_ref'],'QMS-EDGE-355')
        self.assertIn('uncovered',self.run_cli().stdout)

    def test_leap_day_and_exact_expiration(self):
        cal=CAL+"S,2024-02-28,pass,2,R1\n"
        runs=RUN+"run,S,2024-02-28,2024-03-01\n"
        result=self.run_cli(cal,runs,EXC,'--json')
        self.assertEqual(result.returncode,0,result.stderr)
        data=json.loads(result.stdout)['runs'][0]
        self.assertEqual([ (d['from'],d['through']) for d in data['segments']],
                         [('2024-02-28','2024-02-29'),('2024-03-01','2024-03-01')])
        self.assertEqual((data['calibrated_days'],data['uncovered_days']),(2,1))

    def test_superseded_certificate_never_returns(self):
        cal=CAL+"S,2025-04-25,pass,14,R1\nS,2025-04-27,pass,1,R2\n"
        run=RUN+"R,S,2025-04-26,2025-04-28\n"
        data=json.loads(self.run_cli(cal,run,EXC,'--json').stdout)['runs'][0]
        self.assertEqual([s['certificate'] for s in data['segments']],['R1','R2','R2'])
        self.assertEqual(data['segments'][-1]['basis'],'expired_calibration')

    def test_exception_only_used_for_gaps(self):
        cal=CAL+"S,2025-10-01,pass,1,R1\n"
        run=RUN+"R,S,2025-10-01,2025-10-02\n"
        exc=EXC+"S,2025-10-01,2025-10-02,Q1\n"
        result=self.run_cli(cal,run,exc,'--json','--fail-on-gap')
        self.assertEqual(result.returncode,0,result.stderr)
        data=json.loads(result.stdout)['runs'][0]
        self.assertEqual(data['status'],'covered_with_exception')
        self.assertIsNone(data['segments'][0]['approval_ref'])
        self.assertEqual(data['segments'][1]['approval_ref'],'Q1')

    def test_validation(self):
        for cal,runs,ex,word in [
            (CAL+"S,2026-02-29,pass,1,C\n",RUN,EXC,'valid YYYY-MM-DD'),
            (CAL+"S,2025-01-01,pass,0,C\n",RUN,EXC,'interval_days'),
            (CAL+"S,2025-01-01,fail,10,C\n",RUN,EXC,'blank interval_days'),
            (CAL+"S,2025-01-01,fail,,C\nS,2025-01-01,pass,1,D\n",RUN,EXC,'same-day'),
            (CAL+"S,2025-01-01,fail,,C\nT,2025-01-01,pass,1,C\n",RUN,EXC,'duplicate certificate'),
            (CAL,RUN+"R,S,2025-01-02,2025-01-01\n",EXC,'ends before'),
            (CAL,RUN,EXC+"S,2025-01-01,2025-01-03,Q1\nS,2025-01-03,2025-01-04,Q2\n",'overlapping'),
            (CAL,RUN,EXC+"S,2025-01-01,2025-01-03,\n",'approval_ref'),
        ]:
            with self.subTest(problem=word):
                result=self.run_cli(cal,runs,ex,'--json')
                self.assertEqual(result.returncode,1)
                self.assertEqual(result.stdout,'')
                self.assertIn(word,result.stderr)

    def test_empty_calibrations_and_max_date(self):
        run=RUN+"R,S,9999-12-31,9999-12-31\n"
        data=json.loads(self.run_cli(CAL,run,EXC,'--json').stdout)['runs'][0]
        self.assertEqual(data['segments'][0]['through'],'9999-12-31')
        self.assertEqual(data['segments'][0]['basis'],'no_prior_calibration')

    def test_adjacent_exception_windows(self):
        ex=EXC+"S,2026-01-01,2026-01-02,X\nS,2026-01-03,2026-01-04,Y\n"
        run=RUN+"R,S,2026-01-02,2026-01-03\n"
        data=json.loads(self.run_cli(CAL,run,ex,'--json').stdout)['runs'][0]
        self.assertEqual([s['approval_ref'] for s in data['segments']],['X','Y'])
        self.assertEqual(data['exception_days'],2)

    def test_csv_bom_quoted_fields_and_crlf(self):
        run='\ufeff'+RUN.rstrip()+'\r\n'+ '"R,1","S""1",2026-01-02,2026-01-02\r\n'
        data=json.loads(self.run_cli(CAL,run,EXC,'--json').stdout)['runs'][0]
        self.assertEqual((data['run_id'],data['serial']),('R,1','S"1'))


if __name__ == "__main__":
    unittest.main()
