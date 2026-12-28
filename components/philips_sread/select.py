import esphome.codegen as cg
from esphome.components import select
import esphome.config_validation as cv
from esphome.const import CONF_OPTIONS

from . import CONF_PHILIPS_SREAD_ID, HUB_SCHEMA, philips_sread_ns

DEPENDENCIES = ["philips_sread"]

CONF_SCENE = "scene"

SreadSceneSelect = philips_sread_ns.class_("SreadSceneSelect", select.Select)

CONFIG_SCHEMA = HUB_SCHEMA.extend(
    {
        cv.Required(CONF_SCENE): select.select_schema(
            SreadSceneSelect, icon="mdi:palette-outline"
        ).extend(
            {
                # In order: the first option is the lamp's scene number 1. The lamp refuses 4 and up.
                # Names from Xiaomi's app (eye-care mode); the lamp only acts on them in that mode.
                cv.Optional(
                    CONF_OPTIONS,
                    default=["Children's study", "Adult reading", "Phone / computer"],
                ): cv.All(cv.ensure_list(cv.string_strict), cv.Length(min=1, max=9)),
            }
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_PHILIPS_SREAD_ID])
    conf = config[CONF_SCENE]
    var = await select.new_select(conf, hub, options=conf[CONF_OPTIONS])
    cg.add(hub.set_scene_select(var))
