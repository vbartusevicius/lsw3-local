"""The button's reset removes every setting that the inverter driver keeps in a file. Standard library only."""
import re
import unittest
from pathlib import Path

# What the owner had in the inverter before battery saver: without it, that could not be brought back
NOT_A_SETTING = {"/before.cfg", "/before2.cfg"}
OPENBEKEN = Path(__file__).resolve().parent.parent / "firmware" / "openbeken"


class ButtonResetTest(unittest.TestCase):
    def test_removes_every_settings_file(self):
        driver = "".join(path.read_text() for path in sorted((OPENBEKEN / "driver").glob("*.cpp")))
        kept = set(re.findall(r'"(/\w+\.cfg)"', driver))
        self.assertLessEqual(NOT_A_SETTING, kept)
        board = (OPENBEKEN / "lsw3" / "lsw3_board.c").read_text()
        reset = board.split("static void ResetSettings(void)", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("/network.cfg", kept)
        self.assertEqual(kept - NOT_A_SETTING, set(re.findall(r'"(/[\w.]+)"', reset)))


if __name__ == "__main__":
    unittest.main()
