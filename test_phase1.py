import tempfile, unittest, subprocess, sys, json, zipfile
from baseline import *
from diagnose import monitor, time, differences
from report import summarize

class LabTests(unittest.TestCase):
    def test_backup(self):
        self.assertEqual(check(),inventory(GAME))

    def test_settings(self):
        with zipfile.ZipFile(ZIP) as z:
            orig = z.read('config.cfg')
        with tempfile.TemporaryDirectory(dir=LAB) as tmp:
            for profile,key in PROFILES.items():
                folder = Path(tmp)/profile
                restore(profile,folder)
                cfg = (folder/'config.cfg').read_bytes()
                self.assertEqual(cfg, orig if not key else orig.replace(
                    f'set {key} "1"'.encode(),f'set {key} "0"'.encode()))
                with self.assertRaises(FileExistsError):
                    restore(profile,folder)

    def test_abnormal_exit(self):
        with tempfile.TemporaryDirectory(dir=LAB) as tmp:
            out = Path(tmp)
            start = time.monotonic()
            child = subprocess.Popen([sys.executable,'-c','import time; time.sleep(2); exit(7)'])
            self.assertEqual(monitor(child,out,start),7)
            self.assertFalse((out/'warnings.txt').exists())
            self.assertTrue(list(out.glob('modules-*.json')))
            (out/'session.json').write_text(json.dumps(dict(route='test',hex_exit='0x00000007')))
            result = summarize(out)
            self.assertIn('exit 0x00000007',result)
            self.assertIn('samples',result)

    def test_changes(self):
        self.assertEqual(differences({'a':1,'b':1},{'b':2,'c':3}),['a','b','c'])

if __name__ == '__main__':
    unittest.main()
