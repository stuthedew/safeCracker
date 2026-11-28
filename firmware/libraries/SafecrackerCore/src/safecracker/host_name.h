// The robot's name on the network: its mDNS host name ("<name>.local") and
// its DNS-SD service instance name. Design: docs/firmware-architecture.md,
// "Details settled while writing the Wi-Fi code", Host name.
//
// The name is a setting. "The <Instance> portion of the name of a service
// being offered on the network SHOULD be configurable by the user setting up
// the service ... However, the device or service SHOULD NOT require the user
// to configure a name before it can be used" (RFC 6763, 4.1.1). It is set
// with Improv's own command, "Get/Set Hostname" (Improv via Serial, command
// 0x05), during the Wi-Fi setup over USB.
//
// When another device on the network already has the name, the mDNS
// responder picks a new one by itself (RFC 6762, section 9: "appending the
// digit "2" to the name"). The same section goes on: "record this newly
// chosen name in persistent storage so that the device will use the same
// name the next time it is power-cycled". Espressif's responder keeps the
// new name in memory only, so this class stores it.
#pragma once
#include <stddef.h>

#include "hal.h"

namespace safecracker {

// The name of a robot that was never named. Short and descriptive, with no
// serial number, as RFC 6763, 4.1.1 asks of a default.
constexpr char kDefaultHostName[] = "safecracker";

// True for a name a user may set: 1 to kHostNameSetMax characters, letters,
// digits and hyphens, with no hyphen at either end.
// - "Hostnames must conform to RFC 1123 and can contain only letters,
//   numbers and hyphens" (Improv via Serial, Get/Set Hostname).
// - "The last character must not be a minus sign" (RFC 952); the first may
//   be "either a letter or a digit" (RFC 1123, 2.1).
// - One label, without dots: RFC 6762, section 3 "recommends a single flat
//   namespace for dot-local host names".
bool validHostName(const char* name);
// The same alphabet, up to kHostNameMax characters: what the responder may
// have made of a name by adding a number to it.
bool storableHostName(const char* name);

class HostName {
 public:
  struct Deps {
    HostNameStore& store;
    NameResponder& responder;
    // The name is saved to flash, so only while the motor driver is
    // disabled ("No flash access while the motor turns").
    const StepperDriver& stepper;
    Lockable& flashMutex;
  };

  explicit HostName(const Deps& deps);

  // Reads the stored name. Without one, or with one that cannot be a host
  // name, the robot has the default name.
  void begin();
  // The name in use. The pointer stays valid; the text behind it changes
  // when the name does.
  const char* name() const { return name_; }

  // A name the user chose. Invalid: not a host name. Refused: the motor
  // driver is enabled. IoError: the name could not be saved, and the robot
  // keeps the name it had.
  Status set(const char* name);

  // Called at least every 100 ms. Takes over a name the responder chose
  // after a conflict and saves it once the motor driver is disabled. True
  // when the name in use changed.
  bool tick();

 private:
  Status save(const char* name);

  Deps d_;
  char name_[kHostNameMax + 1] = {};
  bool unsaved_ = false;  // name_ came from the responder and is not stored
};

}  // namespace safecracker
