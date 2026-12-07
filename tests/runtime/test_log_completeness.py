"""A pre-drain dropped=0 sample cannot certify the final file."""
import importlib.util
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location("log_check", Path(__file__).resolve().parents[2] / "scripts/check_log_completeness.py")
log_check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(log_check)
TRAILER = ("async writer: stopped: 10 records written, 0 dropped, 0 rejected, 0 discarded, 0 open and 0 "
           "write failures, queue peak 120 of 4096 bytes; lost: 0 critical (log) and 0 bulk (CSV) records "
           "dropped, 0 bulk records shed at shutdown; 0 bulk files still to close after this line\n")


class CompletenessTests(unittest.TestCase):
    def classify(self, text):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "log"
            path.write_text(text)
            return log_check.inspect_log(path)

    def test_missing_trailer_never_uses_intermediate_zero_loss(self):
        s = self.classify("report: dropped=0\nexit after 1287 frames\ngeometry event serial=55\n")
        self.assertEqual(s["status"], "FAILED")
        self.assertEqual(s["final_counters"], "UNKNOWN")
        self.assertEqual(s["join"], "UNKNOWN")

    def test_trailer_has_no_authority_over_subsequent_close(self):
        s = self.classify("last producer\n" + TRAILER)
        self.assertEqual(s["status"], "PASS")
        self.assertEqual(s["sink_close"], "UNKNOWN")
        self.assertEqual(s["power_loss_durability"], "UNKNOWN")
        self.assertTrue(s["no_reported_loss"])

    def test_reported_losses(self):
        self.assertEqual(self.classify(TRAILER.replace("0 write failures", "1 write failures"))["status"], "FAILED")
        self.assertEqual(self.classify(TRAILER.replace("lost: 0 critical", "lost: 2 critical"))["status"], "FAILED")
        bulk = self.classify(TRAILER.replace("0 bulk records shed", "12 bulk records shed"))
        self.assertEqual(bulk["status"], "PASS")
        self.assertFalse(bulk["no_reported_loss"])

    def test_truncated_duplicate_or_nonfinal_trailer(self):
        for text in (TRAILER[:-1], TRAILER + "late line\n", TRAILER + TRAILER, TRAILER[:70] + "\n"):
            with self.subTest(text=text):
                self.assertEqual(self.classify(text)["status"], "FAILED")


if __name__ == "__main__":
    unittest.main()
