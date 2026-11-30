import os
import queue
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

from nms_host import HostClient


class HostClientAliveTest(unittest.TestCase):
    def test_stops_when_engine_is_gone(self):
        events = queue.Queue()
        client = HostClient("127.0.0.1", 1, events, connect_timeout=60.0, alive=lambda: False)
        client._run()
        kinds = [e[0] for e in list(events.queue)]
        self.assertIn("error", kinds)


if __name__ == "__main__":
    unittest.main()
