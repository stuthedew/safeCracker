// Settings: robot settings (kept in non-volatile storage) and run settings
// (the copy of the lock profile and run defaults sent before Start).
// Design: docs/firmware-architecture.md, "Settings storage".
//
// All values are 32-bit integers in the unit named in the table, so the
// time-critical tasks never need floating point. A setting whose value the
// design does not know has no default: it reads as not set, and the firmware
// refuses the action that needs it (F20).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "safecracker/hal.h"

namespace safecracker {

enum class Key : uint8_t {
  // Robot settings
  LcCountsPerMnm,  // load cell calibration factor
  LcRefTare,       // reference tare value
  LcTareTol,       // largest allowed distance of the run tare from it
  LcNoiseLim,      // largest load cell noise in Starting
  LcLatencyUs,
  EncLatencyUs,
  EncFilter,
  AngleSrc,     // 0 = the angle sensor, 1 = the step count (angle_source.h)
  RevPlayMdeg,  // with the step count: play taken up after a reversal
  StepSign,     // +1 or -1: encoder direction for a positive step
  DialSign,     // +1 or -1: encoder direction for rising dial numbers
  RunCurrentMa,
  HoldCurrentMa,
  Chopper,
  ScToff,
  ScTbl,
  ScHstrt,
  ScHend,
  TorqueLimitUnm,
  FerrLimitMdeg,  // following error limit; at the maximum dial speed when
                  // FerrMinMdeg is set
  FerrMinMdeg,    // following error limit at rest; not set: no speed ramp
  MaxSpeedMrps,   // machine limit: maximum dial speed
  MaxAccelMrps2,  // machine limit: maximum acceleration
  MotorKvPm,      // the motor model's usable share of the supply, 0.001;
                  // not set: the compiled-in fit (motor_model.h)
  LcBadMax,       // consecutive bad samples that make a fault
  LcAgeMs,        // newest load cell sample older than this is a fault
  EncAgeMs,
  MoveMarginMs,   // motion timeout margin
  ResumeTolMdeg,  // dial angle tolerance when a held run resumes
  RunStore,       // 1: every run is stored in flash; 0: none is
  AutoResume,     // run layer: resume by itself after a power loss
  // Run settings
  Graduations,
  ReadingsPerPoint,
  CrMidMnum,    // middle of the contact region
  CrSpanMnum,   // farthest travel from the middle in one reading
  ReadStopUnm,  // torque rise above a reading's baseline that ends it
  FeedMnps,     // measurement feed rate
  RapidMrps,    // rapid speed; not set means the maximum
  AccelMrps2,   // not set means the quarter-turn rule
  // Lock profile, dialing (docs/firmware/dialing-procedure.md)
  OpenUp,           // 1: the turn that opens the lock raises the numbers
  Wheels,           // wheel count of the lock
  FinalMarginMnum,  // Final turn: the watch zone starts this far before the
                    // contact region
  FinalPastMnum,    // and ends this far past it while the stop is not known;
                    // not set: the zone is just under one turn
  FinalMnps,        // watch speed of a Final turn; not set: the feed rate
  FinalStopUnm,     // rise above the turn's baseline that ends it; not set:
                    // half the room below the torque limit
  OpenStopMnum,     // where the dial stops when the lock opens, once known
  CountWheels,      // 1: the run goes on with the wheel count it measures;
                    // 0: with `wheels`, and holds if the measured one differs
  CountRiseUnm,     // wheel count: the smallest rise in running torque from
                    // one turn to the next that counts as a pickup
  // Run settings, short back-off (docs/firmware/dialing-procedure.md)
  ReadBackoffMdeg,    // free-running line of a repeated reading; 0: every
                      // reading starts from the middle of the contact region
  ReadBackoffLoMdeg,  // the shorter and the longer line of the cycle of
  ReadBackoffHiMdeg,  // variants
  ReadBackoffCycle,   // 1: the positions of a phase take the three lines in
                      // turn
  // Run settings, false-contact checks (dialing-procedure.md)
  ReadConfirmMdeg,  // confirmation travel past the stop rise; 0: none
  ReadLineMax,      // line check: largest RMS distance of the confirmation
                    // samples from the rising line, in 0.001 of the load
                    // cell noise; 0: no line check
  ReadSlopeLo,      // slope check: the rising slope over this side's
  ReadSlopeHi,      // earlier one, in 0.001; hi 0: no slope check
  ReadSlopeMin,     // slope check while no earlier slope is known: the
  ReadSlopeMax,     // rising slope itself; not set: no check then
  // Run setting, failed readings (dialing-procedure.md, "Defer")
  ReadDefer,  // 1: a Mapping or Narrowing position whose reading fails is
              // left out and read again at the end of its phase; 0: hold
  Count
};
constexpr size_t kKeyCount = static_cast<size_t>(Key::Count);

enum class Layer : uint8_t { Robot, Run };

struct SettingDef {
  const char* name;  // at most 15 characters (NVS key limit)
  const char* unit;
  Layer layer;
  bool hasDefault;
  int32_t def;
  int32_t min;
  int32_t max;
};

class Settings {
 public:
  Settings();

  static const SettingDef& def(Key k);
  static bool find(const char* name, Key& out);
  // The TMC2209's rules between two SpreadCycle fields (datasheet, CHOPCONF):
  // "%0001: 1 - use only with TBL >= 2", and "Effective HEND+HSTRT <= 16",
  // where the effective values are HEND - 3 and HSTRT + 1. A value of -1 is
  // not known, and a rule with an unknown value is not checked. Returns the
  // other setting of the rule that `changed` breaks, or Key::Count.
  static Key chopperConflict(Key changed, const ChopperDefaults& v);

  bool isSet(Key k) const { return set_[static_cast<size_t>(k)]; }
  // Value of a set key. Calling it for a key that is not set is a logic
  // error and returns 0; callers check isSet() or require() first.
  int32_t get(Key k) const;
  // Status::Invalid when the value is outside the key's range.
  Status set(Key k, int32_t value);
  void unset(Key k);
  // Returns false and the first missing key when any key in `keys` is not set.
  bool require(const Key* keys, size_t n, Key& missing) const;

  // Reads every robot setting from the store (at initialization only).
  void load(SettingsStore& store);
  // Writes one robot setting. The caller holds the flash mutex.
  Status save(Key k, SettingsStore& store) const;

 private:
  int32_t value_[kKeyCount];
  bool set_[kKeyCount];
};

}  // namespace safecracker
