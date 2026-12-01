from operator import xor
from functools import reduce

import esphome.config_validation as cv
import esphome.codegen as cg
from esphome.const import (
    CONF_HUMIDITY,
    CONF_ID,
    CONF_PORT,
    CONF_PRESSURE,
    CONF_TEMPERATURE,
    CONF_VERSION,
)
from esphome import pins
from esphome.components.network import IPAddress
from enum import IntEnum, Enum
from esphome.components import uart, socket, sensor
from esphome.types import ConfigType

AUTO_LOAD = ["sensor", "climate"]
DEPENDENCIES = ["logger"]

nibegw_ns = cg.esphome_ns.namespace("nibegw")
NibeGwComponent = nibegw_ns.class_("NibeGwComponent", cg.Component, uart.UARTDevice)
NibeGwHts = nibegw_ns.class_("NibeGwHts", cg.Component)

CONF_DIR_PIN = "dir_pin"
CONF_TARGET = "target"
CONF_TARGET_PORT = "port"
CONF_TARGET_IP = "ip"
CONF_ACKNOWLEDGE = "acknowledge"
CONF_UDP = "udp"

CONF_ACKNOWLEDGE_MODBUS40 = "modbus40"
CONF_ACKNOWLEDGE_RMU40 = "rmu40"
CONF_ACKNOWLEDGE_SMS40 = "sms40"
CONF_READ_PORT = "read_port"
CONF_WRITE_PORT = "write_port"
CONF_PORTS = "ports"
CONF_SOURCE = "source"
CONF_ADDRESS = "address"
CONF_TOKEN = "token"
CONF_COMMAND = "command"
CONF_DATA = "data"
CONF_CONSTANTS = "constants"
CONF_HTS40 = "hts40"
CONF_UNIT = "unit"


class Addresses(IntEnum):
    AXC40 = 0x05
    MODBUS40 = 0x20
    SMS40 = 0x16
    RMU40_S1 = 0x19
    RMU40_S2 = 0x1A
    RMU40_S3 = 0x1B
    RMU40_S4 = 0x1C
    DEH500 = 0x27
    HTS40_1 = 0x90
    HTS40_2 = 0x91
    HTS40_3 = 0x92
    HTS40_4 = 0x93
    EME20 = 0xA4


class Token(IntEnum):
    MODBUS_READ = 0x69
    MODBUS_WRITE = 0x6B
    RMU_WRITE = 0x60
    RMU_DATA = 0x63
    HTS_DATA_FULL = 0x91
    HTS_DATA = 0x92
    ACCESSORY = 0xEE


def addresses_string(value):
    try:
        return Addresses[value].value
    except KeyError:
        raise ValueError(f"{value} is not a valid member of Address")


def real_enum(enum: Enum):
    return cv.enum({i.name: i.value for i in enum})


def _consume_nibegw_sockets(config: ConfigType) -> ConfigType:
    """Register socket needs for nibegw component."""
    # MQTT needs 1 socket for the broker connection
    udp = config[CONF_UDP]
    socket_count = len(udp[CONF_PORTS])
    socket.consume_sockets(socket_count, "nibegw")(config)
    return config


def _upgrade_ports(config: ConfigType) -> ConfigType:
    udp = config[CONF_UDP]
    if port_number := udp[CONF_WRITE_PORT]:
        udp[CONF_PORTS].insert(
            0,
            PORTS_SCHEMA(
                {
                    CONF_PORT: port_number,
                    CONF_ADDRESS: Addresses.MODBUS40.value,
                    CONF_TOKEN: Token.MODBUS_WRITE.value,
                }
            ),
        )
    if port_number := udp[CONF_READ_PORT]:
        udp[CONF_PORTS].insert(
            0,
            PORTS_SCHEMA(
                {
                    CONF_PORT: port_number,
                    CONF_ADDRESS: Addresses.MODBUS40.value,
                    CONF_TOKEN: Token.MODBUS_READ.value,
                }
            ),
        )

    return config


CONSTANTS_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_ADDRESS): cv.Any(real_enum(Addresses), int),
        cv.Required(CONF_TOKEN): cv.Any(real_enum(Token), int),
        cv.Optional(CONF_COMMAND): cv.Any(real_enum(Token), int),
        cv.Required(CONF_DATA): [int],
    }
)

TARGET_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_TARGET_IP): cv.ipv4address,
        cv.Optional(CONF_TARGET_PORT, default=9999): cv.port,
    }
)

PORTS_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_PORT): cv.port,
        cv.Required(CONF_ADDRESS): cv.Any(real_enum(Addresses), int),
        cv.Required(CONF_TOKEN): cv.Any(real_enum(Token), int),
    }
)


