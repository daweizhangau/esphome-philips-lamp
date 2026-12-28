import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import DEVICE_CLASS_CONNECTIVITY, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_PHILIPS_SREAD_ID, HUB_SCHEMA

DEPENDENCIES = ["philips_sread"]

CONF_LAMP_LINK = "lamp_link"

CONFIG_SCHEMA = HUB_SCHEMA.extend(
    {
        # On while the lamp MCU keeps talking on the serial link
        cv.Required(CONF_LAMP_LINK): binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_CONNECTIVITY,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_PHILIPS_SREAD_ID])
    var = await binary_sensor.new_binary_sensor(config[CONF_LAMP_LINK])
    cg.add(hub.set_lamp_link_binary_sensor(var))
