# ESPHome components for Nibe heat pumps

An ESPHome component that wraps the Arduino based udp gateway `NibeGW` up, for use with ESPHome configuration.

NibeGW is known to work also on Nibe clone pumps. For example, Jämä STAR RST 6 corresponds to Nibe F1245 and works without modifications.

## Background

When Modbus adapter support is enabled from the heat pump UI, the heat pump will start to send telegrams every now and then. A telegram contains a maximum of 20 registers. Those 20 registers can be configured via the Nibe ModbusManager application.

A telegram from the heat pump must be acknowledged, otherwise the heat pump will raise an alarm and go into the alarm state. Acknowledgement (ACK or NAK) responses should be sent correctly. This component will ACK/NAK and then forward received data to a configured UDP port on a remote host. It will also accept read/write requests on UDP to request other parameters.

## Setup

You will need an esp32 with some type of RS485 converter hooked up to a UART. It can either be a MAX485 based chip or a chip with automatic flow control like a MAX3485. If using an automatic flow controlling chip, don't set the `dir_pin`.

An example of such a board is the [LilyGo T-CAN485](https://github.com/Xinyuan-LilyGO/T-CAN485), this board has an integrated RS485 connection that is verified to work with this setup. An example setup can be found in the [examples](./examples) folder.

Another board that should work but isn't tested is the [LILYGO® T-RSC3 ESP32-C3](https://github.com/Xinyuan-LilyGO/T-RSC3)

If your heat pump has very old software, consider updating it first: [myUplink Firmware Downloads](https://myuplink.com/update-firmware)

> [!NOTE]
> esp8266 boards are currently not supported due to lack of UDP socket abstraction support in esphome.

### Wifi power save mode
It is recommended to disable powersave mode on wifi, to make sure the device does not miss UDP requests sent.

```yaml
wifi:
  power_save_mode: none
```

### Sharing pins with logger
If you are using the same uart as used for the normal logger component, make sure to disable the logger's output to uart.

```yaml
logger:
  baudrate: 0
```

### Configuration example

Add the following to a ESPHome configuration to enable the udp gateway feature to the device.

Minimal Config

```yaml
external_components:
  - source: 
      type: git
      url: https://github.com/elupus/esphome-nibe.git
    components: [ nibegw ]

uart:
  rx_pin: GPIO16
  tx_pin: GPIO17
  baud_rate: 9600

nibegw:
  udp:
    source:
      - 192.168.16.130

  acknowledge:
    - MODBUS40
```

Complete Config

```yaml
external_components:
  - source: 
      type: git
      url: https://github.com/elupus/esphome-nibe.git
    components: [ nibegw ]

logger:
  level: WARNING

uart:
  id: my_uart
  rx_pin: GPIO16
  tx_pin: GPIO17
  baud_rate: 9600

nibegw:
  dir_pin:
    number: GPIO4
    inverted: false

  # If you have a named uart instance, you can specify this here.
  uart_id: my_uart

  udp:
    # The target address(s) to send data to. May also be multicast addresses.
    # the gateway will automatically populate this based on valid requests
    # entering on the read and write port and will remain valid for one
    # minute after last request.
    #
    # If you want a passive listener that never requests data, you can add
    # an explicit target address here.
    target:
      - ip: 192.168.16.130
        port: 9999

    # List of source address to accept read/write from, may be empty for no filter, but
    # this is not recommended.
    source:
      - 192.168.16.130

    # Optional port this device will listen to to receive read requests. Defaults to 9999
    read_port: 9999

    # Optional port this device will listen to to receive write request. Defaults to 10000
    write_port: 10000

    # Optional command ports for specific requests.
    # ports:
    #  - address: RMU40_S3
    #    token: RMU_WRITE
    #    port: 10001

  acknowledge:
    - MODBUS40

    # Enable a dummy RMU40 accessory to receive updates
    # to certain registers faster. This should not be
    # enabled if you have an actual RMU40.
    - RMU40_S4

  # Constant replies to certain requests can be made
  constants:
    - address: MODBUS40
      token: ACCESSORY
      data: [
            0x0A, # MODBUS version low
            0x00, # MODBUS version high
            0x02, # MODBUS address?
      ]

    # Accessory version response
    - address: RMU40_S4
      token: ACCESSORY
      data: [
            0xEE, # RMU ?
            0x03, # RMU version low
            0x01, # RMU version high
      ]

    # Unknown response that nibepi uses
    - address: RMU40_S4
      token: RMU_DATA
      command: RMU_WRITE
      data: [
            0x63,
            0x00,
      ]

    # Constant fixed temperature to avoid pump going into alarm.
    - address: RMU40_S4
      token: RMU_WRITE
      data: [
            0x06, # Temperature
            0x14, # degrees low
            0x00, # degrees high
      ]

# Add a virtual RMU on S3
climate:
  - platform: nibegw
    name: s3
    address: RMU40_S3
    sensor: current_temperature_s3

# Add a temperature sensor taken from home assistant to use for virtual RMU
sensor:
  - platform: homeassistant
    id: current_temperature_s3
    entity_id: sensor.current_temperature_s3
  
```

### Virtual HTS 40 humidity sensor

The gateway can emulate up to four NIBE HTS 40 humidity/temperature sensors (F-series heat pumps and VVM indoor
units that support HTS 40). The heat pump then gets room temperature, relative humidity and dew point
from any ESPHome sensor, for example a Home Assistant entity. It uses the values for:

* the room temperature of the climate systems the HTS is assigned to,
* "limit RH in the room" for heating and cooling,
* "prevent condensation" in cooling. The minimum cooling supply temperature becomes dew point + 2 K.

Do not enable this if a real HTS 40 with the same unit number (DIP switch) is connected.

```yaml
nibegw:
  # ...
  hts40:
    - unit: 1                    # 1-4, bus address 0x90-0x93
      temperature: room_temperature
      humidity: room_humidity
      pressure: air_pressure     # optional, hPa (500-1150)

sensor:
  - platform: homeassistant
    id: room_temperature
    entity_id: sensor.living_room_temperature
  - platform: homeassistant
    id: room_humidity
    entity_id: sensor.living_room_humidity
```

On the heat pump, activate "HTS humidity sensor" 1-4 in menu 5.2.4 (accessories). You can also run the accessory
search in the start guide (menu 5.7), which finds it automatically. Then pick which HTS serves each climate system
in menu 5.3.16. The menus and the use of room temperature, humidity and dew point depend on the heat pump model.

Notes:

* Temperatures outside 0.1-59.9 °C and missing sensor values (`NaN`) are sent as "no reading". The heat pump raises
  a humidity sensor alarm after about 60 consecutive invalid humidity readings.
* The heat pump smooths the values over roughly the last 20 polls.
* If the ESPHome device stops answering, the heat pump raises "Com. flt accessory HTS x", just like with a real sensor.
* ESPHome only republishes Home Assistant sensors when they change, and the last value is sent until then. If the
  source can freeze, consider a `timeout` filter so a stale humidity does not keep feeding the dew point calculation.

## Parsing

Currently no actual parsing of the payload is performed on the ESPHome device, this must be handled by external application.

* [Home Assistant](https://www.home-assistant.io/integrations/nibe_heatpump)
* [OpenHab](https://www.openhab.org/addons/bindings/nibeheatpump)
* [Nibe MQTT](https://github.com/yozik04/nibe-mqtt)
* [nibepi](https://github.com/anerdins/nibepi)

## Original source of NibeGW

This components is based on the NibeGW code for arduino from [OpenHAB Nibe Addon](https://www.openhab.org/addons/bindings/nibeheatpump/#prerequisites) ([src](https://github.com/openhab/openhab-addons/tree/main/bundles/org.openhab.binding.nibeheatpump/contrib/NibeGW/Arduino/NibeGW))
