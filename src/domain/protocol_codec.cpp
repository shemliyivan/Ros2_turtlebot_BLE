#include "turtle_ble/domain/protocol_codec.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace turtle_ble::domain
{

std::string ProtocolCodec::sanitize_frame(std::string raw_packet)
{
  while (!raw_packet.empty() && (raw_packet.back() == '\n' || raw_packet.back() == '\r')) {
    raw_packet.pop_back();
  }
  return raw_packet;
}

std::optional<VelocityCommand> ProtocolCodec::decode_command(const std::string & frame)
{
  VelocityCommand cmd{};
  if (std::sscanf(frame.c_str(), "V:%lf;W:%lf", &cmd.linear_x, &cmd.angular_z) == 2) {
    return cmd;
  }
  return std::nullopt;
}

std::string ProtocolCodec::encode_feedback(const VelocityCommand & cmd)
{
  const MotionState state = KinematicsClassifier::classify(cmd);
  const std::string_view state_str = KinematicsClassifier::to_string(state);

  char buffer[64];
  std::snprintf(
    buffer, sizeof(buffer), "ACK:%.*s;V:%.2f;W:%.2f",
    static_cast<int>(state_str.size()), state_str.data(),
    cmd.linear_x, cmd.angular_z);

  return std::string(buffer);
}

uint8_t ProtocolCodec::normalize_battery_percent(float percentage, float voltage)
{
  constexpr float kMinLipoVoltage = 11.0f;  // 3S LiPo 0%
  constexpr float kMaxLipoVoltage = 12.6f;  // 3S LiPo 100%

  float pct = 0.0f;
  if (std::isfinite(percentage) && percentage > 0.0f) {
    pct = (percentage <= 1.0f) ? (percentage * 100.0f) : percentage;
  } else if (std::isfinite(voltage) && voltage > 1.0f) {
    pct = ((voltage - kMinLipoVoltage) / (kMaxLipoVoltage - kMinLipoVoltage)) * 100.0f;
  }

  pct = std::clamp(pct, 0.0f, 100.0f);
  return static_cast<uint8_t>(std::lround(pct));
}

}  // namespace turtle_ble::domain