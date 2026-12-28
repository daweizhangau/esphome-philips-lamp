import esphome.codegen as cg
from esphome.components import switch
import esphome.config_validation as cv

from . import CONF_PHILIPS_SREAD_ID, HUB_SCHEMA, philips_sread_ns

DEPENDENCIES = ["philips_sread"]

SreadSwitch = philips_sread_ns.class_("SreadSwitch", switch.Switch)
SwitchKind = philips_sread_ns.enum("SwitchKind", is_class=True)

SWITCHES = {
    "eyecare": (SwitchKind.EYECARE, "mdi:eye-check-outline"),
    "night_light": (SwitchKind.NIGHT_LIGHT, "mdi:weather-night"),
    "eye_fatigue_reminder": (SwitchKind.REMINDER, "mdi:bell-outline"),
}

CONFIG_SCHEMA = HUB_SCHEMA.extend(
    {
        cv.Optional(key): switch.switch_schema(
            SreadSwitch, icon=icon, default_restore_mode="DISABLED"
        )
        for key, (_, icon) in SWITCHES.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_PHILIPS_SREAD_ID])
    for key, (kind, _) in SWITCHES.items():
        if key in config:
            var = await switch.new_switch(config[key], hub, kind)
            cg.add(hub.set_switch(kind, var))
