#pragma once
#include <stdint.h>

enum class ConnectivityState { Starting, Online, WifiLost, ExternalLost };

// Transport inicia una consulta UDP y devuelve 0 (pendiente), 1 (éxito) o -1.
// Toda espera se expresa en millis(), sin esperar dentro de process().
template <typename Transport>
class ConnectivityMonitor {
 public:
  static constexpr uint32_t STARTUP_GRACE_MS = 30000;
  static constexpr uint32_t WIFI_CONFIRM_MS = 3000;
  static constexpr uint32_t PROBE_INTERVAL_MS = 15000;
  static constexpr uint32_t RECOVERY_INTERVAL_MS = 5000;
  static constexpr uint32_t PROBE_TIMEOUT_MS = 1200;

  explicit ConnectivityMonitor(Transport &transport) : transport_(transport) {}
  ConnectivityState state() const { return state_; }
  bool alarm() const {
    return state_ == ConnectivityState::WifiLost || state_ == ConnectivityState::ExternalLost;
  }

  void externalSuccess(uint32_t now) {
    if (!enabled_ || !wifi_) return;
    transport_.cancel();
    pending_ = false;
    record(true, now);
  }

  void process(uint32_t now, bool enabled, bool wifi) {
    if (!enabled) {
      transport_.cancel();
      enabled_ = pending_ = wifi_ = missingWifi_ = sampled_ = false;
      failures_ = successes_ = 0;
      state_ = ConnectivityState::Starting;
      return;
    }
    if (!enabled_) { enabled_ = true; started_ = now; }
    wifi_ = wifi;
    if (!wifi) {
      transport_.cancel();
      pending_ = sampled_ = false;
      failures_ = successes_ = 0;
      if (!missingWifi_) { missingWifi_ = true; wifiLostAt_ = now; }
      if (now - started_ >= STARTUP_GRACE_MS && now - wifiLostAt_ >= WIFI_CONFIRM_MS)
        state_ = ConnectivityState::WifiLost;
      return;
    }
    missingWifi_ = false;
    if (pending_) {
      const int result = transport_.poll();
      if (result > 0) { externalSuccess(now); return; }
      if (result < 0 || now - sentAt_ >= PROBE_TIMEOUT_MS) {
        transport_.cancel();
        pending_ = false;
        if (destination_ == 0) {
          destination_ = 1;
          start(now);
        } else {
          record(false, now);
        }
      }
      return;
    }
    const uint32_t interval = alarm() ? RECOVERY_INTERVAL_MS : PROBE_INTERVAL_MS;
    if (!sampled_ || now - lastSample_ >= interval) {
      destination_ = 0;
      start(now);
    }
  }

 private:
  void start(uint32_t now) {
    // Un error local de envío sigue el mismo plazo que un timeout remoto.
    transport_.begin(destination_);
    pending_ = true;
    sentAt_ = now;
  }
  void record(bool success, uint32_t now) {
    pending_ = false;
    transport_.cancel();
    sampled_ = true;
    lastSample_ = now;
    if (success) {
      failures_ = 0;
      if (successes_ < 2) ++successes_;
      if (successes_ >= 2) state_ = ConnectivityState::Online;
    } else {
      successes_ = 0;
      if (failures_ < 3) ++failures_;
      if (failures_ >= 3 && now - started_ >= STARTUP_GRACE_MS)
        state_ = ConnectivityState::ExternalLost;
    }
  }
  Transport &transport_;
  uint32_t started_ = 0, wifiLostAt_ = 0, sentAt_ = 0, lastSample_ = 0;
  uint8_t failures_ = 0, successes_ = 0, destination_ = 0;
  bool enabled_ = false, wifi_ = false, missingWifi_ = false;
  bool pending_ = false, sampled_ = false;
  ConnectivityState state_ = ConnectivityState::Starting;
};
