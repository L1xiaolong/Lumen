"""Exercise startup diagnostics without launching a viewer."""

import json
from pathlib import Path
import tempfile
import unittest

from scripts.verify_release_gates import check_startup_log


class StartupGateTest(unittest.TestCase):
    def check(self, events, budget=320, mode="auto"):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "session.jsonl"
            records = [json.dumps({"event": event, "context": {"elapsedMs": ms}})
                       for event, ms in events]
            log.write_text("\n".join(records), encoding="utf-8")
            return check_startup_log(log, budget, mode)

    def test_viewer_requires_submission(self):
        events = [("startup.first_frame", 100), ("viewer.preview_ready", 299)]
        self.assertTrue(self.check(events))
        events.append(("viewer.first_image_submitted", 391))
        self.assertTrue(self.check(events))
        self.assertFalse(self.check(events, 391, "viewer"))

    def test_workspace_and_viewer_are_distinct(self):
        events = [("startup.first_frame", 300)]
        self.assertFalse(self.check(events))
        self.assertFalse(self.check(events, mode="workspace"))
        self.assertTrue(self.check(events, mode="viewer"))
        self.assertTrue(self.check([("viewer.first_image_submitted", 12)], mode="workspace"))

    def test_invalid_elapsed_time(self):
        for value in [None, True, -1, "20", float("nan"), float("inf")]:
            with self.subTest(value=value):
                self.assertTrue(self.check([("viewer.first_image_submitted", value)]))
