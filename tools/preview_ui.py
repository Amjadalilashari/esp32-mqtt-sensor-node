"""Serve web/ on the PC with a fake /api, for working on the page without
flashing the board every time (and for the README screenshots).

    python tools/preview_ui.py      # http://localhost:8095

The numbers are sample data shaped like a room over two hours: a slow
temperature drift, humidity moving the other way, a bit of sensor noise.
"""

import json
import math
import random
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

WEB = Path(__file__).resolve().parent.parent / "web"
START = time.time() - 2 * 3600          # pretend the node booted two hours ago
INTERVAL = 30
rng = random.Random(7)


def sample(up):
    h = up / 3600
    temp = 21.2 + 1.4 * math.sin(h * 1.3) + 0.6 * h / 2 + rng.gauss(0, 0.04)
    rh = 47.5 - 4.0 * math.sin(h * 1.3) + rng.gauss(0, 0.25)
    return [up, round(temp, 2), round(rh, 1), 1640 + rng.randint(-6, 6)]


HISTORY = [sample(up) for up in range(0, 2 * 3600, INTERVAL)][-180:]

CONFIG = {"wifi_ssid": "workshop", "wifi_pass_set": True, "mqtt_uri": "mqtt://192.168.1.10:1883",
          "mqtt_user": "node", "mqtt_pass_set": True, "base_topic": "nodes", "interval_s": INTERVAL,
          "sleep_s": 0, "ha_discovery": True}


def status():
    up = int(time.time() - START)
    last = HISTORY[-1]
    return {
        "node_id": "node-3fa2c1", "fw": "1.0.0", "ip": "192.168.1.47", "ap_mode": False,
        "wifi": True, "ssid": CONFIG["wifi_ssid"], "mqtt": True, "broker": CONFIG["mqtt_uri"],
        "sensor_ok": True, "mqtt_connects": 2, "published": up // INTERVAL, "outbox": 0,
        "dropped": 0, "sensor_errors": 0, "heap": 198_412, "heap_min": 181_760, "uptime": up,
        "interval_s": INTERVAL, "last_error": "lost the broker, buffering readings",
        "reading": {"ts": int(time.time()), "uptime": last[0], "temp": last[1], "rh": last[2],
                    "analog_mv": last[3], "rssi": -58},
    }


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _send(self, code, ctype, body):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = self.path.split("?")[0]
        api = {"/api/status": status, "/api/history": lambda: HISTORY, "/api/config": lambda: CONFIG}
        if path in api:
            return self._send(200, "application/json", json.dumps(api[path]()).encode())
        f = (WEB / ("index.html" if path == "/" else path.lstrip("/"))).resolve()
        if WEB not in f.parents or not f.is_file():
            return self._send(404, "text/plain", b"not found")
        ctype = {".html": "text/html", ".css": "text/css", ".js": "text/javascript"}[f.suffix]
        self._send(200, ctype + "; charset=utf-8", f.read_bytes())

    def do_POST(self):
        self._send(200, "application/json", b'{"ok":true}')


if __name__ == "__main__":
    print("preview on http://localhost:8095 (sample data)")
    ThreadingHTTPServer(("127.0.0.1", 8095), Handler).serve_forever()
