#pragma once

#include <string>
#include <vector>

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/light/light_output.h"
#include "esphome/components/number/number.h"
#include "esphome/components/select/select.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/uart/uart.h"
#include "esphome/core/component.h"
#include "esphome/core/optional.h"

namespace esphome::philips_sread {

enum class LightKind : uint8_t { MAIN = 0, AMBIENT = 1 };
enum class SwitchKind : uint8_t { EYECARE = 0, NIGHT_LIGHT = 1, REMINDER = 2 };

/// Takes the place of Xiaomi's miIO firmware on the lamp's Wi-Fi module.
///
/// The lamp MCU is the master of the serial link: it sends `get_down` over and over, and this side
/// may only hand over a command as the answer to that. The MCU then returns `result ...` or
/// `error ...`, and reports changes made on its touch keys with `props <name> <value> ...`.
/// Every line in both directions ends in \r.
class PhilipsSread : public PollingComponent, public uart::UARTDevice {
 public:
  void loop() override;
  void update() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  /// Queue any lamp command, e.g. `set_bright 50` or `get_prop "power"`. The answer shows up in the
  /// log and in the last_message text sensor.
  void send_raw(const std::string &command);

  void write_light(LightKind kind, bool on, int percent);
  void write_switch(SwitchKind kind, bool on);
  void write_scene(int number);
  void write_delay_off(int minutes);

  void set_model(const char *model) { this->model_ = model; }
  void set_light(LightKind kind, light::LightState *state) { this->lights_[(int) kind].state = state; }
  void set_switch(SwitchKind kind, switch_::Switch *sw) { this->switches_[(int) kind] = sw; }
  void set_scene_select(select::Select *select) { this->scene_select_ = select; }
  void set_delay_off_number(number::Number *number) { this->delay_off_number_ = number; }
  void set_model_text_sensor(text_sensor::TextSensor *sensor) { this->model_text_sensor_ = sensor; }
  void set_mcu_version_text_sensor(text_sensor::TextSensor *sensor) { this->mcu_version_text_sensor_ = sensor; }
  void set_last_message_text_sensor(text_sensor::TextSensor *sensor) { this->last_message_text_sensor_ = sensor; }
  void set_lamp_link_binary_sensor(binary_sensor::BinarySensor *sensor) { this->lamp_link_binary_sensor_ = sensor; }

 protected:
  enum class CommandType : uint8_t {
    SET,     // changes the lamp; reports are ignored until it is done
    STATUS,  // our own get_prop
    RAW,     // typed in by the user
    NOTICE,  // MIIO_* notices, which the MCU does not answer
  };
  struct Command {
    CommandType type;
    std::string method;
    std::string args;
  };
  struct LightChannel {
    light::LightState *state{nullptr};
    // What the lamp has, or will have once the queued commands are through. For the ambient light this
    // is the lamp's stored setting: it keeps reporting "on" while the whole lamp is off.
    optional<bool> on;
    optional<int> percent;
  };

  /// How to ask for the lamp's state. Which ones its MCU understands is not documented, so a form
  /// that fails makes way for the next one.
  enum class StatusForm : uint8_t { COMMAS = 0, SPACES = 1, ONE_BY_ONE = 2 };

  void queue_(CommandType type, const char *method, std::string args = "");
  bool set_pending_() const;
  void send_line_(const std::string &line);
  void answer_get_down_();
  void finish_command_();
  void queue_status_();
  void status_failed_();
  void next_single_status_();
  int update_long_timer_(int lamp_minutes);
  void handle_line_(const std::string &raw_line);
  void handle_result_(const std::string &args);
  void handle_props_(const std::string &args);
  void apply_prop_(const std::string &name, const std::string &value);
  bool is_lit_(LightKind kind) const;
  void publish_lights_();
  void publish_message_(const std::string &line);
  void set_link_(bool up);

  std::string rx_line_;
  bool rx_overflow_{false};
  uint32_t rx_bytes_{0};
  uint32_t silence_reported_at_{0};
  std::vector<Command> queue_list_;
  optional<Command> in_flight_;
  uint32_t in_flight_since_{0};
  uint32_t last_rx_{0};
  bool link_up_{false};
  bool synced_{false};
  const char *network_state_{nullptr};
  std::string last_status_;
  std::string last_message_;
  StatusForm status_form_{StatusForm::COMMAS};
  uint8_t status_index_{0};

  std::string model_;
  LightChannel lights_[2];
  switch_::Switch *switches_[3]{};
  select::Select *scene_select_{nullptr};
  number::Number *delay_off_number_{nullptr};
  int long_timer_minutes_{0};  // 0 while the lamp's own timer is enough
  uint32_t long_timer_since_{0};
  text_sensor::TextSensor *model_text_sensor_{nullptr};
  text_sensor::TextSensor *mcu_version_text_sensor_{nullptr};
  text_sensor::TextSensor *last_message_text_sensor_{nullptr};
  binary_sensor::BinarySensor *lamp_link_binary_sensor_{nullptr};
};

class SreadLight : public light::LightOutput {
 public:
  SreadLight(PhilipsSread *hub, LightKind kind) : hub_(hub), kind_(kind) {}
  light::LightTraits get_traits() override {
    auto traits = light::LightTraits();
    traits.set_supported_color_modes({light::ColorMode::BRIGHTNESS});
    return traits;
  }
  void setup_state(light::LightState *state) override { this->hub_->set_light(this->kind_, state); }
  void write_state(light::LightState *state) override;

 protected:
  PhilipsSread *hub_;
  LightKind kind_;
  bool started_{false};
};

class SreadSwitch : public switch_::Switch {
 public:
  SreadSwitch(PhilipsSread *hub, SwitchKind kind) : hub_(hub), kind_(kind) {}

 protected:
  void write_state(bool state) override {
    this->hub_->write_switch(this->kind_, state);
    this->publish_state(state);
  }
  PhilipsSread *hub_;
  SwitchKind kind_;
};

class SreadSceneSelect : public select::Select {
 public:
  explicit SreadSceneSelect(PhilipsSread *hub) : hub_(hub) {}

 protected:
  void control(size_t index) override {
    this->hub_->write_scene((int) index + 1);
    this->publish_state(index);
  }
  PhilipsSread *hub_;
};

class SreadDelayOffNumber : public number::Number {
 public:
  explicit SreadDelayOffNumber(PhilipsSread *hub) : hub_(hub) {}

 protected:
  void control(float value) override {
    this->hub_->write_delay_off((int) value);
    this->publish_state(value);
  }
  PhilipsSread *hub_;
};

}  // namespace esphome::philips_sread
