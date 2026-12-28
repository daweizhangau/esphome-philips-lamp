"""Philips / Xiaomi Eyecare desk lamp 2 (philips.light.sread1) over the miIO serial text protocol."""

import esphome.codegen as cg
from esphome.components import uart
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_MODEL

DEPENDENCIES = ["network", "uart"]
AUTO_LOAD = [
    "binary_sensor",
    "light",
    "number",
    "select",
    "switch",
    "text_sensor",
]

CONF_PHILIPS_SREAD_ID = "philips_sread_id"

philips_sread_ns = cg.esphome_ns.namespace("philips_sread")
PhilipsSread = philips_sread_ns.class_(
    "PhilipsSread", cg.PollingComponent, uart.UARTDevice
)

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(PhilipsSread),
            # Only told back to the lamp MCU if it asks before naming its own model
            cv.Optional(CONF_MODEL, default="philips.light.sread1"): cv.string_strict,
        }
    )
    .extend(cv.polling_component_schema("5s"))
    .extend(uart.UART_DEVICE_SCHEMA)
)

FINAL_VALIDATE_SCHEMA = uart.final_validate_device_schema(
    "philips_sread", baud_rate=115200, require_tx=True, require_rx=True
)

# Shared by every entity platform of this component
HUB_SCHEMA = cv.Schema({cv.GenerateID(CONF_PHILIPS_SREAD_ID): cv.use_id(PhilipsSread)})


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    cg.add(var.set_model(config[CONF_MODEL]))
