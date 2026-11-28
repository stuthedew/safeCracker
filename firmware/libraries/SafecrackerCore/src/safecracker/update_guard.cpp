#include "safecracker/update_guard.h"

#include "safecracker/assert.h"

namespace safecracker {

const char* updateResultName(UpdateResult r) {
  SAFECRACKER_ASSERT(r <= UpdateResult::RolledBack);
  switch (r) {
    case UpdateResult::None:
      return "none";
    case UpdateResult::Pending:
      return "pending";
    case UpdateResult::Confirmed:
      return "confirmed";
    case UpdateResult::RolledBack:
      return "rolled_back";
  }
  return "none";
}

UpdateGuard::UpdateGuard(Clock& clock, SettingsStore& store)
    : clock_(clock), store_(store) {}

void UpdateGuard::begin(bool pendingVerify) {
  int32_t mark = 0;
  const bool marked = store_.get(kUpdateMarkKey, mark) && mark != 0;
  startUs_ = clock_.nowUs();
  if (pendingVerify) {
    overWifi_ = marked;
    result_ = UpdateResult::Pending;
    return;
  }
  overWifi_ = false;
  if (marked) {
    // An image was written over Wi-Fi and this is not it: the bootloader or
    // the new firmware itself went back to this one. If the mark cannot be
    // removed the report repeats at the next start, which does no harm.
    result_ = UpdateResult::RolledBack;
    (void)store_.remove(kUpdateMarkKey);
  } else {
    result_ = UpdateResult::None;
  }
}

Status UpdateGuard::imageWrittenOverWifi() {
  return store_.put(kUpdateMarkKey, 1);
}

UpdateVerdict UpdateGuard::tick(const UpdateChecks& checks) {
  if (result_ != UpdateResult::Pending) {
    return UpdateVerdict::None;
  }
  const bool pass = checks.settingsReadable && checks.tasksRunning &&
                    (!overWifi_ || checks.wifiOnline);
  if (pass) {
    return UpdateVerdict::Confirm;
  }
  if (clock_.nowUs() - startUs_ >= kUpdateConfirmUs) {
    return UpdateVerdict::RollBack;
  }
  return UpdateVerdict::Waiting;
}

void UpdateGuard::confirmed() {
  SAFECRACKER_ASSERT(result_ == UpdateResult::Pending);
  // If the mark cannot be removed, the next start reports a rollback that
  // did not happen. The image is already confirmed, so nothing else follows.
  (void)store_.remove(kUpdateMarkKey);
  overWifi_ = false;
  result_ = UpdateResult::Confirmed;
}

}  // namespace safecracker
