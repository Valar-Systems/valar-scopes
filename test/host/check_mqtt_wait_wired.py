#!/usr/bin/env python3
"""The MQTT task's waits are WIRED (include/MqttWait.h). test_mqtt_wait.cpp proves the rules; this proves MqttPublisher uses
them, and that the reply wait still fits under the watchdog main.cpp sets.

  W1  PubSubClient gets the pausing client, and its pause is vTaskDelay(1): a sleep, which lets the idle task run. A yield
      would not: it lets only tasks of the same priority or higher in.
  W2  The reply wait is set from REPLY_WAIT_S, once, before the first connect.
  W3  Twice REPLY_WAIT_S is under every .timeout_ms main.cpp gives the watchdog (a half-sent reply waits twice).
  W4  The gap: Due is asked before the connect; Failed and Connected are told the time read AFTER it; new settings start again;
      nothing else times the tries.

CONTROLS: each file holds a line it must hold, so a check that reads nothing cannot pass by finding nothing.

    python -I test/host/check_mqtt_wait_wired.py <repo root>   exit 0 wired; 1 a rule not wired; 2 the rig
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_picture_age_wired import strip_comments

FILES = {"header": "src/MqttPublisher.h", "source": "src/MqttPublisher.cpp", "main": "src/main.cpp", "wait": "include/MqttWait.h"}
CONTROLS = {"header": "class MqttPublisher", "source": "client.connect(", "main": "esp_task_wdt_reconfigure(", "wait": "REPLY_WAIT_S"}


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    t = {}
    for k, rel in FILES.items():
        try:
            t[k] = re.sub(r"\s+", " ", strip_comments(open(f"{sys.argv[1]}/{rel}", encoding="utf-8").read()))
        except OSError as e:
            if k != "wait":   # a tree without the rule's own file is NOT WIRED, not a rig fault
                print(f"RIG: cannot read {rel} ({type(e).__name__})")
                return 2
            t[k] = ""
        if CONTROLS[k] not in t[k] and k != "wait":
            print(f"RIG: CONTROL blind: {rel} does not hold {CONTROLS[k]!r}")
            return 2
    print("CONTROLS: every file read holds its own line: True")
    h, s, m = t["header"], t["source"], t["main"]
    connect = s.index("client.connect(")

    def once(text, line):
        return text.index(line) if text.count(line) == 1 else None

    def before(line):
        return once(s, line) is not None and once(s, line) < connect

    def after(line):
        return once(s, line) is not None and once(s, line) > connect

    w1 = (h.count("static void PauseOneTick() { vTaskDelay(1); }") == 1
          and h.count("mqttwait::PausingClient<WiFiClient, PauseOneTick> net;") == 1
          and h.count("PubSubClient client{net};") == 1)
    w2 = s.count("setSocketTimeout(") == 1 and before("client.setSocketTimeout(mqttwait::REPLY_WAIT_S);")
    wait = re.findall(r"constexpr uint16_t REPLY_WAIT_S = (\d+);", t["wait"])
    dogs = [int(x) for x in re.findall(r"\.timeout_ms = (\d+)", m)]
    w3 = len(wait) == 1 and len(dogs) > 0 and all(2 * 1000 * int(wait[0]) < d for d in dogs)
    w4 = (before("if (!mqttwait::Due(retry, millis())) {") and before("mqttwait::NewSettings(retry);")
          and after("mqttwait::Failed(retry, millis());") and after("mqttwait::Connected(retry, millis());")
          and s.count("millis()") == 3)
    for name, ok in (("W1 PubSubClient gets the pausing client, and the pause is a one-tick sleep", w1),
                     ("W2 the reply wait is set once, from REPLY_WAIT_S, before the connect", w2),
                     ("W3 twice the reply wait is under the watchdog's time", w3),
                     ("W4 the tries are timed by the growing gap alone, counted from the end of a try", w4)):
        print(f"{name}: {ok}")
    return 0 if (w1 and w2 and w3 and w4) else 1


if __name__ == "__main__":
    sys.exit(main())
