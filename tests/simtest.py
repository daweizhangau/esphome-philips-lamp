"""Runs the component against a simulated lamp, and drives it the way Home Assistant would.

    esphome compile tests/host-test.yaml
    python tests/simtest.py            # a lamp that behaves like the real one, see PROTOCOL.md
    python tests/simtest.py spaces     # lamps that want get_prop written differently
    python tests/simtest.py single

Needs Linux or macOS, and Python with ESPHome installed.
"""

import asyncio
import os
from pathlib import Path
import pty
import subprocess
import sys
import tempfile
import time
import tty

from aioesphomeapi import APIClient

PROGRAM = Path(__file__).parent / ".esphome/build/lamp-test/.pioenvs/lamp-test/program"
PORT = "/tmp/philips-lamp-test"  # as in host-test.yaml
PROPS = "power bright notifystatus ambstatus ambvalue eyecare scene_num bls dvalue".split()
COMMANDS = {
    "set_power": "power",
    "set_bright": "bright",
    "enable_amb": "ambstatus",
    "set_amb_bright": "ambvalue",
    "set_eyecare": "eyecare",
    "set_user_scene": "scene_num",
    "enable_bl": "bls",
    "set_notifyuser": "notifystatus",
    "delay_off": "dvalue",
}
LIMITS = {"bright": (1, 100), "ambvalue": (1, 100), "scene_num": (1, 3), "dvalue": (0, 60)}


def fmt(value):
    return f'"{value}"' if isinstance(value, str) else str(value)


class Lamp:
    """The lamp's controller, at the other end of a pseudo-terminal."""

    def __init__(self, form):
        self.form = form
        self.state = dict(power="on", bright=37, notifystatus="off", ambstatus="off", ambvalue=41,
                          eyecare="on", scene_num=3, bls="on", dvalue=0)
        self.sets, self.notices, self.bad_answers, self.outbox = [], [], [], []
        self.silent = False
        self.deaf_until = 0
        self.master, slave = pty.openpty()
        tty.setraw(self.master)
        tty.setraw(slave)
        os.set_blocking(self.master, False)
        if os.path.islink(PORT):
            os.unlink(PORT)
        os.symlink(os.ttyname(slave), PORT)

    def set_props(self, **values):
        """Change something on the lamp and announce it, like a touch key."""
        self.state.update(values)
        self.outbox.append("props " + " ".join(f"{k} {fmt(v)}" for k, v in values.items()))

    def handle(self, command):
        name, _, args = command.partition(" ")
        if name == "none":
            return
        if name.startswith("MIIO_"):
            if time.time() < self.deaf_until:
                return
            self.notices.append(command)
            if name == "MIIO_model_req":
                self.outbox.append("model philips.light.sread1")
            elif name == "MIIO_mcu_version_req":
                self.outbox.append("mcu_version 0026")
        elif name == "get_prop":
            self.get_prop(args)
        elif name in COMMANDS:
            self.set(command, COMMANDS[name], args)
        # the lamp doesn't answer unknown commands

    def get_prop(self, args):
        separator = {"commas": ",", "spaces": " ", "single": None}[self.form]
        names = [n.strip('"') for n in (args.split(separator) if separator else [args])]
        values = [fmt(self.state[n]) for n in names if n in PROPS]
        self.outbox.append(("result " + (separator or ",").join(values)).strip())

    def set(self, command, prop, args):
        self.sets.append(command)
        value = args.strip('"') if '"' in args else int(args)
        low, high = LIMITS.get(prop, (None, None))
        if low is not None and not low <= value <= high:
            self.outbox.append('error "param error" -5001')
            return
        self.state[prop] = value
        self.outbox.append('result "ok"')
        if prop in ("power", "eyecare"):
            self.set_props(**{prop: value})
        elif prop == "ambstatus" and value == "on" and self.state["power"] == "off":
            self.set_props(power="on")  # the ambient light can't run alone

    async def run(self):
        self.deaf_until = time.time() + 4  # requests made during start-up get lost
        received = b""
        while True:
            await asyncio.sleep(0.05)
            if self.silent:
                continue
            line = self.outbox.pop(0) if self.outbox else "get_down"
            os.write(self.master, line.encode() + b"\r")
            end = time.time() + 0.3
            while b"\r" not in received and time.time() < end:
                await asyncio.sleep(0.005)
                try:
                    received += os.read(self.master, 4096)
                except BlockingIOError:
                    pass
            if b"\r" not in received:
                self.bad_answers.append((line, None))
                continue
            answer, received = received.split(b"\r", 1)
            answer = answer.decode()
            if line == "get_down" and answer.startswith("down "):
                self.handle(answer[5:])
            elif answer != ("error" if line == "get_down" else "ok"):
                self.bad_answers.append((line, answer))


