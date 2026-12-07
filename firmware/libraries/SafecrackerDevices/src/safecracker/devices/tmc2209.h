// TMC2209 stepper motor driver (BTT TMC2209 V1.3 module) and the step pulse
// generator, behind the StepperDriver interface of hal.h.
//
// Design: docs/firmware-architecture.md ("Step pulse generation", "Faults and
// stop", "SpreadCycle settings and motor current") and the work package note
// docs/firmware/motor-driver.md, which gives the source of every value here.
// Datasheet: TMC2209 rev 1.09 (2023-02-16), cited as "DS p. n".
//
// Plain C++: the chip is reached through Tmc2209Port and the pulses through
// StepGenerator. The robot implements both in safecracker/target_tmc2209.*,
// the host tests with a simulated chip. Has not run on a board.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "safecracker/hal.h"

namespace safecracker {

namespace tmc2209 {

// Register addresses (DS pp. 23-37).
constexpr uint8_t kGconf = 0x00;
constexpr uint8_t kGstat = 0x01;
constexpr uint8_t kIfcnt = 0x02;
constexpr uint8_t kOtpRead = 0x05;
constexpr uint8_t kIoin = 0x06;
constexpr uint8_t kIholdIrun = 0x10;
constexpr uint8_t kTcoolthrs = 0x14;
constexpr uint8_t kSgthrs = 0x40;
constexpr uint8_t kChopconf = 0x6C;
constexpr uint8_t kDrvStatus = 0x6F;

// Datagram framing (DS section 4.1, pp. 18-19): sync nibble %0101 with the
// reserved bits 0, "Bit 7 of the register address identifies a Read (0) or a
// Write (1) access", and replies go to address %11111111.
constexpr uint8_t kSync = 0x05;
constexpr uint8_t kWriteBit = 0x80;
constexpr uint8_t kMasterAddress = 0xFF;
constexpr size_t kWriteLength = 8;
constexpr size_t kReadLength = 4;
constexpr size_t kReplyLength = 8;

// GCONF bits (DS p. 23).
constexpr uint32_t kGconfEnSpreadCycle = 1u << 2;
constexpr uint32_t kGconfPdnDisable = 1u << 6;
constexpr uint32_t kGconfMultistepFilt = 1u << 8;
// GSTAT bits (DS p. 24).
// IOIN (DS p. 25): "VERSION: 0x21=first version of the IC" in bits 31..24,
// and the level of the SPREAD pin in bit 8.
constexpr int kIoinVersionShift = 24;
constexpr uint32_t kVersion = 0x21;
constexpr uint32_t kIoinSpread = 1u << 8;
constexpr uint32_t kGstatReset = 1u << 0;
constexpr uint32_t kGstatDrvErr = 1u << 1;
constexpr uint32_t kGstatUvCp = 1u << 2;
// CHOPCONF fields (DS pp. 33-34).
constexpr uint32_t kChopconfIntpol = 1u << 28;
constexpr int kChopconfVsenseShift = 17;
constexpr int kChopconfTblShift = 15;
constexpr int kChopconfHendShift = 7;
constexpr int kChopconfHstrtShift = 4;

// CRC8-ATM with initial value 0, applied LSB first (DS section 4.2, p. 20).
uint8_t crc8(const uint8_t* data, size_t len);
void encodeWrite(uint8_t node, uint8_t reg, uint32_t value,
                 uint8_t (&out)[kWriteLength]);
void encodeRead(uint8_t node, uint8_t reg, uint8_t (&out)[kReadLength]);
// True when `in` is a well-formed reply to a read of `reg`.
bool decodeReply(const uint8_t (&in)[kReplyLength], uint8_t reg,
                 uint32_t& value);

// The chip's own power-up values of the settings that may be left at -1,
// decoded from OTP_READ (DS pp. 26-27).
struct ChipDefaults {
  int32_t toff;
  int32_t tbl;
  int32_t hstrt;
  int32_t hend;
  int32_t iholddelay;
};
ChipDefaults defaultsFromOtp(uint32_t otpRead);

// Current scale bits (DS section 9, p. 53), chosen as Klipper does
// (tmc2130.py, TMCCurrentHelper._calc_current).
struct CurrentBits {
  bool vsense;
  uint32_t irun;
  uint32_t ihold;
};
// False when the run current is above the full scale of the sense resistor.
bool currentBits(int32_t runMa, int32_t holdMa, int32_t senseMilliohm,
                 CurrentBits& out);
// The largest run current currentBits() accepts, in mA, so that the Core
// can refuse a larger setting when it is set.
int32_t maxRunCurrentMa(int32_t senseMilliohm);

}  // namespace tmc2209

// The chip's single-wire UART, the enable line and the module's two inputs.
// On the board TX reaches the UART pin through 1 kOhm and RX sits on the pin
// itself, so every byte sent is also received (DS Figure 4.1, p. 20).
class Tmc2209Port {
 public:
  virtual ~Tmc2209Port() = default;
  // Drops any bytes already received.
  virtual void discardInput() = 0;
  // Keeps the line idle for the chip's failure recovery time, 12 bit times:
  // after an error "the transmission needs to be restarted after a failure
  // recovery time of minimum 12 bit times of bus idle time" (DS p. 18).
  virtual void waitIdle() = 0;
  // Sends the bytes and returns once the last stop bit has left.
  virtual void send(const uint8_t* data, size_t len) = 0;
  // Reads up to `len` bytes, waiting at most `timeoutUs` for each. Returns
  // the number of bytes read.
  virtual size_t receive(uint8_t* out, size_t len, uint32_t timeoutUs) = 0;
  // Drives the driver's enable line: true = enabled (ENN low).
  virtual void setEnable(bool enabled) = 0;
  // The enable line behind the Stop button's first contact, read back (D8).
  virtual bool enableLineHigh() = 0;
  // The motor supply divider's output at the pin (A0), in millivolts, or -1
  // if the reading failed.
  virtual int32_t supplySenseMv() = 0;
  // The DIAG output (A2).
  virtual bool diagHigh() = 0;
};

// Step pulse generator (FastAccelStepper on the robot). The method names
// follow FastAccelStepper.
class StepGenerator {
 public:
  virtual ~StepGenerator() = default;
  // False when initialization did not get the pulse peripheral it asked for.
  virtual bool ready() const = 0;
  // Both take effect on a move that is already under way, without
  // restarting it or changing its target: the Core changes the speed at
  // the end of a reversal zone and when the rapid speed drops.
  virtual Status setSpeedInMilliHz(uint32_t mHz) = 0;
  virtual Status setAcceleration(uint32_t stepsPerS2) = 0;
  virtual Status move(int32_t steps) = 0;
  virtual Status run(bool forward) = 0;
  virtual void stopMove() = 0;
  // forceStopAndNewPosition(): no further step is issued.
  virtual void forceStop() = 0;
  virtual bool isRunning() const = 0;
  // Steps that have left the step pin, counted up or down by the direction
  // pin, from a hardware pulse counter that accumulates over its limits.
  virtual int32_t pulseCount() const = 0;
};

// What the circuit board fixes (safecracker/board_nano_carrier.h).
struct Tmc2209Board {
  uint8_t address;        // UART node address from MS1 and MS2
  int32_t senseMilliohm;  // the module's sense resistors
  int32_t supplyDivider;  // motor supply / pin voltage at A0
};

class Tmc2209 : public StepperDriver {
 public:
  // TMCStepper waits 5 ms for a reply (abort_window in TMCStepper.h);
  // Klipper tries every register access 5 times (tmc_uart.py).
  static constexpr uint32_t kReplyTimeoutUs = 5000;
  static constexpr int kAttempts = 5;
  // RepRapFirmware's driver supply levels (Platform.cpp, lines 141-142):
  // drivers are unusable below 9.5 V and initialised again from 10.0 V.
  static constexpr int32_t kSupplyLowMv = 9500;
  static constexpr int32_t kSupplyOkMv = 10000;

