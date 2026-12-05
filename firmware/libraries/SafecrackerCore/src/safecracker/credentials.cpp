#include "safecracker/credentials.h"

#include <string.h>

namespace safecracker {

int chooseHmacKeyBlock(const KeyBlockUse (&blocks)[kKeyBlocks]) {
  for (int i = 0; i < kKeyBlocks; ++i) {
    if (blocks[i] == KeyBlockUse::HmacUp) {
      return i;
    }
  }
  for (int i = 0; i < kKeyBlocks; ++i) {
    if (blocks[i] == KeyBlockUse::Unused) {
      return i;
    }
  }
  return -1;
}

CredentialMove moveCredentials(CredentialStore& plain,
                               CredentialStore& encrypted) {
  char ssid[kSsidMax + 1] = {};
  char passphrase[kPassphraseMax + 1] = {};
  if (!plain.load(ssid, passphrase)) {
    return CredentialMove::Nothing;
  }
  char newSsid[kSsidMax + 1] = {};
  char newPassphrase[kPassphraseMax + 1] = {};
  const bool hasNew = encrypted.load(newSsid, newPassphrase);
  memset(newPassphrase, 0, sizeof(newPassphrase));
  CredentialMove result = CredentialMove::OldErased;
  if (!hasNew) {
    result = encrypted.save(ssid, passphrase) == Status::Ok
                 ? CredentialMove::Moved
                 : CredentialMove::Failed;
  }
  // Clear the copy in RAM: a core dump after a panic holds every task's
  // stack (design, "What is kept after a fault").
  memset(passphrase, 0, sizeof(passphrase));
  if (result == CredentialMove::Failed) {
    return result;
  }
  return plain.erase() == Status::Ok ? result : CredentialMove::Failed;
}

}  // namespace safecracker
