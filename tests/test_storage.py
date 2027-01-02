"""Runs what is stored on the second flash chip against a simulated one, with power cuts. Needs a C++ compiler."""
import json
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_inverter_library import COMPILER, LIBRARY, STRICT


@unittest.skipUnless(COMPILER, "no C++ compiler")
class StorageTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.program = Path(folder.name) / "program"
        sources = [p for part in ("", "profiles/*/", "definitions/", "control/", "storage/") for p in LIBRARY.glob(part + "*.cpp")]
        subprocess.run([COMPILER, "-std=gnu++14", *STRICT, *map(str, sources), str(LIBRARY / "tests" / "test_storage.cpp"), "-o", str(cls.program)],
                       check=True)

    def run_part(self, part):
        result = subprocess.run([str(self.program), part], capture_output=True, text=True, env={"SHOW_JSON": "1"})
        self.assertEqual(result.returncode, 0, result.stdout[-3000:] + result.stderr)
        return result.stdout

    def test_records(self):
        # A name that comes twice in one message would hide a value, such as a detail that is also called "timestamp"
        messages = [json.loads(line[5:], object_pairs_hook=list) for line in self.run_part("log").splitlines() if line.startswith("PAST ")]
        self.assertGreater(len(messages), 100)
        for message in messages:
            names = [name for name, _ in message]
            self.assertEqual(len(names), len(set(names)), names)
            self.assertEqual(names[:2], ["timestamp", "age_s"])

    def test_outages(self):
        self.run_part("life")

    def test_messages(self):
        messages = [json.loads(line[8:], object_pairs_hook=list) for line in self.run_part("messages").splitlines() if line.startswith("MESSAGE ")]
        self.assertGreater(len(messages), 1000)
        for message in messages:
            names = [name for name, _ in message]
            self.assertEqual(len(names), len(set(names)), names)


if __name__ == "__main__":
    unittest.main()
