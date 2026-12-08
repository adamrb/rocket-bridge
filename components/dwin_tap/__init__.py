"""dwin_tap: listen-only tap on the serial link between a machine's control
board and its DWIN DGUS display.

Every byte read from each tapped line is streamed, timestamped, to one TCP
client as text lines ("<label> <millis> <hex>\n"), so the host side keeps the
raw capture and does the decoding. On the device we only frame DGUS packets
far enough to count good and bad CRCs, which tells you from Home Assistant
whether the wiring and voltage levels are right.
"""

import re

import esphome.codegen as cg
from esphome.components import sensor, uart
from esphome.components.esp32 import (
    VARIANT_ESP32S3,
    get_esp32_variant,
    include_builtin_idf_component,
)
import esphome.config_validation as cv
from esphome.core import CORE
from esphome.const import (
    CONF_ID,
    CONF_PORT,
    CONF_UART_ID,
    STATE_CLASS_TOTAL_INCREASING,
)

DEPENDENCIES = ["network"]
AUTO_LOAD = ["sensor"]

CONF_LINES = "lines"
CONF_LABEL = "label"
CONF_HEADER = "header"
CONF_BYTES = "bytes"
CONF_GOOD_FRAMES = "good_frames"
CONF_BAD_FRAMES = "bad_frames"
CONF_DROPPED_BYTES = "dropped_bytes"
CONF_RELAY = "relay"
CONF_KEY_VP = "key_vp"
CONF_WIRE = "wire"
CONF_EDGE_TIMING = "edge_timing"

dwin_tap_ns = cg.esphome_ns.namespace("dwin_tap")
DwinTap = dwin_tap_ns.class_("DwinTap", cg.Component)

def _label_token(value):
    if not re.fullmatch(r"[A-Za-z0-9_+-]+", value):
        raise cv.Invalid("label must be ASCII letters, digits, '_', '+' or '-'")
    return value


_counter = sensor.sensor_schema(
    accuracy_decimals=0,
    state_class=STATE_CLASS_TOTAL_INCREASING,
    icon="mdi:counter",
)

LINE_SCHEMA = cv.Schema(
    {
        # Goes on every streamed row, which the host splits on spaces, and the
        # firmware's row buffer is sized for 12 ASCII bytes.
        cv.Required(CONF_LABEL): cv.All(cv.string_strict, cv.Length(min=1, max=12), _label_token),
        cv.Required(CONF_UART_ID): cv.use_id(uart.UARTComponent),
        cv.Optional(CONF_BYTES): _counter,
        cv.Optional(CONF_GOOD_FRAMES): _counter,
        cv.Optional(CONF_BAD_FRAMES): _counter,
        # Inline: everything read on this line is sent back out of the same
        # UART's TX (wire the line through the ESP instead of tapping it), so
        # press_key() can swap a key code into a reply to the key VP read.
        cv.Optional(CONF_RELAY): cv.Schema(
            {
                cv.Optional(CONF_KEY_VP, default=0x1000): cv.hex_uint16_t,
                # Pass the display's line to the board inside the chip (RX pin
                # routed straight to the TX pin) whenever the bridge has
                # nothing of its own to send, so the board gets the display's
                # own signal and timing. The UART takes the pin back only for
                # a key press, the stand-in and the tests. ESP32-S3 only.
                cv.Optional(CONF_WIRE, default=False): cv.boolean,
            }
        ),
    }
)

def _one_relay(lines):
    # The link (link.h) passes one display line on to the board. Other lines
    # can still be tapped.
    if sum(1 for line in lines if CONF_RELAY in line) > 1:
        raise cv.Invalid("only one line can have 'relay'")
    return lines


CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(DwinTap),
        cv.Optional(CONF_PORT, default=6638): cv.port,
        # DGUS frame header. Stock DWIN is 5A A5; some OEMs change it (the
        # Bezzera Duo uses C6 A5), so it is configurable.
        cv.Optional(CONF_HEADER, default=[0x5A, 0xA5]): cv.All(
            cv.ensure_list(cv.hex_uint8_t), cv.Length(min=2, max=2)
        ),
        cv.Required(CONF_LINES): cv.All(
            cv.ensure_list(LINE_SCHEMA), cv.Length(min=1, max=4), _one_relay
        ),
        cv.Optional(CONF_DROPPED_BYTES): _counter,
        # Measure every exchange on the wire (when the reply starts after the
        # request, byte gaps, bit times) and write "#timing" rows to the
        # capture. Needs a tapped board line and a relay line. ESP32-S3 only.
        cv.Optional(CONF_EDGE_TIMING, default=False): cv.boolean,
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_port(config[CONF_PORT]))
    cg.add(var.set_header(config[CONF_HEADER][0], config[CONF_HEADER][1]))
    for index, line in enumerate(config[CONF_LINES]):
        parent = await cg.get_variable(line[CONF_UART_ID])
        cg.add(var.add_line(parent, line[CONF_LABEL]))
        if CONF_RELAY in line:
            cg.add(var.set_relay(index, line[CONF_RELAY][CONF_KEY_VP]))
            if line[CONF_RELAY][CONF_WIRE]:
                if not CORE.is_esp32 or get_esp32_variant() != VARIANT_ESP32S3:
                    raise cv.Invalid("relay 'wire' needs an ESP32-S3")
                cg.add(var.set_wire(True))
        for key, setter in (
            (CONF_BYTES, "set_bytes_sensor"),
            (CONF_GOOD_FRAMES, "set_good_sensor"),
            (CONF_BAD_FRAMES, "set_bad_sensor"),
        ):
            if key in line:
                sens = await sensor.new_sensor(line[key])
                cg.add(getattr(var, setter)(index, sens))
    if config[CONF_EDGE_TIMING]:
        if not CORE.is_esp32 or get_esp32_variant() != VARIANT_ESP32S3:
            raise cv.Invalid("'edge_timing' needs an ESP32-S3")
        include_builtin_idf_component("esp_driver_rmt")
        include_builtin_idf_component("esp_driver_mcpwm")
        cg.add_define("USE_DWIN_TAP_EDGE_TIMING")
        cg.add(var.set_timing(True))
    if CONF_DROPPED_BYTES in config:
        sens = await sensor.new_sensor(config[CONF_DROPPED_BYTES])
        cg.add(var.set_dropped_sensor(sens))