class Test:
    def __init__(self, lamp):
        self.lamp = lamp
        self.failures = 0
        self.states, self.history = {}, []

    def check(self, name, ok, info=""):
        self.failures += not ok
        print("PASS" if ok else "FAIL", name, "" if ok else info, flush=True)

    def sent(self, name, *expected):
        """Check the commands the lamp got since the last call."""
        self.check(name, self.lamp.sets == list(expected), self.lamp.sets)
        self.lamp.sets.clear()

    def on_state(self, state):
        self.states[state.key] = state
        self.history.append(state)

    def get(self, name):
        return getattr(self.states.get(self.keys[name]), "state", None)

    def light(self, name):
        state = self.states[self.keys[name]]
        return state.state, round(state.brightness * 100)

    async def connect(self):
        for _ in range(50):
            self.api = APIClient("127.0.0.1", 6053, None)
            try:
                await self.api.connect(login=True)
                break
            except Exception:  # not listening yet
                await asyncio.sleep(0.2)
        entities, self.services = await self.api.list_entities_services()
        self.keys = {e.name: e.key for e in entities}
        self.entities = {e.name: e for e in entities}
        self.api.subscribe_states(self.on_state)

    async def raw(self, command):
        result = self.api.execute_service(self.services[0], {"command": command})
        if asyncio.iscoroutine(result):
            await result

    async def start_up(self):
        await asyncio.sleep({"commas": 11, "spaces": 16, "single": 28}[self.lamp.form])
        self.sent("start-up leaves the lamp alone")
        self.check(
            "shows the lamp's state",
            self.light("Main light") == (True, 37)
            and self.light("Ambient light") == (False, 41)
            and [self.get(n) for n in ("Eyecare mode", "Smart night light", "Eye fatigue reminder")]
            == [True, True, False]
            and self.get("Scene") == "Phone / computer"
            and self.get("Turn off after") == 0,
            self.states,
        )
        self.check(
            "asks for model and version until answered",
            (self.get("Lamp model"), self.get("Lamp MCU version")) == ("philips.light.sread1", "0026"),
        )
        self.check("link is up", self.get("Lamp link") is True)

    async def everything_else(self):
        lamp, api, key = self.lamp, self.api, self.keys
        main, ambient = key["Main light"], key["Ambient light"]

        api.light_command(main, state=True, brightness=0.8)
        await asyncio.sleep(1)
        self.sent("brightness", "set_bright 80")
        start = len(self.history)
        for percent in range(20, 71):
            api.light_command(main, state=True, brightness=percent / 100)
            await asyncio.sleep(0.02)
        await asyncio.sleep(2)
        shown = [round(s.brightness * 100) for s in self.history[start:] if s.key == main]
        self.check("dragging the slider doesn't flood the lamp or jump back",
                   lamp.state["bright"] == 70 and len(lamp.sets) < 25 and shown == sorted(shown),
                   (len(lamp.sets), shown))
        lamp.sets.clear()
        api.light_command(main, state=True, brightness=0.3, transition_length=1)
        await asyncio.sleep(2)
        self.sent("a transition is one command", "set_bright 30")

        api.light_command(ambient, state=True, brightness=0.5)
        await asyncio.sleep(1)
        self.sent("ambient light on", 'enable_amb "on"', "set_amb_bright 50")
        api.light_command(main, state=False)
        await asyncio.sleep(1)
        self.sent("main light off", 'set_power "off"')
        self.check("ambient light goes off with it",
                   lamp.state["ambstatus"] == "on" and self.get("Ambient light") is False)
        api.light_command(ambient, state=True)
        await asyncio.sleep(1)
        self.sent("ambient light back on", 'enable_amb "on"')
        self.check("main light comes on with it", self.get("Main light") and self.get("Ambient light"))

        api.switch_command(key["Eyecare mode"], False)
        api.switch_command(key["Smart night light"], False)
        api.switch_command(key["Eye fatigue reminder"], True)
        api.number_command(key["Turn off after"], 30)
        api.select_command(key["Scene"], "Adult reading")
        await asyncio.sleep(2)
        self.sent("switches, timer, scene", 'set_eyecare "off"', 'enable_bl "off"', 'set_notifyuser "on"',
                  "delay_off 30", "set_user_scene 2")

        timer = self.entities["Turn off after"]
        self.check("timer range and step", (timer.min_value, timer.max_value, timer.step) == (0, 360, 5), timer)
        api.number_command(timer.key, 60)
        await asyncio.sleep(1)
        api.number_command(timer.key, 0)
        await asyncio.sleep(1)
        self.sent("longest timer, then cancel", "delay_off 60", "delay_off 0")
        self.check("the lamp accepted both", lamp.state["dvalue"] == 0 and self.get("Turn off after") == 0)

        api.number_command(timer.key, 360)
        await asyncio.sleep(6)
        self.sent("a long timer starts with the lamp's longest", "delay_off 60")
        self.check("and shows the whole time", self.get("Turn off after") == 360, self.get("Turn off after"))
        lamp.state["dvalue"] = 51
        await asyncio.sleep(6)
        self.sent("the lamp's timer is left alone at first")
        lamp.state["dvalue"] = 50
        await asyncio.sleep(6)
        self.sent("then restarted", "delay_off 60")
        lamp.set_props(power="off")
        lamp.state["dvalue"] = 0  # as the real lamp does
        await asyncio.sleep(6)
        self.check("turning the lamp off cancels it", self.get("Turn off after") == 0)
        lamp.set_props(power="on")
        await asyncio.sleep(6)
        self.sent("and it stays cancelled")
        api.number_command(timer.key, 360)
        await asyncio.sleep(1)
        api.number_command(timer.key, 30)
        await asyncio.sleep(6)
        self.sent("a short timer replaces a long one", "delay_off 60", "delay_off 30")
        self.check("and shows", self.get("Turn off after") == 30)
        api.number_command(timer.key, 61)
        await asyncio.sleep(1)
        lamp.state["dvalue"] = 59
        await asyncio.sleep(66)
        self.sent("the lamp gets the last hour", "delay_off 60", "delay_off 60")
        lamp.state["dvalue"] = 45
        await asyncio.sleep(6)
        self.sent("and is then left to finish")
        self.check("showing the lamp's own time", self.get("Turn off after") == 45)
        api.number_command(timer.key, 0)
        await asyncio.sleep(1)
        lamp.sets.clear()

        lamp.set_props(power="off")
        await asyncio.sleep(0.7)
        self.check("a touch key shows at once", not self.get("Main light") and not self.get("Ambient light"))
        lamp.state.update(power="on", bright=22)
        await asyncio.sleep(6)
        self.check("an unannounced change is found by polling", self.light("Main light") == (True, 22))
        self.sent("none of that is sent back to the lamp")

        await self.raw("set_user_scene 4")
        await asyncio.sleep(1)
        self.check("a refusal is reported", self.get("Last lamp message") == 'error "param error" -5001')
        lamp.sets.clear()
        await self.raw("update_fw")
        lamp.silent = True
        await asyncio.sleep(6)
        self.check("silence is noticed", self.get("Lamp link") is False)
        api.light_command(main, state=False)
        await asyncio.sleep(0.3)
        lamp.silent = False
        await asyncio.sleep(2)
        self.check("lamp comes back", self.get("Lamp link") is True)
        self.check("network state is passed on", "MIIO_net_change cloud" in lamp.notices, lamp.notices)


async def main(form):
    lamp = Lamp(form)
    test = Test(lamp)
    seen = []
    handle = lamp.handle
    lamp.handle = lambda command: (seen.append(command), handle(command))
    log = Path(tempfile.gettempdir()) / f"philips-lamp-test-{form}.log"
    with log.open("w") as out:
        program = subprocess.Popen([PROGRAM], stdout=out, stderr=out)
        lamp_task = None
        try:
            await test.connect()  # a new build can take seconds to start
            lamp_task = asyncio.create_task(lamp.run())
            await test.start_up()
            if form == "commas":
                await test.everything_else()
                test.check("update_fw is never sent", not any("update_fw" in c for c in seen))
            test.check("every line was answered as documented", not lamp.bad_answers, lamp.bad_answers[:5])
        finally:
            program.terminate()
            if lamp_task:
                lamp_task.cancel()
            os.unlink(PORT)
    print(f"{form}: {test.failures} failures, log in {log}")
    return test.failures


if __name__ == "__main__":
    sys.exit(1 if asyncio.run(main(sys.argv[1] if len(sys.argv) > 1 else "commas")) else 0)
