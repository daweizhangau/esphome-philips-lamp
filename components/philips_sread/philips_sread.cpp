#include "philips_sread.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstring>

#include "esphome/components/network/util.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/core/util.h"

namespace esphome::philips_sread {

static const char *const TAG = "philips_sread";

static constexpr size_t MAX_LINE = 512;              // limit in Xiaomi's protocol document
static constexpr size_t MAX_QUEUE = 12;
static constexpr uint32_t RESULT_TIMEOUT_MS = 1000;  // likewise
static constexpr uint32_t LINK_TIMEOUT_MS = 5000;
static constexpr uint32_t SILENCE_REPORT_MS = 30000;
static constexpr int LAMP_MAX_MINUTES = 60;          // the lamp refuses a longer delay_off
static constexpr int RENEW_AT_MINUTES = 50;
static const char *const STATUS_PROPS[] = {"power",   "bright",    "notifystatus", "ambstatus", "ambvalue",
                                           "eyecare", "scene_num", "bls",          "dvalue"};
static constexpr size_t STATUS_PROP_COUNT = sizeof(STATUS_PROPS) / sizeof(STATUS_PROPS[0]);

static const char *const LIGHT_POWER_METHODS[] = {"set_power", "enable_amb"};
static const char *const LIGHT_BRIGHT_METHODS[] = {"set_bright", "set_amb_bright"};
static const char *const SWITCH_METHODS[] = {"set_eyecare", "enable_bl", "set_notifyuser"};

static std::string on_off(bool on) { return on ? "\"on\"" : "\"off\""; }

/// Split arguments on spaces and commas; double quotes group and are dropped.
static std::vector<std::string> split_args(const std::string &text) {
  std::vector<std::string> out;
  std::string current;
  bool quoted = false, started = false;
  for (char c : text) {
    if (c == '"') {
      quoted = !quoted;
      started = true;
    } else if (!quoted && (c == ' ' || c == ',')) {
      if (started)
        out.push_back(current);
      current.clear();
      started = false;
    } else {
      current.push_back(c);
      started = true;
    }
  }
  if (started)
    out.push_back(current);
  return out;
}

// ---- Commands from Home Assistant ----

void PhilipsSread::queue_(CommandType type, const char *method, std::string args) {
  if (type != CommandType::RAW) {
    // Only the newest value matters, e.g. while a brightness slider is dragged
    for (auto &command : this->queue_list_) {
      if (command.type == type && command.method == method) {
        command.args = std::move(args);
        return;
      }
    }
  }
  if (this->queue_list_.size() >= MAX_QUEUE) {
    ESP_LOGW(TAG, "Lamp is not taking commands, dropping %s", method);
    return;
  }
  this->queue_list_.push_back({type, method, std::move(args)});
}

void PhilipsSread::send_raw(const std::string &command) {
  std::string line;
  for (char c : command) {
    if (c >= ' ')
      line.push_back(c);
  }
  const size_t space = line.find(' ');
  const std::string method = line.substr(0, space);
  if (method.empty() || line.size() > MAX_LINE - 8) {
    ESP_LOGW(TAG, "Raw command is empty or too long");
    return;
  }
  if (method == "update_fw") {
    // Would leave the lamp MCU in its bootloader, waiting for an image nobody sends
    ESP_LOGW(TAG, "Refusing to send update_fw");
    return;
  }
  this->queue_(CommandType::RAW, method.c_str(), space == std::string::npos ? "" : line.substr(space + 1));
}

/// The ambient light only shines while the lamp itself is on.
bool PhilipsSread::is_lit_(LightKind kind) const {
  return this->lights_[(int) kind].on.value_or(false) && this->lights_[0].on.value_or(false);
}

void PhilipsSread::write_light(LightKind kind, bool on, int percent) {
  auto &light = this->lights_[(int) kind];
  // Turning on the ambient light makes the lamp MCU turn on the main light too; it can't run alone
  if (!light.on.has_value() || this->is_lit_(kind) != on) {
    this->queue_(CommandType::SET, LIGHT_POWER_METHODS[(int) kind], on_off(on));
    light.on = on;
  }
  if (on && light.percent != percent) {
    this->queue_(CommandType::SET, LIGHT_BRIGHT_METHODS[(int) kind], to_string(percent));
    light.percent = percent;
  }
}

void PhilipsSread::write_switch(SwitchKind kind, bool on) {
  this->queue_(CommandType::SET, SWITCH_METHODS[(int) kind], on_off(on));
}
void PhilipsSread::write_scene(int number) { this->queue_(CommandType::SET, "set_user_scene", to_string(number)); }
void PhilipsSread::write_delay_off(int minutes) {
  this->long_timer_minutes_ = minutes > LAMP_MAX_MINUTES ? minutes : 0;
  this->long_timer_since_ = millis();
  this->queue_(CommandType::SET, "delay_off", to_string(std::min(minutes, LAMP_MAX_MINUTES)));
}

/// Longer timers than the lamp allows: keep restarting the lamp's own timer until it can do the rest.
/// If this module stops, the lamp still turns itself off within an hour.
/// Takes the minutes left on the lamp's timer, returns the minutes left in total.
int PhilipsSread::update_long_timer_(int lamp_minutes) {
  if (this->long_timer_minutes_ == 0)
    return lamp_minutes;
  if (lamp_minutes == 0) {
    // The lamp drops its timer when it's turned off
    this->long_timer_minutes_ = 0;
    return 0;
  }
  const int left = this->long_timer_minutes_ - (int) ((millis() - this->long_timer_since_) / 60000);
  if (left <= LAMP_MAX_MINUTES) {
    this->long_timer_minutes_ = 0;
    if (lamp_minutes != left)
      this->queue_(CommandType::SET, "delay_off", to_string(std::max(left, 1)));
  } else if (lamp_minutes <= RENEW_AT_MINUTES) {
    this->queue_(CommandType::SET, "delay_off", to_string(LAMP_MAX_MINUTES));
  }
  return std::max(left, 1);
}

bool PhilipsSread::set_pending_() const {
  if (this->in_flight_.has_value() && this->in_flight_->type == CommandType::SET)
    return true;
  return std::any_of(this->queue_list_.begin(), this->queue_list_.end(),
                     [](const Command &command) { return command.type == CommandType::SET; });
}

// ---- Serial link ----

void PhilipsSread::update() {
  if (!this->link_up_)
    return;
  // Ask until answered: the first poll may have sat in the receive buffer during start-up, and the
  // lamp MCU no longer listens for the answer to that one
  if (this->model_text_sensor_ != nullptr && !this->model_text_sensor_->has_state())
    this->queue_(CommandType::NOTICE, "MIIO_model_req");
  if (this->mcu_version_text_sensor_ != nullptr && !this->mcu_version_text_sensor_->has_state())
    this->queue_(CommandType::NOTICE, "MIIO_mcu_version_req");
  if (this->in_flight_.has_value() && this->in_flight_->type == CommandType::STATUS)
    return;
  this->status_index_ = 0;
  this->queue_status_();
}

void PhilipsSread::queue_status_() {
  std::string args;
  if (this->status_form_ == StatusForm::ONE_BY_ONE) {
    args = std::string("\"") + STATUS_PROPS[this->status_index_] + "\"";
  } else {
    for (const char *prop : STATUS_PROPS) {
      if (!args.empty())
        args += this->status_form_ == StatusForm::SPACES ? ' ' : ',';
      args += std::string("\"") + prop + "\"";
    }
  }
  this->queue_(CommandType::STATUS, "get_prop", args);
}

/// Call after finish_command_().
void PhilipsSread::status_failed_() {
  if (this->status_form_ == StatusForm::ONE_BY_ONE) {
    this->next_single_status_();  // the lamp may just lack this one property
    return;
  }
  // Once a form has worked, a failure is a glitch
  if (this->synced_)
    return;
  this->status_form_ = (StatusForm) ((int) this->status_form_ + 1);
  ESP_LOGI(TAG, "Trying another way to ask for the status (%d)", (int) this->status_form_);
}

void PhilipsSread::next_single_status_() {
  if (++this->status_index_ < STATUS_PROP_COUNT) {
    this->queue_status_();
    return;
  }
  this->status_index_ = 0;
  if (this->set_pending_())
    return;
  if (this->lights_[0].on.has_value()) {
    this->synced_ = true;
    this->publish_lights_();
  } else {
    this->status_form_ = StatusForm::COMMAS;  // nothing worked, start over
  }
}

void PhilipsSread::loop() {
  uint8_t byte;
  while (this->available() && this->read_byte(&byte)) {
    this->rx_bytes_++;
    if (byte == '\r' || byte == '\n') {
      if (this->rx_overflow_) {
        ESP_LOGW(TAG, "Line from the lamp is too long, ignored: %.80s...", this->rx_line_.c_str());
      } else if (!this->rx_line_.empty()) {
        this->handle_line_(this->rx_line_);
      }
      this->rx_line_.clear();
      this->rx_overflow_ = false;
    } else if (this->rx_line_.size() >= MAX_LINE) {
      this->rx_overflow_ = true;
    } else if (byte >= ' ' && byte < 0x7F) {
      this->rx_line_.push_back((char) byte);
    }
  }

  const uint32_t now = millis();
  if (this->in_flight_.has_value() && now - this->in_flight_since_ > RESULT_TIMEOUT_MS) {
    ESP_LOGW(TAG, "No answer from the lamp to: %s %s", this->in_flight_->method.c_str(),
             this->in_flight_->args.c_str());
    const bool was_status = this->in_flight_->type == CommandType::STATUS;
    this->finish_command_();
    if (was_status)
      this->status_failed_();
  }
  if (this->link_up_ && now - this->last_rx_ > LINK_TIMEOUT_MS)
    this->set_link_(false);

  if (!this->link_up_ && now - this->silence_reported_at_ > SILENCE_REPORT_MS) {
    this->silence_reported_at_ = now;
    ESP_LOGW(TAG, "No get_down from the lamp MCU; %" PRIu32 " bytes received so far", this->rx_bytes_);
  }

  // The lamp may show this on its Wi-Fi light. "cloud" is its word for fully connected.
  const char *state = "offline";
  if (network::is_connected())
    state = remote_is_connected() ? "cloud" : "local";
  if (this->link_up_ && (this->network_state_ == nullptr || strcmp(state, this->network_state_) != 0)) {
    this->network_state_ = state;
    this->queue_(CommandType::NOTICE, "MIIO_net_change", state);
  }
}

void PhilipsSread::set_link_(bool up) {
  this->link_up_ = up;
  if (this->lamp_link_binary_sensor_ != nullptr)
    this->lamp_link_binary_sensor_->publish_state(up);
  if (!up) {
    ESP_LOGW(TAG, "Lamp MCU has gone quiet");
    // Don't replay old commands whenever it comes back
    this->queue_list_.clear();
    this->in_flight_.reset();
    return;
  }
  ESP_LOGI(TAG, "Lamp MCU is talking");
  this->network_state_ = nullptr;
  this->queue_(CommandType::NOTICE, "MIIO_model_req");
  this->queue_(CommandType::NOTICE, "MIIO_mcu_version_req");
  this->update();
}

void PhilipsSread::send_line_(const std::string &line) {
  this->write_str(line.c_str());
  this->write_byte('\r');
}

void PhilipsSread::answer_get_down_() {
  if (this->in_flight_.has_value()) {
    this->send_line_("error");  // still owes the result of the last command
    return;
  }
  if (this->queue_list_.empty()) {
    this->send_line_("down none");
    return;
  }
  Command command = std::move(this->queue_list_.front());
  this->queue_list_.erase(this->queue_list_.begin());
  std::string line = "down " + command.method;
  if (!command.args.empty())
    line += " " + command.args;
  this->send_line_(line);
  if (command.type != CommandType::STATUS)
    ESP_LOGD(TAG, "To lamp: %s", line.c_str());
  if (command.type != CommandType::NOTICE) {
    this->in_flight_ = std::move(command);
    this->in_flight_since_ = millis();
  }
}

void PhilipsSread::finish_command_() {
  const bool was_status = this->in_flight_.has_value() && this->in_flight_->type == CommandType::STATUS;
  this->in_flight_.reset();
  // A change can move other values too (a scene sets the brightness), and may have been refused
  if (!was_status && !this->set_pending_())
    this->update();
}

void PhilipsSread::handle_line_(const std::string &raw_line) {
  const size_t first = raw_line.find_first_not_of(' ');
  if (first == std::string::npos)
    return;
  const std::string line = raw_line.substr(first, raw_line.find_last_not_of(' ') - first + 1);
  this->last_rx_ = millis();
  // Only the poll proves that this is the lamp MCU, not noise
  if (!this->link_up_ && line == "get_down")
    this->set_link_(true);

  if (line == "get_down") {
    this->answer_get_down_();
    return;
  }

  const size_t space = line.find(' ');
  const std::string method = line.substr(0, space);
  const std::string args = space == std::string::npos ? "" : line.substr(space + 1);
  const bool is_status = this->in_flight_.has_value() && this->in_flight_->type == CommandType::STATUS;
  if (method != "result" || !is_status)
    ESP_LOGD(TAG, "From lamp: %s", line.c_str());

  // Answer first: the MCU waits for it
  if (method == "net") {
    this->send_line_(this->network_state_ != nullptr ? this->network_state_ : "offline");
  } else if (method == "model" && args.empty()) {
    this->send_line_(this->model_);
  } else if (method == "mac") {
    char mac[MAC_ADDRESS_BUFFER_SIZE];
    get_mac_address_into_buffer(mac);
    this->send_line_(mac);
  } else if (method == "result" || method == "error" || method == "props" || method == "event" || method == "log" ||
             method == "model" || method == "mcu_version" || method == "echo" || method == "reboot" ||
             method == "restore" || method == "factory" || method == "set_low_power") {
    this->send_line_("ok");
  } else {
    this->send_line_("error");
    if (line != this->last_message_)
      ESP_LOGW(TAG, "Unknown message from the lamp: %s", line.c_str());
    this->publish_message_(line);
    return;
  }

  if (method == "result") {
    this->handle_result_(args);
  } else if (method == "error") {
    ESP_LOGW(TAG, "Lamp refused %s: %s", this->in_flight_.has_value() ? this->in_flight_->method.c_str() : "?",
             args.c_str());
    this->publish_message_(line);
    this->finish_command_();
    if (is_status)
      this->status_failed_();
  } else if (method == "props") {
    this->handle_props_(args);
  } else if (method == "model" && !args.empty()) {
    this->model_ = args;
    if (this->model_text_sensor_ != nullptr)
      this->model_text_sensor_->publish_state(args);
  } else if (method == "mcu_version") {
    if (this->mcu_version_text_sensor_ != nullptr)
      this->mcu_version_text_sensor_->publish_state(args);
  } else if (method == "event" || method == "log" || method == "restore" || method == "factory" ||
             method == "reboot") {
    // reboot / restore / factory ask Xiaomi's firmware to restart, forget the Wi-Fi or enter its
    // factory test. Only noted here, so that a long key press can't take the lamp off the network.
    this->publish_message_(line);
  }
}

// ---- Reports from the lamp ----

void PhilipsSread::handle_result_(const std::string &args) {
  if (!this->in_flight_.has_value())
    return;
  const CommandType type = this->in_flight_->type;
  if (type == CommandType::RAW)
    this->publish_message_("result " + args);
  if (type != CommandType::STATUS) {
    this->finish_command_();
    return;
  }
  this->finish_command_();

  const auto values = split_args(args);
  if (this->status_form_ == StatusForm::ONE_BY_ONE) {
    if (values.size() == 1 && !this->set_pending_()) {
      ESP_LOGV(TAG, "Lamp status: %s = %s", STATUS_PROPS[this->status_index_], values[0].c_str());
      this->apply_prop_(STATUS_PROPS[this->status_index_], values[0]);
    }
    this->next_single_status_();
    return;
  }

  if (args != this->last_status_) {
    ESP_LOGD(TAG, "Lamp status: %s", args.c_str());
    this->last_status_ = args;
  }
  if (values.size() != STATUS_PROP_COUNT) {
    ESP_LOGW(TAG, "Expected %u status values, got %u: %s", (unsigned) STATUS_PROP_COUNT, (unsigned) values.size(),
             args.c_str());
    this->publish_message_("result " + args);
    this->status_failed_();
    return;
  }
  // Older than what the user has just asked for; another status follows
  if (this->set_pending_())
    return;
  for (size_t i = 0; i < STATUS_PROP_COUNT; i++)
    this->apply_prop_(STATUS_PROPS[i], values[i]);
  this->synced_ = true;
  this->publish_lights_();
}

void PhilipsSread::handle_props_(const std::string &args) {
  const auto values = split_args(args);
  if (this->set_pending_())
    return;
  for (size_t i = 0; i + 1 < values.size(); i += 2)
    this->apply_prop_(values[i], values[i + 1]);
  this->publish_lights_();
}

void PhilipsSread::apply_prop_(const std::string &name, const std::string &value) {
  const bool on = value == "on";
  const bool is_switch_value = on || value == "off";
  const optional<int> number = parse_number<int>(value);

  if (name == "power" || name == "ambstatus") {
    if (is_switch_value) {
      this->lights_[name == "power" ? 0 : 1].on = on;
      return;
    }
  } else if (name == "bright" || name == "ambvalue") {
    if (number.has_value()) {
      this->lights_[name == "bright" ? 0 : 1].percent = clamp(*number, 0, 100);
      return;
    }
  } else if (name == "eyecare" || name == "bls" || name == "notifystatus") {
    if (is_switch_value) {
      auto *sw = this->switches_[name == "eyecare" ? 0 : (name == "bls" ? 1 : 2)];
      if (sw != nullptr)
        sw->publish_state(on);
      return;
    }
  } else if (name == "scene_num") {
    if (number.has_value()) {
      auto *select = this->scene_select_;
      // 0 and unknown scenes leave the last choice showing
      if (select != nullptr && *number >= 1 && select->has_index(*number - 1) &&
          select->active_index() != optional<size_t>(*number - 1))
        select->publish_state((size_t) (*number - 1));
      return;
    }
  } else if (name == "dvalue") {
    if (number.has_value()) {
      const int minutes = this->update_long_timer_(*number);
      auto *delay = this->delay_off_number_;
      if (delay != nullptr && (!delay->has_state() || delay->state != minutes))
        delay->publish_state(minutes);
      return;
    }
  }
  ESP_LOGW(TAG, "Unknown property from the lamp: %s = %s", name.c_str(), value.c_str());
  this->publish_message_("props " + name + " " + value);
}

void PhilipsSread::publish_lights_() {
  for (LightKind kind : {LightKind::MAIN, LightKind::AMBIENT}) {
    auto &light = this->lights_[(int) kind];
    if (light.state == nullptr || !light.on.has_value() || !light.percent.has_value())
      continue;
    auto values = light.state->remote_values;
    values.set_color_mode(light::ColorMode::BRIGHTNESS);
    values.set_state(this->is_lit_(kind));
    // ESPHome shows an "on" light with zero brightness as off
    values.set_brightness(std::max(*light.percent, 1) / 100.0f);
    // Doesn't write back to the lamp. Skipped while a newer change is on its way out.
    light.state->set_external_state(values);
  }
}

void PhilipsSread::publish_message_(const std::string &line) {
  if (line == this->last_message_)
    return;
  this->last_message_ = line;
  if (this->last_message_text_sensor_ != nullptr)
    this->last_message_text_sensor_->publish_state(line.substr(0, 250));
}

void PhilipsSread::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Philips sread lamp:\n"
                "  Link to lamp MCU: %s\n"
                "  Model: %s",
                this->link_up_ ? "up" : "down", this->model_.c_str());
  LOG_UPDATE_INTERVAL(this);
  this->check_uart_settings(115200);
}

void SreadLight::write_state(light::LightState *state) {
  // The first write is ESPHome's own start-up state, "off". The lamp's real state is the one to keep.
  if (!this->started_) {
    this->started_ = true;
    return;
  }
  // The target, not the steps of a transition: every step would be a serial command
  const auto &values = state->remote_values;
  const int percent = std::max(1, (int) lroundf(values.get_brightness() * 100.0f));
  this->hub_->write_light(this->kind_, values.is_on(), percent);
}

}  // namespace esphome::philips_sread
