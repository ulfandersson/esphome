#include "gree.h"
#include <algorithm>
#include "esphome/components/remote_base/remote_base.h"

namespace esphome::gree {

ESPHOME_LOG_TAG(TAG, "gree.climate");

static uint8_t yag1fb3_fan_speed(climate::ClimateFanMode fan_mode) {
  if (fan_mode == climate::CLIMATE_FAN_QUIET)
    return 1;
  if (fan_mode == climate::CLIMATE_FAN_LOW)
    return 2;
  if (fan_mode == climate::CLIMATE_FAN_MEDIUM)
    return 3;
  if (fan_mode == climate::CLIMATE_FAN_MIDDLE)
    return 4;
  if (fan_mode == climate::CLIMATE_FAN_HIGH)
    return 5;
  return 0;
}

static climate::ClimateFanMode yag1fb3_fan_mode(uint8_t step) {
  if (step == 1)
    return climate::CLIMATE_FAN_QUIET;
  if (step == 2)
    return climate::CLIMATE_FAN_LOW;
  if (step == 3)
    return climate::CLIMATE_FAN_MEDIUM;
  if (step == 4)
    return climate::CLIMATE_FAN_MIDDLE;
  if (step == 5)
    return climate::CLIMATE_FAN_HIGH;
  return climate::CLIMATE_FAN_AUTO;
}

climate::ClimateTraits GreeClimate::traits() {
  auto t = climate_ir::ClimateIR::traits();

  if (this->model_ == GREE_YAG1FB3) {
    t.set_supported_presets({climate::CLIMATE_PRESET_NONE, climate::CLIMATE_PRESET_ECO});
  }
  return t;
}

void GreeClimate::set_model(Model model) {
  if (model == GREE_YAN) {
    // YAN only has a vertical vane; the horizontal swing IR bytes are not defined for this model.
    this->swing_modes_.erase(climate::CLIMATE_SWING_HORIZONTAL);
    this->swing_modes_.erase(climate::CLIMATE_SWING_BOTH);
  }
  if (model == GREE_YX1FF) {
    this->fan_modes_.insert(climate::CLIMATE_FAN_QUIET);   // YX1FF 4 speed
    this->presets_.insert(climate::CLIMATE_PRESET_NONE);   // YX1FF sleep mode
    this->presets_.insert(climate::CLIMATE_PRESET_SLEEP);  // YX1FF sleep mode
  }
  if (model == GREE_YAG1FB3) {
    this->minimum_temperature_ = GREE_LOW_TEMP_MIN;
    this->fan_modes_.insert(climate::CLIMATE_FAN_QUIET);
    this->fan_modes_.insert(climate::CLIMATE_FAN_MIDDLE);
  }

  this->model_ = model;
}

void GreeClimate::set_mode_bit(uint8_t bit_mask, bool enabled) {
  if (enabled) {
    this->mode_bits_ |= bit_mask;
  } else {
    this->mode_bits_ &= ~bit_mask;
  }
  this->transmit_state();
}

void GreeClimate::transmit_state() {
  uint8_t remote_state[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00};
  const Model model = this->model_;

  remote_state[0] = this->fan_speed_() | this->operation_mode_();
  remote_state[1] = this->temperature_();

  if (model == GREE_YAG1FB3) {
    // Replicate original remote behaviour - fan mode stuck at LOW when dehumidifying
    if (this->mode == climate::CLIMATE_MODE_DRY) {
      remote_state[0] = GREE_FAN_1 | this->operation_mode_();
    }
  }

  if (model == GREE_YX1FF || model == GREE_YAG) {
    remote_state[2] = 0x60;
  }

  if (model != GREE_GENERIC) {
    remote_state[3] = 0x50;  // bits 4..7 always 0101
  }

  if (model == GREE_YAN || model == GREE_YX1FF || model == GREE_YAG || model == GREE_YAG1FB3) {
    remote_state[4] = this->get_vertical_swing();
  }

  if (model == GREE_YAG || model == GREE_YAG1FB3) {
    if (this->get_vertical_swing() == GREE_VDIR_SWING || this->get_horizontal_swing() == GREE_HDIR_SWING) {
      remote_state[0] |= (1 << 6);
    }
  }

  if (model == GREE_YAC || model == GREE_YAG || model == GREE_YAG1FB3) {
    remote_state[4] |= (this->get_horizontal_swing() << 4);
  }

  if (model == GREE_YAG) {
    remote_state[5] = 0x40;
  } else if (model == GREE_YAG1FB3) {
    // Unknown
    remote_state[5] = 0x80;
    // WiFi on
    remote_state[5] |= 0x40;
  }

  if (model == GREE_YAA || model == GREE_YAC || model == GREE_YAC1FB9) {
    remote_state[6] = 0x20;  // YAA1FB, FAA1FB1, YB1F2 bits 4..7 always 0010

    if (this->get_vertical_swing() == GREE_VDIR_SWING) {
      remote_state[0] |= (1 << 6);  // Enable swing by setting bit 6
    } else if (this->get_vertical_swing() != GREE_VDIR_AUTO) {
      remote_state[5] = this->get_vertical_swing();
    }
  }

  if (model == GREE_YAN || model == GREE_YAA || model == GREE_YAC || model == GREE_YAC1FB9 || model == GREE_YAG1FB3) {
    // Merge the mode bits into remote_state[2]
    // Clear the mode bits (bits 4-7) and OR in the current mode_bits_
    remote_state[2] = (remote_state[2] & 0x0F) | (this->mode_bits_ & 0xF0);
  }

  if (model == GREE_YX1FF) {
    if (this->fan_speed_() == GREE_FAN_TURBO) {
      remote_state[2] |= GREE_FAN_TURBO_BIT;
    }

    if (this->preset_() == GREE_PRESET_SLEEP) {
      remote_state[0] |= GREE_PRESET_SLEEP_BIT;
    }
  }

  // Calculate the checksum
  if (model == GREE_YAN || model == GREE_YX1FF) {
    remote_state[7] = ((remote_state[0] << 4) + (remote_state[1] << 4) + 0xC0);
  } else {
    remote_state[7] = this->calculate_checksum_(remote_state);
  }
  if (model == GREE_YAG1FB3) {
    if (this->preset.value() == climate::CLIMATE_PRESET_ECO && this->mode == climate::CLIMATE_MODE_COOL) {
      remote_state[7] |= 0x04;
    }
  }

  auto transmit = this->transmitter_->transmit();
  auto *data = transmit.get_data();
  data->set_carrier_frequency(GREE_IR_FREQUENCY);

  this->encodeData_(data, remote_state);

  if (model == GREE_YAG1FB3) {
    data->space(GREE_INTER_BURST_SPACE);

    // Burst 2 - index 0,1,2 remains unchanged
    remote_state[3] = 0x70 | (this->mode_bits_ & 0x01);
    remote_state[4] = this->quiet_bits_;
    remote_state[5] = 0x00;

    const uint8_t fan_value_b2 = (this->mode == climate::CLIMATE_MODE_DRY)
                                     ? 1
                                     : yag1fb3_fan_speed(this->fan_mode.value_or(climate::CLIMATE_FAN_AUTO));

    remote_state[6] = (fan_value_b2 << 4);
    remote_state[7] = this->calculate_checksum_(remote_state);
    this->encodeData_(data, remote_state);

    data->space(GREE_INTER_BURST_SPACE);

    // Burst 3
    remote_state[0] = 0x00;
    remote_state[1] = 0x00;
    int temp_int = static_cast<int>(this->target_temperature);
    if (temp_int < GREE_TEMP_MIN) {
      if (temp_int >= GREE_LOW_TEMP_MIN) {
        remote_state[2] = 0x80 - ((GREE_TEMP_MIN - 1 - temp_int) << 4);
      }
    } else {
      remote_state[2] = 0x00;
    }
    remote_state[3] = 0xA0;
    remote_state[4] = 0x00;
    remote_state[5] = 0x00;
    remote_state[6] = 0x00;
    remote_state[7] = 0xA0;
    this->encodeData_(data, remote_state);
  }

  data->space(0);

  transmit.perform();
}

void GreeClimate::encodeData_(remote_base::RemoteTransmitData *data, uint8_t *remote_state) {
  const Model model = this->model_;

  data->mark(GREE_HEADER_MARK);
  if (model == GREE_YAC1FB9 || model == GREE_YAG1FB3) {
    data->space(GREE_YAC1FB9_HEADER_SPACE);
  } else {
    data->space(GREE_HEADER_SPACE);
  }

  for (int i = 0; i < 4; i++) {
    for (uint8_t mask = 1; mask > 0; mask <<= 1) {  // iterate through bit mask
      data->mark(GREE_BIT_MARK);
      bool bit = remote_state[i] & mask;
      data->space(bit ? GREE_ONE_SPACE : GREE_ZERO_SPACE);
    }
  }

  data->mark(GREE_BIT_MARK);
  data->space(GREE_ZERO_SPACE);
  data->mark(GREE_BIT_MARK);
  data->space(GREE_ONE_SPACE);
  data->mark(GREE_BIT_MARK);
  data->space(GREE_ZERO_SPACE);

  data->mark(GREE_BIT_MARK);
  if (model == GREE_YAC1FB9 || model == GREE_YAG1FB3) {
    data->space(GREE_YAC1FB9_MESSAGE_SPACE);
  } else {
    data->space(GREE_MESSAGE_SPACE);
  }

  for (int i = 4; i < 8; i++) {
    for (uint8_t mask = 1; mask > 0; mask <<= 1) {  // iterate through bit mask
      data->mark(GREE_BIT_MARK);
      bool bit = remote_state[i] & mask;
      data->space(bit ? GREE_ONE_SPACE : GREE_ZERO_SPACE);
    }
  }

  data->mark(GREE_BIT_MARK);
}

uint8_t GreeClimate::operation_mode_() {
  uint8_t operating_mode = GREE_MODE_ON;

  switch (this->mode) {
    case climate::CLIMATE_MODE_COOL:
      operating_mode |= GREE_MODE_COOL;
      break;
    case climate::CLIMATE_MODE_DRY:
      operating_mode |= GREE_MODE_DRY;
      break;
    case climate::CLIMATE_MODE_HEAT:
      operating_mode |= GREE_MODE_HEAT;
      break;
    case climate::CLIMATE_MODE_HEAT_COOL:
      operating_mode |= GREE_MODE_AUTO;
      break;
    case climate::CLIMATE_MODE_FAN_ONLY:
      operating_mode |= GREE_MODE_FAN;
      break;
    case climate::CLIMATE_MODE_OFF:
    default:
      operating_mode = GREE_MODE_OFF;
      break;
  }

  return operating_mode;
}

uint8_t GreeClimate::fan_speed_() {
  if (this->model_ == GREE_YAG1FB3) {
    return std::min<uint8_t>(yag1fb3_fan_speed(this->fan_mode.value_or(climate::CLIMATE_FAN_AUTO)), 3) << 4;
  }

  // YX1FF has 4 fan speeds -- we treat low as quiet and turbo as high
  if (this->model_ == GREE_YX1FF) {
    switch (this->fan_mode.value_or(climate::CLIMATE_FAN_ON)) {
      case climate::CLIMATE_FAN_QUIET:
        return GREE_FAN_1;
      case climate::CLIMATE_FAN_LOW:
        return GREE_FAN_2;
      case climate::CLIMATE_FAN_MEDIUM:
        return GREE_FAN_3;
      case climate::CLIMATE_FAN_HIGH:
        return GREE_FAN_TURBO;
      case climate::CLIMATE_FAN_AUTO:
      default:
        return GREE_FAN_AUTO;
    }
  }

  switch (this->fan_mode.value_or(climate::CLIMATE_FAN_ON)) {
    case climate::CLIMATE_FAN_LOW:
      return GREE_FAN_1;
    case climate::CLIMATE_FAN_MEDIUM:
      return GREE_FAN_2;
    case climate::CLIMATE_FAN_HIGH:
      return GREE_FAN_3;
    case climate::CLIMATE_FAN_AUTO:
    default:
      return GREE_FAN_AUTO;
  }
}

void GreeClimate::set_horizontal_swing(uint8_t horizontal_swing) {
  this->gree_horizontal_swing_ = horizontal_swing;
  this->sync_swing_mode();
  this->transmit_state();
}

void GreeClimate::set_vertical_swing(uint8_t vertical_swing) {
  this->gree_vertical_swing_ = vertical_swing;
  this->sync_swing_mode();
  this->transmit_state();
}

void GreeClimate::sync_swing_mode() {
  bool horizontal_auto = this->gree_horizontal_swing_ == 1;
  bool vertical_auto = this->gree_vertical_swing_ == 1;

  if (horizontal_auto && vertical_auto) {
    this->swing_mode = climate::CLIMATE_SWING_BOTH;
  } else if (horizontal_auto) {
    this->swing_mode = climate::CLIMATE_SWING_HORIZONTAL;
  } else if (vertical_auto) {
    this->swing_mode = climate::CLIMATE_SWING_VERTICAL;
  } else {
    this->swing_mode = climate::CLIMATE_SWING_OFF;
  }
  this->publish_state();
}

uint8_t GreeClimate::get_horizontal_swing() {
  switch (this->swing_mode) {
    case climate::CLIMATE_SWING_HORIZONTAL:
    case climate::CLIMATE_SWING_BOTH:
      return GREE_HDIR_SWING;
    default:
      return this->gree_horizontal_swing_;
  }
}

uint8_t GreeClimate::get_vertical_swing() {
  switch (this->swing_mode) {
    case climate::CLIMATE_SWING_VERTICAL:
    case climate::CLIMATE_SWING_BOTH:
      return GREE_VDIR_SWING;
    default:
      return this->gree_vertical_swing_;
  }
}

uint8_t GreeClimate::calculate_checksum_(const uint8_t *remote_state) const {
  uint8_t sum = (remote_state[0] & 0x0F) + (remote_state[1] & 0x0F) + (remote_state[2] & 0x0F) +
                (remote_state[3] & 0x0F) + ((remote_state[4] & 0xF0) >> 4) + ((remote_state[5] & 0xF0) >> 4) +
                ((remote_state[6] & 0xF0) >> 4) + 0x0A;
  return (sum & 0x0F) << 4;
}

uint8_t GreeClimate::temperature_() {
  return (uint8_t) roundf(clamp<float>(this->target_temperature, GREE_TEMP_MIN, GREE_TEMP_MAX)) - GREE_TEMP_MIN;
}

uint8_t GreeClimate::preset_() {
  // YX1FF has sleep preset
  if (this->model_ == GREE_YX1FF) {
    switch (this->preset.value_or(climate::CLIMATE_PRESET_NONE)) {
      case climate::CLIMATE_PRESET_NONE:
        return GREE_PRESET_NONE;
      case climate::CLIMATE_PRESET_SLEEP:
        return GREE_PRESET_SLEEP;
      default:
        return GREE_PRESET_NONE;
    }
  }

  return GREE_PRESET_NONE;
}

}  // namespace esphome::gree
