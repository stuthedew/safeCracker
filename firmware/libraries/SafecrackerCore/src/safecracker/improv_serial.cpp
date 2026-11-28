#include "safecracker/improv_serial.h"

#include <stdio.h>
#include <string.h>

#include <array>

#include "safecracker/assert.h"

namespace safecracker {

namespace {

constexpr size_t kPrefix = 7;  // "IMPROV" and the version byte

using Buffer = std::array<uint8_t, improv::RPC_RESPONSE_MAX_SIZE>;

uint8_t sum(const uint8_t* data, size_t len, uint8_t start) {
  SAFECRACKER_ASSERT(data != nullptr);
  uint8_t total = start;
  for (size_t i = 0; i < len; ++i) {
    total = static_cast<uint8_t>(total + data[i]);
  }
  return total;
}

size_t writeHeader(uint8_t* frame, improv::ImprovSerialType type,
                   size_t length) {
  SAFECRACKER_ASSERT(frame != nullptr);
  SAFECRACKER_ASSERT(length <= kImprovDataMax);  // the length is one byte
  static const uint8_t prefix[kPrefix] = {
      'I', 'M', 'P', 'R', 'O', 'V', improv::IMPROV_SERIAL_VERSION};
  (void)memcpy(frame, prefix, kPrefix);
  frame[kPrefix] = type;
  frame[kPrefix + 1] = static_cast<uint8_t>(length);
  return kImprovHeader;
}

}  // namespace

ImprovSerial::ImprovSerial(const Deps& deps, const DeviceInfo& info)
    : d_(deps), info_(info) {}

void ImprovSerial::begin() {
  stored_ = d_.credentials.load(ssid_, passphrase_);
  if (stored_) {
    state_ = improv::STATE_PROVISIONED;
    (void)d_.wifi.join(ssid_, passphrase_);  // the station keeps retrying
  }
  (void)memset(passphrase_, 0, sizeof(passphrase_));
}

bool ImprovSerial::feed(uint8_t byte, bool atLineStart) {
  const int64_t now = d_.clock.nowUs();
  if (rxLen_ > 0 && now - lastByteUs_ > kImprovRxTimeoutUs) {
    rxLen_ = 0;
  }
  const size_t at = rxLen_;
  if (at == 0 && (!atLineStart || byte != 'I')) {
    return false;
  }
  SAFECRACKER_ASSERT(at < kImprovFrameMax);
  rx_[at] = byte;
  rxLen_ = at + 1;
  lastByteUs_ = now;
  const bool more = improv::parse_improv_serial_byte(
      at, byte, rx_,
      [this](const improv::ImprovCommand& c) { return onCommand(c); },
      [this](improv::Error e) { sendError(e); });
  const bool checksumByte =
      at >= kImprovHeader && at == kImprovHeader + rx_[kImprovHeader - 1];
  if (!more || checksumByte) {
    rxLen_ = 0;
  }
  // A byte that broke the "IMPROV" prefix was not part of a packet.
  return more || at >= kPrefix;
}

void ImprovSerial::tick() {
  // startScan refuses while new settings are tried, and startJoin gives up
  // a scan, so the two never run together.
  SAFECRACKER_ASSERT(!(scanning_ && state_ == improv::STATE_PROVISIONING));
  const int64_t now = d_.clock.nowUs();
  if (rxLen_ > 0 && now - lastByteUs_ > kImprovRxTimeoutUs) {
    rxLen_ = 0;
  }
  if (state_ == improv::STATE_PROVISIONING) {
    if (d_.wifi.online()) {
      finishJoin(true);
    } else if (now > joinDeadlineUs_) {
      finishJoin(false);
    }
  }
  if (scanning_) {
    const int found = d_.wifi.scanCount();
    if (found >= 0 || now > scanDeadlineUs_) {
      scanning_ = false;
      sendNetworks(found);
      if (state_ != improv::STATE_PROVISIONING && !d_.wifi.online()) {
        rejoinStored();  // the scan stopped the station's own attempts
      }
    }
  }
}

bool ImprovSerial::onCommand(const improv::ImprovCommand& c) {
  // "When an RPC command is sent, the device should sent an update to the
  // client to set the error state to 0" (Improv via Serial).
  if (error_ != improv::ERROR_NONE) {
    sendError(improv::ERROR_NONE);
  }
  switch (c.command) {
    case improv::WIFI_SETTINGS:
      startJoin(c);
      return true;
    case improv::GET_CURRENT_STATE:
      reportState();
      return true;
    case improv::GET_DEVICE_INFO:
      sendDeviceInfo();
      return true;
    case improv::GET_WIFI_NETWORKS:
      startScan();
      return true;
    case improv::GET_NETWORK_STATE:
      sendNetworkState();
      return true;
    case improv::HOSTNAME:
      // The SDK hands over the command only. Its data is still in the
      // packet: command, data length, data.
      hostName(&rx_[kImprovHeader + 2], rx_[kImprovHeader + 1]);
      return true;
    default:
      sendError(improv::ERROR_UNKNOWN_RPC);
      return false;
  }
}

// A scan and a join cannot run together: the Wi-Fi driver refuses a scan
// while it is connecting (esp_wifi.h, esp_wifi_scan_start:
// "ESP_ERR_WIFI_STATE: WiFi still connecting"). So no scan starts while new
// credentials are being tried, and the station stops trying its stored
// network for the length of a scan.
void ImprovSerial::startScan() {
  if (state_ == improv::STATE_PROVISIONING || !available() ||
      d_.wifi.startScan() != Status::Ok) {
    sendEmpty(improv::GET_WIFI_NETWORKS);
    return;
  }
  scanning_ = true;
  scanDeadlineUs_ = d_.clock.nowUs() + kScanTimeoutUs;
}

void ImprovSerial::startJoin(const improv::ImprovCommand& c) {
  const bool fits = !c.ssid.empty() && c.ssid.size() <= kSsidMax &&
                    c.password.size() <= kPassphraseMax;
  if (!available() || !fits) {
    sendError(improv::ERROR_UNABLE_TO_CONNECT);
    return;
  }
  scanning_ = false;  // a scan still running is given up
  (void)snprintf(ssid_, sizeof(ssid_), "%s", c.ssid.c_str());
  (void)snprintf(passphrase_, sizeof(passphrase_), "%s", c.password.c_str());
  if (d_.wifi.join(ssid_, passphrase_) != Status::Ok) {
    finishJoin(false);
    return;
  }
  joinDeadlineUs_ = d_.clock.nowUs() + kJoinTimeoutUs;
  setState(improv::STATE_PROVISIONING);
}

// ESPHome's sequence: on success save the credentials, report Provisioned
// and answer the command; on a timeout report "unable to connect" and go
// back to Authorized.
void ImprovSerial::finishJoin(bool joined) {
  SAFECRACKER_ASSERT(ssid_[0] != '\0');  // startJoin refused an empty name
  Status saved = Status::Refused;
  if (joined && available()) {
    d_.flashMutex.lock();
    saved = d_.credentials.save(ssid_, passphrase_);
    d_.flashMutex.unlock();
  }
  (void)memset(passphrase_, 0, sizeof(passphrase_));
  if (saved == Status::Ok) {
    stored_ = true;
    setState(improv::STATE_PROVISIONED);
    sendEmpty(improv::WIFI_SETTINGS);
    return;
  }
  sendError(joined ? improv::ERROR_UNKNOWN : improv::ERROR_UNABLE_TO_CONNECT);
  setState(improv::STATE_AUTHORIZED);
  if (!joined) {
    rejoinStored();
  }
}

// After a failed attempt the robot goes back to the network it had, so a
// mistyped passphrase does not take it off the network. Matter requires the
// same of its devices (NetworkCommissioning.h, RevertConfiguration), and
// ESPHome's Improv code stores new settings only after joining with them.
void ImprovSerial::rejoinStored() {
  if (!stored_) {
    return;
  }
  if (d_.credentials.load(ssid_, passphrase_)) {
    (void)d_.wifi.join(ssid_, passphrase_);
  }
  (void)memset(passphrase_, 0, sizeof(passphrase_));
}

void ImprovSerial::reportState() {
  if (!available()) {
    // "Stopped: Provisioning is unavailable" (Improv via Serial).
    sendByte(improv::TYPE_CURRENT_STATE, improv::STATE_STOPPED);
    return;
  }
  setState(state_);
  if (state_ == improv::STATE_PROVISIONED) {
    sendEmpty(improv::GET_CURRENT_STATE);
  }
}

void ImprovSerial::sendDeviceInfo() {
  SAFECRACKER_ASSERT(info_.firmware != nullptr && info_.version != nullptr);
  SAFECRACKER_ASSERT(info_.hardware != nullptr && info_.name != nullptr);
  Buffer buf;
  improv::RpcResponseBuilder b(buf, improv::GET_DEVICE_INFO);
  const bool fits = b.add_string(info_.firmware) &&
                    b.add_string(info_.version) &&
                    b.add_string(info_.hardware) && b.add_string(info_.name);
  if (!fits) {
    sendError(improv::ERROR_UNKNOWN);
    return;
  }
  sendResponse(b.finish(false));
}

// True when no other entry with the same name is stronger: each network
// name is listed once, as ESPHome lists it.
bool ImprovSerial::strongest(int index, int found, const WifiNetwork& n) {
  SAFECRACKER_ASSERT(index >= 0 && index < found && found <= kScanMax);
  for (int j = 0; j < found; ++j) {
    WifiNetwork other{};
    if (j == index || !d_.wifi.scanResult(j, other) ||
        strcmp(other.ssid, n.ssid) != 0) {
      continue;
    }
    if (other.rssi > n.rssi || (other.rssi == n.rssi && j < index)) {
      return false;
    }
  }
  return true;
}

// One reply per network (name, signal strength in dBm, YES or NO for "needs
// a passphrase"), then an empty reply that ends the list.
void ImprovSerial::sendNetworks(int found) {
  const int count = found < kScanMax ? found : kScanMax;
  for (int i = 0; i < count; ++i) {
    WifiNetwork n{};
    if (!d_.wifi.scanResult(i, n) || n.ssid[0] == '\0' ||
        !strongest(i, count, n)) {
      continue;
    }
    char rssi[8];
    (void)snprintf(rssi, sizeof(rssi), "%d", static_cast<int>(n.rssi));
    Buffer buf;
    improv::RpcResponseBuilder b(buf, improv::GET_WIFI_NETWORKS);
    if (b.add_string(n.ssid) && b.add_string(rssi) &&
        b.add_string(n.secured ? "YES" : "NO")) {
      sendResponse(b.finish(false));
    }
  }
  sendEmpty(improv::GET_WIFI_NETWORKS);
}

// "Get/Set Hostname" (Improv via Serial, command 0x05): "Sending the command
// with no data will return the current hostname in the response. Sending the
// command with data will set the hostname to the data and also return the
// updated hostname", and "Error code 0x05 will be returned if the hostname
// provided is not acceptable." The standard asks for the Authorized state.
// The robot has no authorization step, so the name is set whenever Wi-Fi
// settings can be: not while new settings are tried, and not while the motor
// driver is enabled, because the name is saved to flash.
void ImprovSerial::hostName(const uint8_t* data, size_t len) {
  SAFECRACKER_ASSERT(data != nullptr && len <= kImprovDataMax);
  if (len > 0) {
    // One byte more than the longest name, so that a longer one fails the
    // check and is not cut to fit. A zero byte cannot be part of a name.
    char name[kHostNameSetMax + 2] = {};
    const size_t n = len < sizeof(name) - 1 ? len : sizeof(name) - 1;
    (void)memcpy(name, data, n);
    const bool busy = state_ == improv::STATE_PROVISIONING || !available();
    Status s = Status::Invalid;
    if (memchr(data, 0, len) == nullptr) {
      s = busy ? Status::Refused : d_.hostName.set(name);
    }
    if (s != Status::Ok) {
      sendError(s == Status::Invalid ? improv::ERROR_BAD_HOSTNAME
                                     : improv::ERROR_UNKNOWN);
      return;
    }
  }
  Buffer buf;
  improv::RpcResponseBuilder b(buf, improv::HOSTNAME);
  if (b.add_string(d_.hostName.name())) {
    sendResponse(b.finish(false));
  }
}

// The first string is the flags byte as a decimal number. The robot has no
// web page, so no URL follows.
void ImprovSerial::sendNetworkState() {
  const int flags = improv::NETWORK_SUPPORTS_WIFI |
                    (d_.wifi.online() ? improv::NETWORK_IS_ONLINE : 0);
  char text[8];
  (void)snprintf(text, sizeof(text), "%d", flags);
  Buffer buf;
  improv::RpcResponseBuilder b(buf, improv::GET_NETWORK_STATE);
  if (b.add_string(text)) {
    sendResponse(b.finish(false));
  }
}

void ImprovSerial::sendEmpty(improv::Command command) {
  Buffer buf;
  improv::RpcResponseBuilder b(buf, command);
  sendResponse(b.finish(false));
}

void ImprovSerial::sendResponse(std::span<const uint8_t> response) {
  if (response.size() > kImprovDataMax) {
    sendError(improv::ERROR_UNKNOWN);
    return;
  }
  static_assert(sizeof(tx_) >= kImprovHeader + kImprovDataMax + 2,
                "header, data, checksum and newline");
  size_t n = writeHeader(tx_, improv::TYPE_RPC_RESPONSE, response.size());
  (void)memcpy(tx_ + n, response.data(), response.size());
  n += response.size();
  tx_[n] = sum(tx_, n, 0);
  tx_[n + 1] = '\n';
  d_.out.writeBytes(tx_, n + 2);
}

void ImprovSerial::sendByte(improv::ImprovSerialType type, uint8_t value) {
  uint8_t frame[kImprovHeader + 3];
  const size_t n = writeHeader(frame, type, 1);
  frame[n] = value;
  frame[n + 1] = sum(frame, n + 1, 0);
  frame[n + 2] = '\n';
  d_.out.writeBytes(frame, sizeof(frame));
}

void ImprovSerial::setState(improv::State s) {
  // Stopped is only ever reported (reportState); it is never the stored state.
  SAFECRACKER_ASSERT(s == improv::STATE_AUTHORIZED ||
                     s == improv::STATE_PROVISIONING ||
                     s == improv::STATE_PROVISIONED);
  state_ = s;
  sendByte(improv::TYPE_CURRENT_STATE, s);
}

void ImprovSerial::sendError(improv::Error e) {
  error_ = e;
  sendByte(improv::TYPE_ERROR_STATE, e);
}

}  // namespace safecracker
