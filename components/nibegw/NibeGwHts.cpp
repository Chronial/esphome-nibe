#include "esphome/core/log.h"

#include <cmath>

#include "NibeGwHts.h"
#include "NibeGwComponent.h"
#include "NibeGw.h"

namespace esphome {
namespace nibegw {

static const char *const TAG = "nibegw.hts";

/* Raw value the heat pump treats as "no reading" (also its power-on default). */
static const uint16_t HTS_RAW_INVALID = 0xFFFE;

/*
 * Pressure calibration coefficients sent in the 0x91 reply (MPL115A2 format):
 *   Pcomp = a0 + (b1 + c12 * Tadc) * Padc + b2 * Tadc,  P[kPa] = Pcomp * 65 / 1023 + 50
 * with a0 = raw/8, b1 = raw/8192, b2 = raw/16384, c12 = raw/2^24, Padc/Tadc = 10 bit (word >> 6).
 * Chosen so that Pcomp = -1023 + 2 * (Padc + Tadc / 1024):
 *  - Padc = Tadc = 0 gives P < 10 kPa, which the heat pump reports as invalid,
 *  - a0 is non-zero, so the heat pump switches to the short 0x92 poll after the first 0x91 reply.
 * The coefficients are fixed, so pressure updates work through Padc/Tadc in both replies.
 */
static const int16_t HTS_COEF_A0 = -8184;  // -1023.0
static const int16_t HTS_COEF_B1 = 16384;  // 2.0
static const int16_t HTS_COEF_B2 = 32;     // 1/512
static const int16_t HTS_COEF_C12 = 0;

/*
 * The heat pump converts every value to 0.1 units by truncation (not rounding), so the encoders
 * aim slightly above the wanted 0.1 step and round the raw value up.
 */
static const float TRUNCATION_MARGIN = 0.004f;

/*
 * The heat pump reads exactly len+4 bytes of a reply but collapses any "5C 5C" pair when verifying the
 * checksum, so a reply must never contain two adjacent 0x5C bytes (single ones are fine). The two lowest
 * bits of the SHT2x words are status bits the heat pump masks off, so a 0x5C low byte is sent as 0x5D.
 * The ADC words only use the upper 10 bits, so their low byte is never 0x5C.
 */
static uint16_t avoid_escape_byte(uint16_t sht_raw) {
  if ((sht_raw & 0xff) == STARTBYTE_MASTER)
    sht_raw |= 1;
  return sht_raw;
}

uint16_t NibeGwHts::encode_temperature(float celsius) {
  /* SHT2x: T = -46.85 + 175.72 * raw / 65536, two status bits masked. Valid range 0.1 .. 59.9 C. */
  if (std::isnan(celsius))
    return HTS_RAW_INVALID;
  float tenths = roundf(celsius * 10.0f);
  if (tenths < 1.0f || tenths > 599.0f)
    return HTS_RAW_INVALID;
  float raw = (tenths / 10.0f + TRUNCATION_MARGIN + 46.85f) * 65536.0f / 175.72f;
  uint32_t value = (uint32_t) ceilf(raw / 4.0f) * 4;
  return (uint16_t) std::min<uint32_t>(value, 0xFFFC);
}

uint16_t NibeGwHts::encode_humidity(float percent) {
  /* SHT2x: RH = -6 + 125 * raw / 65536, two status bits masked. Valid range 0.1 .. 100.1 %RH. */
  if (std::isnan(percent))
    return HTS_RAW_INVALID;
  float tenths = roundf(percent * 10.0f);
  tenths = std::max(1.0f, std::min(1000.0f, tenths));
  float raw = (tenths / 10.0f + TRUNCATION_MARGIN + 6.0f) * 65536.0f / 125.0f;
  uint32_t value = (uint32_t) ceilf(raw / 4.0f) * 4;
  return (uint16_t) std::min<uint32_t>(value, 0xFFFC);
}

void NibeGwHts::encode_pressure(float hpa, uint16_t &p_adc, uint16_t &t_adc) {
  p_adc = 0;
  t_adc = 0;
  if (std::isnan(hpa))
    return;

  /* Heat pump stores 0.1 kPa (= 1 hPa). Encodable range with the fixed coefficients: 500 .. 1150 hPa. */
  float hpa_int = std::max(500.0f, std::min(1150.0f, roundf(hpa)));
  float kpa = hpa_int / 10.0f + TRUNCATION_MARGIN;
  float pcomp = (kpa - 50.0f) * 1023.0f / 65.0f;
  float z = (pcomp + 1023.0f) / 2.0f; /* = Padc + Tadc / 1024 */

  uint32_t padc = (uint32_t) floorf(z);
  uint32_t tadc = (uint32_t) ceilf((z - padc) * 1024.0f);
  if (tadc >= 1024) {
    padc++;
    tadc = 0;
  }
  padc = std::min<uint32_t>(padc, 1023);

  p_adc = (uint16_t) (padc << 6);
  t_adc = (uint16_t) (tadc << 6);
}

float NibeGwHts::sensor_value_(sensor::Sensor *sensor) {
  if (sensor == nullptr || !sensor->has_state())
    return NAN;
  return sensor->state;
}

static void push_u16(std::vector<uint8_t> &data, uint16_t value) {
  data.push_back(value & 0xff);
  data.push_back((value >> 8) & 0xff);
}

std::vector<uint8_t> NibeGwHts::build_payload_(bool full) {
  uint16_t p_adc, t_adc;
  encode_pressure(this->sensor_value_(this->pressure_), p_adc, t_adc);

  std::vector<uint8_t> payload;
  push_u16(payload, avoid_escape_byte(encode_humidity(this->sensor_value_(this->humidity_))));
  push_u16(payload, avoid_escape_byte(encode_temperature(this->sensor_value_(this->temperature_))));
  push_u16(payload, p_adc);
  push_u16(payload, t_adc);
  if (full) {
    bool has_pressure = this->pressure_ != nullptr;
    push_u16(payload, has_pressure ? HTS_COEF_A0 : 0);
    push_u16(payload, has_pressure ? HTS_COEF_B1 : 0);
    push_u16(payload, has_pressure ? HTS_COEF_B2 : 0);
    push_u16(payload, has_pressure ? HTS_COEF_C12 : 0);
  }
  return payload;
}

void NibeGwHts::setup() {
  this->gw_->set_request(this->address_, HTS_DATA_FULL_TOKEN, [this] {
    auto payload = this->build_payload_(true);
    ESP_LOGD(TAG, "Responding to hts: 0x%x token: 0x%x", this->address_, HTS_DATA_FULL_TOKEN);
    return build_request_data(HTS_DATA_FULL_TOKEN, payload);
  });

  this->gw_->set_request(this->address_, HTS_DATA_TOKEN, [this] {
    auto payload = this->build_payload_(false);
    ESP_LOGD(TAG, "Responding to hts: 0x%x token: 0x%x", this->address_, HTS_DATA_TOKEN);
    return build_request_data(HTS_DATA_TOKEN, payload);
  });

  request_data_type version;
  push_u16(version, this->version_);
  this->gw_->set_request(this->address_, ACCESSORY_TOKEN, build_request_data(ACCESSORY_TOKEN, version));

  this->gw_->add_acknowledge(this->address_);
}

void NibeGwHts::dump_config() {
  ESP_LOGCONFIG(TAG, "NibeGw HTS40");
  ESP_LOGCONFIG(TAG, " Unit: %d", this->unit_);
  ESP_LOGCONFIG(TAG, " Address: 0x%x", this->address_);
  ESP_LOGCONFIG(TAG, " Version: 0x%04x", this->version_);
  LOG_SENSOR(" ", "Temperature", this->temperature_);
  LOG_SENSOR(" ", "Humidity", this->humidity_);
  LOG_SENSOR(" ", "Pressure", this->pressure_);
}

}  // namespace nibegw
}  // namespace esphome
