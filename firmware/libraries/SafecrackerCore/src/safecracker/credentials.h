// Where the robot keeps the Wi-Fi network name and passphrase: in a small
// NVS partition of its own, encrypted with keys that the chip's HMAC
// peripheral derives from a key in an eFuse key block (ESP-IDF, "NVS
// Encryption: HMAC Peripheral-Based Scheme"; design, "Wi-Fi password
// storage as built"). The Target layer reads the chip; the two decisions
// below are here so that the host tests cover them.
#pragma once
#include <stdint.h>

#include "safecracker/hal.h"

namespace safecracker {

// The ESP32-S3's six eFuse key blocks, KEY0 to KEY5 (EFUSE_BLK_KEY0 = 4 to
// EFUSE_BLK_KEY5 = 9 in esp_efuse_chip.h), and what one holds.
constexpr int kKeyBlocks = 6;
enum class KeyBlockUse : uint8_t {
  Unused,  // esp_efuse_key_block_unused(): no purpose, no key, writable
  HmacUp,  // purpose HMAC_UP (8): "HMAC generated for software use"
  Other,   // anything else, among them the JTAG and signature purposes
};

// The block for the key that encrypts the Wi-Fi partition: the first that
// already holds an HMAC_UP key, so that a restart finds the same key, or
// else the first unused one, which the chip then burns. -1 when there is
// neither. A block that holds anything else is never chosen: burning a
// key there would fail, and a JTAG key must never be touched (project
// rule).
int chooseHmacKeyBlock(const KeyBlockUse (&blocks)[kKeyBlocks]);

// What moveCredentials() did.
enum class CredentialMove : uint8_t {
  Nothing,    // the old store held nothing
  Moved,      // copied into the new store, then erased from the old one
  OldErased,  // the new store already held a network: the old copy erased
  Failed,     // the copy or the erase failed: the old copy is kept
};

// Moves a network name and passphrase stored by earlier firmware in the
// plain store into the encrypted one, and erases them from the plain one.
// The encrypted store wins when both hold one, because a network set
// through it is the newer.
CredentialMove moveCredentials(CredentialStore& plain,
                               CredentialStore& encrypted);

}  // namespace safecracker
