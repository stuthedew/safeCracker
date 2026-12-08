#include "safecracker/settings.h"

#include <limits.h>
#include <string.h>

#include "safecracker/assert.h"

namespace safecracker {

namespace {

constexpr int32_t kMax = INT32_MAX;
// The most a sensor latency setting takes: just under 1 s. The slowest
// settling time either chip has is 400 ms, the HX711's at 10 samples a
// second ("Output settling time", RATE = 0, datasheet Table 2); the
// AS5600's slowest filter settles in 2.2 ms (datasheet, T_SETTL1). The
// `hello` line carries both figures and must fit a line of 256 characters:
// with six digits each it does (Reporter::hello, protocol_test.cpp).
constexpr int32_t kMaxLatencyUs = 999999;
constexpr Layer R = Layer::Robot;
constexpr Layer N = Layer::Run;

// name, unit, layer, hasDefault, default, min, max.
// Defaults exist only where a design document fixes the value:
//  - lc_latency_us 0 and enc_latency_us 2200 (AS5600 filter settling time at
//    its default setting): "Pairing each load cell sample with a dial angle".
//  - enc_filter and the four SpreadCycle settings -1 = keep the chip's own
//    default: "SpreadCycle settings and motor current".
//  - auto_resume 0: "Initial state". It is a run default that the host sends
//    for each run and that is saved with the run (dashboard document), so it
//    is in the run layer.
// Ranges are what the meaning of the value allows (a sign is +1 or -1, a
// time is not negative) and, for a value that goes into a chip register,
// what the register field holds. A wrong value is then refused when it is
// set and not at the next Start: "Reject any input that does not strictly
// conform to specifications" (MITRE CWE-20). Klipper refuses a driver
// setting outside its field when it reads its configuration (tmc.py,
// set_config_field), and grblHAL refuses a setting outside its range when
// it is written (settings.c, validate_value).
//  - enc_filter 0 to 31: the AS5600's five filter bits
//    (docs/firmware/sensors.md).
//  - sc_toff 1 to 15, sc_tbl 0 to 3, sc_hstrt 0 to 7, sc_hend 0 to 15: the
//    TMC2209's CHOPCONF fields (docs/firmware/motor-driver.md). TOFF 0
//    switches the driver off, so it is refused.
// The largest run current depends on the board's sense resistors, so the
// Machine checks it (MachineConfig::maxRunCurrentMa).
const SettingDef kDefs[kKeyCount] = {
    {"lc_cnt_per_mnm", "counts/mN.m", R, false, 0, 1, kMax},
    {"lc_ref_tare", "counts", R, false, 0, INT32_MIN, kMax},
    {"lc_tare_tol", "uN.m", R, false, 0, 0, kMax},
    // The noise per sample that the reading calculation assumes (design
    // document, "Load cell health checks").
    {"lc_noise_lim", "uN.m", R, true, 110, 1, kMax},
    {"lc_latency_us", "us", R, true, 0, 0, kMaxLatencyUs},
    {"enc_latency_us", "us", R, true, 2200, 0, kMaxLatencyUs},
    {"enc_filter", "", R, true, -1, -1, 31},
    // Read when the robot starts; a change waits for the next restart.
    {"angle_src", "", R, true, 0, 0, 1},
    // Drive windup and gripper play, about 1.2 degrees (design document,
    // "Following error"). Used only with the step count as the angle.
    {"rev_play_mdeg", "mdeg", R, true, 1200, 0, 20000},
    {"step_sign", "", R, false, 0, -1, 1},
    {"dial_sign", "", R, false, 0, -1, 1},
    {"run_cur_ma", "mA", R, false, 0, 1, kMax},
    {"hold_cur_ma", "mA", R, false, 0, 1, kMax},
    {"chopper", "", R, false, 0, 0, 1},
    {"sc_toff", "", R, true, -1, -1, 15},
    {"sc_tbl", "", R, true, -1, -1, 3},
    {"sc_hstrt", "", R, true, -1, -1, 7},
    {"sc_hend", "", R, true, -1, -1, 15},
    {"torque_lim_unm", "uN.m", R, false, 0, 1, kMax},
    {"ferr_lim_mdeg", "mdeg", R, false, 0, 1, kMax},
    // The following error limit at rest. Set, the limit grows in a straight
    // line from it at rest to ferr_lim_mdeg at the maximum dial speed, as
    // LinuxCNC's MIN_FERROR and FERROR give "a ramp of error trip points"
    // (docs/firmware-architecture.md, "Following error").
    {"ferr_min_mdeg", "mdeg", R, false, 0, 1, kMax},
    {"max_speed_mrps", "0.001 rev/s", R, true, 4000, 1, kMax},
    {"max_accel_mrps2", "0.001 rev/s2", R, true, 32000, 1, kMax},
    // The motor model's usable share of the supply, fitted again by the
    // skipped-step test when the model overstates the motor (design, "The
    // skipped-step test as built"). Not set: the fit to the maker's curve
    // that is compiled in with the board (motor_model.h). A share is at
    // most the whole supply.
    {"motor_kv_pm", "0.001", R, false, 0, 1, 1000},
    {"lc_bad_max", "samples", R, false, 0, 1, kMax},
    {"lc_age_ms", "ms", R, false, 0, 1, kMax},
    {"enc_age_ms", "ms", R, false, 0, 1, kMax},
    {"move_margin_ms", "ms", R, false, 0, 0, kMax},
    {"resume_tol_mdeg", "mdeg", R, false, 0, 0, kMax},
    // 1: storage phase 1, "store everything" (design, "Storage phases").
    {"run_store", "", R, true, 1, 0, 1},
    {"auto_resume", "", N, true, 0, 0, 1},
    {"grad", "graduations", N, false, 0, 1, 1000},
    {"n_read", "readings", N, false, 0, 1, 9},
    {"cr_mid_mnum", "0.001 number", N, false, 0, 0, kMax},
    {"cr_span_mnum", "0.001 number", N, false, 0, 1, kMax},
    {"rd_stop_unm", "uN.m", N, false, 0, 1, kMax},
    {"feed_mnps", "0.001 number/s", N, false, 0, 1, kMax},
    {"rapid_mrps", "0.001 rev/s", N, false, 0, 1, kMax},
    {"accel_mrps2", "0.001 rev/s2", N, false, 0, 1, kMax},
    // Dialing (docs/firmware/dialing-procedure.md):
    //  - open_up 0: every source opens toward lower numbers, to the right.
    //  - wheels 3: "Most locks you will encounter are three-wheel types"
    //    (S&G Mechanical Safe Lock Guide, p. 11). 2 to 4 is what the
    //    procedure handles (moves.h).
    //  - fin_margin_mnum 1000: the Final turn "runs fast to 1 number before
    //    the contact region" (dial speeds document, stage 6).
    //  - fin_past_mnum not set: the zone is just under one turn, the whole
    //    range the stop can be in. Homing in Grbl, Marlin, Klipper and
    //    LinuxCNC searches the whole travel, and LinuxCNC's rule for a
    //    continuous rotary joint is "a little over one revolution" ("Where
    //    the watch zone ends").
    //  - fin_stop_unm not set: half the room between the turn's baseline and
    //    the torque limit, preliminary ("How the Final turn sees the hard
    //    stop").
    {"open_up", "", N, true, 0, 0, 1},
    {"wheels", "", N, true, 3, 2, 4},
    {"fin_margin_mnum", "0.001 number", N, true, 1000, 0, kMax},
    {"fin_past_mnum", "0.001 number", N, false, 0, 0, kMax},
    {"fin_mnps", "0.001 number/s", N, false, 0, 1, kMax},
    {"fin_stop_unm", "uN.m", N, false, 0, 1, kMax},
    {"open_stop_mnum", "0.001 number", N, false, 0, 0, kMax},
    //  - count_wheels 1: the measured count is the default, and `wheels` is
    //    your override (user requirement U6).
    //  - count_rise_unm 2000: preliminary, the value of a reading's stop
    //    rise in the design. The rule for it is Currie's critical level for
    //    paired observations, 2.33 x the standard deviation of a turn mean
    //    with no pickup, which the first logged wheel counts supply
    //    (dialing-procedure.md, "3. Wheel count").
    {"count_wheels", "", N, true, 1, 0, 1},
    {"count_rise_unm", "uN.m", N, true, 2000, 1, kMax},
    // Short back-off (dialing-procedure.md, "Short back-off"; decided by
    // Stuart on 28 Nov in the short back-off review):
    //  - rd_bo_mdeg 5000: "Phase 1 starts with a 5 deg free-running line,
    //    the preliminary value". 0 is the long approach, every reading from
    //    the middle of the contact region.
    //  - rd_bo_lo_mdeg 3000, rd_bo_hi_mdeg 8000, rd_bo_cycle 1: "phase 1
    //    positions cycle through 3 deg, 5 deg and 8 deg in turn, the current
    //    setting plus one step either side" (Box 1957, Evolutionary
    //    Operation).
    //  - 1500 is the shortest line the review's re-evaluation refits. The
    //    largest value is a quarter turn; a line longer than the way from
    //    the middle of the region starts at the middle.
    {"rd_bo_mdeg", "mdeg", N, true, 5000, 0, 90000},
    {"rd_bo_lo_mdeg", "mdeg", N, true, 3000, 1500, 90000},
    {"rd_bo_hi_mdeg", "mdeg", N, true, 8000, 1500, 90000},
    {"rd_bo_cycle", "", N, true, 1, 0, 1},
    // False-contact checks (dialing-procedure.md, "False contact points";
    // short back-off review, "Decided", item 4): "Each reading goes 0.5 deg
    // past the trigger, then a line check and a slope check run. The
    // starting cutoffs are set at a 0.27% false-reject rate: rising-line RMS
    // within 2.0 x noise, and slope within 0.91 x to 1.11 x of this side's
    // earlier slope". The range for a reading with no earlier slope comes
    // from bench test T4 and is not set until then.
    {"rd_confirm_mdeg", "mdeg", N, true, 500, 0, 5000},
    {"rd_line_max", "0.001", N, true, 2000, 0, kMax},
    {"rd_slope_lo", "0.001", N, true, 910, 0, kMax},
    {"rd_slope_hi", "0.001", N, true, 1110, 0, kMax},
    {"rd_slope_min", "uN.m/deg", N, false, 0, 1, kMax},
    {"rd_slope_max", "uN.m/deg", N, false, 0, 1, kMax},
    // Defer (dialing-procedure.md, "Defer"). Decided by Stuart on 28 Nov:
    // Hold stays the default, and Defer is a run setting, off by default
    // (dashboard design document, "When a reading fails").
    {"rd_defer", "", N, true, 0, 0, 1},
};

}  // namespace

Settings::Settings() {
  for (size_t i = 0; i < kKeyCount; ++i) {
    value_[i] = kDefs[i].def;
    set_[i] = kDefs[i].hasDefault;
  }
}

const SettingDef& Settings::def(Key k) {
  SAFECRACKER_ASSERT(k < Key::Count);
  const size_t i = static_cast<size_t>(k);
  return kDefs[i < kKeyCount ? i : 0];
}

bool Settings::find(const char* name, Key& out) {
  if (name == nullptr) {
    return false;
  }
  for (size_t i = 0; i < kKeyCount; ++i) {
    if (strcmp(name, kDefs[i].name) == 0) {
      out = static_cast<Key>(i);
      return true;
    }
  }
  return false;
}

int32_t Settings::get(Key k) const {
  const size_t i = static_cast<size_t>(k);
  if (i >= kKeyCount || !set_[i]) {
    return 0;
  }
  return value_[i];
}

Status Settings::set(Key k, int32_t value) {
  SAFECRACKER_ASSERT(k < Key::Count);
  const size_t i = static_cast<size_t>(k);
  if (i >= kKeyCount) {
    return Status::Invalid;
  }
  const SettingDef& d = kDefs[i];
  if (value < d.min || value > d.max) {
    return Status::Invalid;
  }
  // A sign is +1 or -1, never 0. TOFF 0 would switch the driver off.
  if ((k == Key::StepSign || k == Key::DialSign || k == Key::ScToff) &&
      value == 0) {
    return Status::Invalid;
  }
  value_[i] = value;
  set_[i] = true;
  return Status::Ok;
}

Key Settings::chopperConflict(Key changed, const ChopperDefaults& v) {
  const bool toffTbl = changed == Key::ScToff || changed == Key::ScTbl;
  const bool hyst = changed == Key::ScHstrt || changed == Key::ScHend;
  if (toffTbl && v.toff == 1 && v.tbl != -1 && v.tbl < 2) {
    return changed == Key::ScToff ? Key::ScTbl : Key::ScToff;
  }
  if (hyst && v.hstrt != -1 && v.hend != -1 &&
      (v.hend - 3) + (v.hstrt + 1) > 16) {
    return changed == Key::ScHstrt ? Key::ScHend : Key::ScHstrt;
  }
  return Key::Count;
}

void Settings::unset(Key k) {
  const size_t i = static_cast<size_t>(k);
  if (i < kKeyCount) {
    value_[i] = kDefs[i].def;
    set_[i] = kDefs[i].hasDefault;
  }
}

bool Settings::require(const Key* keys, size_t n, Key& missing) const {
  SAFECRACKER_ASSERT(keys != nullptr && n > 0);
  if (keys == nullptr) {
    return true;
  }
  for (size_t i = 0; i < n; ++i) {
    if (!isSet(keys[i])) {
      missing = keys[i];
      return false;
    }
  }
  return true;
}

void Settings::load(SettingsStore& store) {
  for (size_t i = 0; i < kKeyCount; ++i) {
    if (kDefs[i].layer != Layer::Robot) {
      continue;
    }
    int32_t v = 0;
    if (store.get(kDefs[i].name, v)) {
      // A stored value outside the range is ignored: the key stays at its
      // default or not set.
      (void)set(static_cast<Key>(i), v);
    }
  }
}

Status Settings::save(Key k, SettingsStore& store) const {
  SAFECRACKER_ASSERT(k < Key::Count);
  const size_t i = static_cast<size_t>(k);
  if (i >= kKeyCount || kDefs[i].layer != Layer::Robot) {
    return Status::Invalid;
  }
  if (!set_[i]) {
    return store.remove(kDefs[i].name);
  }
  return store.put(kDefs[i].name, value_[i]);
}

}  // namespace safecracker