  Tmc2209(Tmc2209Port& port, StepGenerator& steps, const Tmc2209Board& board);

  // One register access with retries. A write is confirmed through IFCNT.
  // Timeout: the driver did not answer at all.
  Status readRegister(uint8_t reg, uint32_t& value);
  Status writeRegister(uint8_t reg, uint32_t value);
  // The host's register read: only the registers the datasheet marks R or
  // RW (DS section 5, "Register Map"; the same 15 as Klipper's ReadRegisters
  // in tmc2208.py and tmc2209.py). Procedure task only.
  Status readDriverRegister(uint8_t reg, uint32_t& value) override;
  static bool readable(uint8_t reg);

  // On-target check of the DIAG wire only: makes StallGuard report a stall
  // on every full step while the motor turns in StealthChop, so DIAG goes
  // high. configure() turns it off again.
  Status setStallOutputTest(bool on) override;
  bool diagHigh() override { return port_.diagHigh(); }
  // The motor supply from the last stopButtonPressed(), in millivolts.
  int32_t supplyMv() const override { return supplyMv_.load(); }
  Status chopperDefaults(ChopperDefaults& out) override;
  // The SPREAD pin's level from the last configure() that read IOIN. A high
  // level inverts en_SpreadCycle (DS p. 23); configure() allows for it.
  bool spreadPinHigh() const { return spreadPin_; }

 protected:
  Status doConfigure(const DriverConfig& c) override;
  Status readDefaults(tmc2209::ChipDefaults& d);
  Status doEnable() override;
  void doDisable() override;
  Status doSetSpeed(uint32_t mHz) override;
  Status doSetAcceleration(uint32_t stepsPerS2) override;
  Status doMove(int32_t steps) override;
  Status doRun(bool forward) override;
  void doStopMove() override;
  void doForceStop() override;
  bool doIsRunning() const override;
  int32_t doPulsePosition() const override;
  Status doReadStatus(DriverStatus& out) override;
  bool doStopButtonPressed() override;
  const char* doStopCause() const override { return stopCause_.load(); }
  const char* doCommProblem() const override { return commProblem_.load(); }

 private:
  Status readOnce(uint8_t reg, uint32_t& value);
  bool sendChecked(const uint8_t* data, size_t len);
  Status clearGstat();
  Status readIdentity();
  Status writeConfig(const DriverConfig& c, const tmc2209::ChipDefaults& d,
                     const tmc2209::CurrentBits& cb);

  Tmc2209Port& port_;
  StepGenerator& steps_;
  Tmc2209Board board_;
  // From the last OTP_READ that succeeded. Used by the Machine's task only.
  tmc2209::ChipDefaults defaults_{};
  bool defaultsKnown_ = false;
  int ifcnt_ = -1;  // last IFCNT read, -1 = unknown
  bool spreadPin_ = false;
  std::atomic<bool> enableCommanded_{false};
  bool supplyLow_ = true;  // until a reading shows 10.0 V
  std::atomic<const char*> stopCause_{nullptr};
  // Why the last register access failed (StepperDriver::commProblem).
  std::atomic<const char*> commProblem_{nullptr};
  std::atomic<int32_t> supplyMv_{-1};
};

}  // namespace safecracker
