#include "host_name.h"

#include <stdio.h>
#include <string.h>

#include "assert.h"

namespace safecracker {

namespace {

bool hostNameChars(const char* name, size_t max) {
  if (name == nullptr) {
    return false;
  }
  const size_t n = strnlen(name, max + 1);
  if (n == 0 || n > max || name[0] == '-' || name[n - 1] == '-') {
    return false;
  }
  for (size_t i = 0; i < n; ++i) {
    const char c = name[i];
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '-';
    if (!ok) {
      return false;
    }
  }
  return true;
}

}  // namespace

bool validHostName(const char* name) {
  return hostNameChars(name, kHostNameSetMax);
}

bool storableHostName(const char* name) {
  return hostNameChars(name, kHostNameMax);
}

HostName::HostName(const Deps& deps) : d_(deps) {
  (void)snprintf(name_, sizeof(name_), "%s", kDefaultHostName);
}

void HostName::begin() {
  char stored[kHostNameMax + 1] = {};
  if (d_.store.load(stored) && storableHostName(stored)) {
    (void)snprintf(name_, sizeof(name_), "%s", stored);
  }
  SAFECRACKER_ASSERT(storableHostName(name_));
}

Status HostName::save(const char* name) {
  SAFECRACKER_ASSERT(!d_.stepper.enabled());
  d_.flashMutex.lock();
  const Status s = d_.store.save(name);
  d_.flashMutex.unlock();
  return s;
}

Status HostName::set(const char* name) {
  if (!validHostName(name)) {
    return Status::Invalid;
  }
  if (d_.stepper.enabled()) {
    return Status::Refused;
  }
  // Saved first: a name that is not stored would be gone at the next start.
  if (save(name) != Status::Ok) {
    return Status::IoError;
  }
  (void)snprintf(name_, sizeof(name_), "%s", name);
  unsaved_ = false;
  // The responder announces the new name. If that fails the stored name
  // still takes effect at the next start.
  (void)d_.responder.setHostName(name_);
  return Status::Ok;
}

bool HostName::tick() {
  bool changed = false;
  char chosen[kHostNameMax + 1] = {};
  if (d_.responder.takeRenamed(chosen) && storableHostName(chosen) &&
      strcmp(chosen, name_) != 0) {
    (void)snprintf(name_, sizeof(name_), "%s", chosen);
    unsaved_ = true;
    changed = true;
  }
  if (unsaved_ && !d_.stepper.enabled()) {
    // One attempt. If it fails the robot starts next time with the name it
    // had stored, and the responder settles the conflict again.
    (void)save(name_);
    unsaved_ = false;
  }
  return changed;
}

}  // namespace safecracker