def _hts_version(value):
    value = cv.hex_uint16_t(value)
    if value == 0:
        raise cv.Invalid("version must not be 0, the heat pump treats 0 as 'no accessory'")
    if value == 0x5C5C:
        raise cv.Invalid("0x5C5C can not be sent unescaped on the bus")
    return value


HTS40_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(NibeGwHts),
        cv.Required(CONF_UNIT): cv.int_range(min=1, max=4),
        cv.Required(CONF_TEMPERATURE): cv.use_id(sensor.Sensor),
        cv.Required(CONF_HUMIDITY): cv.use_id(sensor.Sensor),
        cv.Optional(CONF_PRESSURE): cv.use_id(sensor.Sensor),
        cv.Optional(CONF_VERSION, default=0x0100): _hts_version,
    }
).extend(cv.COMPONENT_SCHEMA)


def _validate_hts40_units(config: ConfigType) -> ConfigType:
    units = [hts[CONF_UNIT] for hts in config[CONF_HTS40]]
    if len(units) != len(set(units)):
        raise cv.Invalid("Each HTS40 unit number may only be used once", [CONF_HTS40])
    return config


UDP_SCHEMA = cv.Schema(
    {
        cv.Optional(CONF_TARGET, []): cv.ensure_list(TARGET_SCHEMA),
        cv.Optional(CONF_READ_PORT, default=9999): cv.port,
        cv.Optional(CONF_WRITE_PORT, default=10000): cv.port,
        cv.Optional(CONF_SOURCE, []): cv.ensure_list(cv.ipv4address),
        cv.Optional(CONF_PORTS, []): cv.ensure_list(PORTS_SCHEMA),
    }
)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(NibeGwComponent),
            cv.Optional(CONF_ACKNOWLEDGE, default=[]): [
                cv.Any(addresses_string, cv.Coerce(int))
            ],
            cv.Required(CONF_UDP): UDP_SCHEMA,
            cv.Optional(CONF_DIR_PIN): pins.gpio_output_pin_schema,
            cv.Optional(CONF_CONSTANTS, default=[]): cv.ensure_list(CONSTANTS_SCHEMA),
            cv.Optional(CONF_HTS40, default=[]): cv.ensure_list(HTS40_SCHEMA),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(uart.UART_DEVICE_SCHEMA),
    _upgrade_ports,
    _consume_nibegw_sockets,
    _validate_hts40_units,
)


async def to_code(config):
    if dir_pin := config.get(CONF_DIR_PIN):
        dir_pin_data = await cg.gpio_pin_expression(dir_pin)
    else:
        dir_pin_data = 0

    var = cg.new_Pvariable(
        config[CONF_ID],
        dir_pin_data,
    )
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)

    if udp := config.get(CONF_UDP):
        for target in udp[CONF_TARGET]:
            cg.add(
                var.add_target(
                    IPAddress(str(target[CONF_TARGET_IP])), target[CONF_TARGET_PORT]
                )
            )

        for port in udp[CONF_PORTS]:
            cg.add(
                var.add_socket_request(
                    port[CONF_ADDRESS], port[CONF_TOKEN], port[CONF_PORT]
                )
            )

        for source in udp[CONF_SOURCE]:
            cg.add(var.add_source_ip(IPAddress(str(source))))

    if config[CONF_ACKNOWLEDGE]:
        for address in config[CONF_ACKNOWLEDGE]:
            cg.add(var.add_acknowledge(address))

    def xor8(data: bytes) -> int:
        chksum = reduce(xor, data)
        if chksum == 0x5C:
            chksum = 0xC5
        return chksum

    def generate_request(command: int, data: list[int]) -> list[int]:
        packet = [0xC0, command, len(data), *data]
        packet.append(xor8(packet))
        return packet

    for request in config[CONF_CONSTANTS]:
        data = generate_request(
            request.get(CONF_COMMAND, request[CONF_TOKEN]).enum_value,
            request[CONF_DATA],
        )
        cg.add(var.set_request(request[CONF_ADDRESS], request[CONF_TOKEN], data))

    for hts_config in config[CONF_HTS40]:
        hts = cg.new_Pvariable(hts_config[CONF_ID])
        await cg.register_component(hts, hts_config)
        cg.add(hts.set_gw(var))
        cg.add(hts.set_unit(hts_config[CONF_UNIT]))
        cg.add(hts.set_version(hts_config[CONF_VERSION]))
        temperature = await cg.get_variable(hts_config[CONF_TEMPERATURE])
        cg.add(hts.set_temperature_sensor(temperature))
        humidity = await cg.get_variable(hts_config[CONF_HUMIDITY])
        cg.add(hts.set_humidity_sensor(humidity))
        if CONF_PRESSURE in hts_config:
            pressure = await cg.get_variable(hts_config[CONF_PRESSURE])
            cg.add(hts.set_pressure_sensor(pressure))
