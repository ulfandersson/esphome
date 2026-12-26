#include "horizontal_swing_select.h"

namespace esphome::gree {

ESPHOME_LOG_TAG(TAG, "gree.horizontal_swing");

void GreeHorizontalSwingSelect::setup() {
  this->parent_->add_on_state_callback([this](climate::Climate &device) {
    uint8_t new_state = this->parent_->get_horizontal_swing();
    const auto active = this->active_index();

    if (!active.has_value() || new_state != *active) {
      ESP_LOGI(TAG, "New state: %i", new_state);
      this->publish_state(new_state);
    }
  });
}
void GreeHorizontalSwingSelect::control(size_t index) {
  this->publish_state(index);
  this->parent_->set_horizontal_swing(index);
}

}  // namespace esphome::gree
