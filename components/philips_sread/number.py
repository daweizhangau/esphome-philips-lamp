import esphome.codegen as cg
from esphome.components import number
import esphome.config_validation as cv
from esphome.const import CONF_MAX_VALUE, CONF_STEP, UNIT_MINUTE

from . import CONF_PHILIPS_SREAD_ID, HUB_SCHEMA, philips_sread_ns

DEPENDENCIES = ["philips_sread"]

CONF_DELAY_OFF = "delay_off"

SreadDelayOffNumber = philips_sread_ns.class_("SreadDelayOffNumber", number.Number)

CONFIG_SCHEMA = HUB_SCHEMA.extend(
    {
        cv.Required(CONF_DELAY_OFF): number.number_schema(
            SreadDelayOffNumber,
            icon="mdi:timer-outline",
            unit_of_measurement=UNIT_MINUTE,
        ).extend(
            {
                cv.Optional(CONF_MAX_VALUE, default=360): cv.int_range(min=1, max=1440),
                cv.Optional(CONF_STEP, default=1): cv.int_range(min=1, max=60),
            }
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_PHILIPS_SREAD_ID])
    conf = config[CONF_DELAY_OFF]
    var = await number.new_number(
        conf,
        hub,
        min_value=0,
        max_value=conf[CONF_MAX_VALUE],
        step=conf[CONF_STEP],
    )
    cg.add(hub.set_delay_off_number(var))
