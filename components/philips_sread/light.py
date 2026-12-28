import esphome.codegen as cg
from esphome.components import light
import esphome.config_validation as cv
from esphome.const import CONF_DEFAULT_TRANSITION_LENGTH, CONF_OUTPUT_ID, CONF_TYPE

from . import CONF_PHILIPS_SREAD_ID, HUB_SCHEMA, philips_sread_ns

DEPENDENCIES = ["philips_sread"]

SreadLight = philips_sread_ns.class_("SreadLight", light.LightOutput)
LightKind = philips_sread_ns.enum("LightKind", is_class=True)

TYPES = {"main": LightKind.MAIN, "ambient": LightKind.AMBIENT}

CONFIG_SCHEMA = light.BRIGHTNESS_ONLY_LIGHT_SCHEMA.extend(
    {
        cv.GenerateID(CONF_OUTPUT_ID): cv.declare_id(SreadLight),
        cv.Required(CONF_TYPE): cv.enum(TYPES, lower=True),
        # The lamp MCU does its own fading and dimming curve
        cv.Optional(
            CONF_DEFAULT_TRANSITION_LENGTH, default="0s"
        ): cv.positive_time_period_milliseconds,
    }
).extend(HUB_SCHEMA)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_PHILIPS_SREAD_ID])
    var = cg.new_Pvariable(config[CONF_OUTPUT_ID], hub, config[CONF_TYPE])
    await light.register_light(var, config)
