#pragma once

#include <cstdint>
#include <vector>

#include "esphome/core/component.h"
#include "esphome/components/sensor/sensor.h"

namespace esphome {
namespace nibegw {

class NibeGwComponent;

/**
 * Emulates a NIBE HTS 40 humidity/temperature sensor accessory (F-series / VVM).
 *
 * Bus address 0x90 + (unit - 1). Protocol (derived from VVM 310/500 firmware 9728R2):
 *   token 0xEE -> C0 EE 02 <version u16>                     (accessory discovery, any non-zero version)
 *   token 0x91 -> C0 91 10 <rh><t><p_adc><t_adc><a0><b1><b2><c12>   (all u16 LE)
 *   token 0x92 -> C0 92 08 <rh><t><p_adc><t_adc>
 * The heat pump requests 0x91 until it has received a non-zero a0 coefficient, then 0x92.
 * rh/t are Sensirion SHT2x raw values, pressure uses MPL115A2 style coefficients.
 */
class NibeGwHts : public Component {
 public:
  void setup() override;
  void dump_config() override;
  float get_setup_priority() const override {
    return setup_priority::DATA;
  }

  void set_gw(NibeGwComponent *gw) {
    this->gw_ = gw;
  }
  void set_unit(int unit) {
    this->unit_ = unit;
    this->address_ = HTS40_BASE_ADDRESS + unit - 1;
  }
  void set_temperature_sensor(sensor::Sensor *sensor) {
    this->temperature_ = sensor;
  }
  void set_humidity_sensor(sensor::Sensor *sensor) {
    this->humidity_ = sensor;
  }
  void set_pressure_sensor(sensor::Sensor *sensor) {
    this->pressure_ = sensor;
  }
  void set_version(uint16_t version) {
    this->version_ = version;
  }

  static constexpr int HTS40_BASE_ADDRESS = 0x90;

  /* Raw value encoders, exposed for testing */
  static uint16_t encode_temperature(float celsius);
  static uint16_t encode_humidity(float percent);
  static void encode_pressure(float hpa, uint16_t &p_adc, uint16_t &t_adc);

 protected:
  std::vector<uint8_t> build_payload_(bool full);
  float sensor_value_(sensor::Sensor *sensor);

  NibeGwComponent *gw_{nullptr};
  sensor::Sensor *temperature_{nullptr};
  sensor::Sensor *humidity_{nullptr};
  sensor::Sensor *pressure_{nullptr};
  int unit_{1};
  int address_{HTS40_BASE_ADDRESS};
  uint16_t version_{0x0100};
};

}  // namespace nibegw
}  // namespace esphome
