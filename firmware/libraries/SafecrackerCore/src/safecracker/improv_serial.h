// Wi-Fi provisioning: Improv Wi-Fi over the USB serial port
// (https://www.improv-wifi.com/serial/). The host sends the network name and
// passphrase once over USB; after that the robot joins the network by itself.
// Design: docs/firmware-architecture.md, "Host communication".
//
// The packet format and the sequence of replies follow ESPHome's
// improv_serial component, the reference device implementation, which uses
// the same SDK (esphome/components/improv_serial/improv_serial_component.cpp).
// The SDK is a library and allocates memory while it reads a packet; the
// design's coding rules leave libraries outside the no-allocation rule.
#pragma once
#include <improv.h>
#include <stddef.h>
#include <stdint.h>

#include <span>

#include "safecracker/hal.h"

namespace safecracker {

// The four strings of Improv's device information reply.
struct DeviceInfo {
  const char* firmware;  // firmware name
  const char* version;   // `git describe`, as in the `hello` message
  const char* hardware;  // chip or board
  const char* name;      // device name: the mDNS host name
};

// From ESPHome's improv_serial component: a packet is abandoned when no byte
// arrives for 100 ms (IMPROV_SERIAL_TIMEOUT), and joining a network is given
// 30 s (WIFI_CONNECT_TIMEOUT_MS).
constexpr int64_t kImprovRxTimeoutUs = 100000;
constexpr int64_t kJoinTimeoutUs = 30000000;
// A scan is given 10 s. The limit has to lie between two sourced times: a
// scan of all 14 channels at the Wi-Fi driver's default of 120 ms a channel
// takes 1.7 s (esp_wifi_types_generic.h, WIFI_ACTIVE_SCAN_MAX_DEFAULT_TIME),
// and the reference client stops waiting for the list after 30 s
// (sdk-serial-js, SCAN_TIMEOUT). No source gives a value between them
// (judgment). The Arduino core's own limit, 60 s (WiFiScan.cpp), is longer
// than the client waits.
// At most 32 networks are read from a scan, strongest first: the driver's
// list "is sorted in descending order based on RSSI" (esp_wifi.h). Espressif's
// provisioning manager keeps 16 by default, in a range of 1 to 255
// (WIFI_PROV_SCAN_MAX_ENTRIES). Which of the two to use is an open choice
// (firmware/README.md).
constexpr int64_t kScanTimeoutUs = 10000000;
constexpr int kScanMax = 32;

constexpr size_t kImprovHeader = 9;  // "IMPROV", version, type, length
constexpr size_t kImprovDataMax = 255;
constexpr size_t kImprovFrameMax = kImprovHeader + kImprovDataMax + 1;

class ImprovSerial {
 public:
  struct Deps {
    Clock& clock;
    WifiStation& wifi;
    CredentialStore& credentials;
    ByteSink& out;
    // Credentials are saved to flash, so they are accepted only while the
    // motor driver is disabled ("No flash access while the motor turns").
    const StepperDriver& stepper;
    Lockable& flashMutex;
  };

  ImprovSerial(const Deps& deps, const DeviceInfo& info);

  // Joins the stored network, if there is one.
  void begin();
  // One byte from the USB port. `atLineStart`: no byte of a JSON line has
  // arrived since the last newline. True when the byte belongs to an Improv
  // packet; the caller then keeps it away from the line reader.
  bool feed(uint8_t byte, bool atLineStart);
  // Called at least every 100 ms: join and scan progress, timeouts.
  void tick();

  improv::State state() const { return state_; }
  bool hasCredentials() const { return stored_; }

 private:
  bool onCommand(const improv::ImprovCommand& c);
  void startScan();
  void startJoin(const improv::ImprovCommand& c);
  void finishJoin(bool joined);
  void rejoinStored();
  void reportState();
  void sendDeviceInfo();
  void sendNetworks(int found);
  bool strongest(int index, int found, const WifiNetwork& n);
  void sendNetworkState();
  void sendEmpty(improv::Command command);
  void sendResponse(std::span<const uint8_t> response);
  void sendByte(improv::ImprovSerialType type, uint8_t value);
  void setState(improv::State s);
  void sendError(improv::Error e);
  bool available() const { return !d_.stepper.enabled(); }

  Deps d_;
  DeviceInfo info_;
  improv::State state_ = improv::STATE_AUTHORIZED;
  improv::Error error_ = improv::ERROR_NONE;
  bool stored_ = false;
  bool scanning_ = false;
  int64_t joinDeadlineUs_ = 0;
  int64_t scanDeadlineUs_ = 0;
  int64_t lastByteUs_ = 0;
  size_t rxLen_ = 0;
  uint8_t rx_[kImprovFrameMax] = {};
  uint8_t tx_[kImprovFrameMax + 1] = {};
  char ssid_[kSsidMax + 1] = {};
  char passphrase_[kPassphraseMax + 1] = {};
};

}  // namespace safecracker
