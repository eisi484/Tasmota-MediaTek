"""Check the Home Assistant announcements published by the production discovery driver."""
import argparse
import json
from pathlib import Path
import re
import subprocess

HERE = Path(__file__).resolve().parent
PORT = HERE.parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--cxx", default="g++")
options = parser.parse_args()
output = PORT / "build/host-tests"
output.mkdir(parents=True, exist_ok=True)
source = (PORT.parents[1] / "tasmota/tasmota_xdrv_driver/xdrv_12_discovery.ino").read_text(encoding="utf-8")
block = re.search(r"^#ifdef USE_YLXD01YL_LIGHT\n/\*.*?^#endif  // USE_YLXD01YL_LIGHT$", source, re.M | re.S)
if not block:
    raise RuntimeError("Lamp discovery not found")
(output / "lamp_discovery.inc").write_text(block.group(), encoding="utf-8")
# Response limit (MESSZ) and MQTT packet limit, with room for a longer device topic.
LIMIT = 1040 - 2 * 40


def run(*defines, clear=False):
    executable = output / "discovery.exe"
    subprocess.run([options.cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", *defines,
                    "-I" + str(output), str(HERE / "discovery_test.cpp"), "-o", str(executable)], check=True)
    text = subprocess.run([str(executable), *(["clear"] if clear else [])], check=True,
                          capture_output=True, encoding="utf-8").stdout
    return dict(line.split("\t") for line in text.splitlines())


messages = run()
assert messages.pop("homeassistant/switch/0123456789AB_lampnight/config") == ""
entities = {}
for topic, payload in messages.items():
    assert len(payload) < LIMIT and len(topic) + len(payload) < 1200 - 2 * 40 - 20, (topic, len(payload))
    _, component, identifier, _ = topic.split("/")
    config = entities[component, identifier.split("_")[1]] = json.loads(payload)
    assert config["uniq_id"] == identifier
    assert config["avty_t"] == "tele/tasmota_ABCDEF/LWT" and config["pl_avail"] == "Online"
    assert config["dev"] == {"cns": [["mac", "01:23:45:67:89:AB"]]}
assert set(entities) == {("light", "nightlight"), ("light", "daylight"), ("select", "poweronmode"),
                         ("text", "nightstart"), ("text", "nightend"), ("button", "restart"),
                         ("sensor", "silences")}
night, day = entities["light", "nightlight"], entities["light", "daylight"]
assert (night["cmd_t"], night["stat_t"]) == ("cmnd/tasmota_ABCDEF/LampNightLight", "stat/tasmota_ABCDEF/NIGHTLIGHT")
assert (day["cmd_t"], day["stat_t"]) == ("cmnd/tasmota_ABCDEF/LampDayLight", "stat/tasmota_ABCDEF/DAYLIGHT")
assert night["name"] == "Night light" and day["name"] == "Main light"
for light in (night, day):
    assert light["schema"] == "json" and light["bri_scl"] == 100 and light["flash"] is False
assert day["color_temp_kelvin"] is True and (day["min_kelvin"], day["max_kelvin"]) == (2700, 6500)
mode = entities["select", "poweronmode"]
names = "['" + "','".join(mode["ops"]) + "']"
assert len(set(mode["ops"])) == 5
assert mode["val_tpl"] == "{{ " + names + "[value_json.PowerOnMode] }}"
assert mode["cmd_tpl"] == "{{ " + names + ".index(value) }}"
for name in ("nightstart", "nightend"):
    text = entities["text", name]
    for value, valid in (("22:00", True), ("06:30", True), ("24:00", False), ("6:30", False), ("12:60", False)):
        assert bool(re.match(text["pattern"], value)) is valid
assert entities["button", "restart"]["pl_prs"] == "1" and "stat_t" not in entities["button", "restart"]
assert "cmd_t" not in entities["sensor", "silences"]
# SetOption19 1 clears the same topics.
cleared = run(clear=True)
assert set(cleared) - set(messages) == {"homeassistant/switch/0123456789AB_lampnight/config"}
assert not any(cleared.values())
named = run('-DLAMP_NAME_NIGHT_LIGHT="Nachtlicht"')
assert json.loads(named["homeassistant/light/0123456789AB_nightlight/config"])["name"] == "Nachtlicht"
# Every name can be changed alone. The longest names still fit; unusable ones stop the build.
DEFAULTS = dict(re.findall(r'#define (LAMP_NAME_\w+)\s+"(.*)"', block.group()))
assert len(DEFAULTS) == 12
for name in DEFAULTS:
    changed = "\n".join(run(f'-D{name}="Changed"').values())
    assert "Changed" in changed
    for other in set(DEFAULTS.values()) - {DEFAULTS[name]}:
        assert other in changed, (name, other)
longest = run(*(f'-D{name}="{i % 10}{"ä" * 15}x"' for i, name in enumerate(DEFAULTS)))
for topic, payload in longest.items():
    size = len(payload.encode())
    assert size < LIMIT and len(topic) + size < 1200 - 2 * 40 - 20, (topic, size)
    assert not payload or json.loads(payload)
for name, value in (("LAMP_NAME_POWER_ON_3", "It's late"), ("LAMP_NAME_POWER_ON_3", ""),
                    ("LAMP_NAME_RESTART", "x" * 33), ("LAMP_NAME_RESTART", r'a\"b'), ("LAMP_NAME_RESTART", r"a\\b")):
    result = subprocess.run([options.cxx, "-std=c++17", f'-D{name}="{value}"', "-I" + str(output), "-fsyntax-only",
                             str(HERE / "discovery_test.cpp")], capture_output=True, encoding="utf-8")
    assert result.returncode and name + ": 1 to 32 bytes" in result.stderr, (name, value, result.stderr)
assert json.loads(run('-DLAMP_NAME_RESTART="Kid\'s"')["homeassistant/button/0123456789AB_restart/config"])["name"] == "Kid's"
print("Home Assistant discovery tests passed: 7 entities, topics, templates, size, removal and names")
