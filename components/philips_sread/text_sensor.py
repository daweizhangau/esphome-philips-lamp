import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import CONF_MODEL, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_PHILIPS_SREAD_ID, HUB_SCHEMA

DEPENDENCIES = ["philips_sread"]

SENSORS = {
    CONF_MODEL: "mdi:lamp",
    "mcu_version": "mdi:chip",
    # Last line the component could not map to an entity; for working out the protocol
    "last_message": "mdi:message-text-outline",
}

CONFIG_SCHEMA = HUB_SCHEMA.extend(
    {
        cv.Optional(key): text_sensor.text_sensor_schema(
            icon=icon, entity_category=ENTITY_CATEGORY_DIAGNOSTIC
        )
        for key, icon in SENSORS.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_PHILIPS_SREAD_ID])
    for key in SENSORS:
        if key in config:
            var = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(hub, f"set_{key}_text_sensor")(var))
