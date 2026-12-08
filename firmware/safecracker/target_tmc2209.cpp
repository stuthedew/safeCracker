// Target layer of the motor driver package. See target_tmc2209.h.
#include "target_tmc2209.h"

#include <driver/gpio.h>

#include "board_nano_carrier.h"

namespace target {

namespace {

safecracker::Status fromLibrary(int code) {
  return code == 0 ? safecracker::Status::Ok : safecracker::Status::Invalid;
}

}  // namespace

// ------------------------------------------------------------------ UART

void Tmc2209Uart::begin() {
  // Until this runs the pin is an input and the board's pull-up holds the
  // EN line at the disabled level. The level is written straight after
  // pinMode, as in target_bringup.h.
  pinMode(board::kPinEnableCommand, OUTPUT);
  digitalWrite(board::kPinEnableCommand, HIGH);
  enableGpio_ = digitalPinToGPIONumber(board::kPinEnableCommand);
  pinMode(board::kPinEnableSense, INPUT);
  pinMode(board::kPinDriverDiag, INPUT);
  // ATTEN2, 0 to 1600 mV with a total error of 10 mV (ESP32-S3 datasheet
  // v2.2, Table 5-6): the 9.5 V and 10.0 V levels are 864 and 909 mV at
  // the pin, and a 12 V supply is 1091 mV. The Arduino core calls it 6 dB.
  // It is set for all pins and not for this one: core 3.3.13 changes one
  // pin's attenuation only after that pin's first read ("Pin is not
  // configured as analog channel" otherwise), and analogReadMilliVolts
  // converts with the attenuation set for all pins whatever the pin's own
  // is (esp32-hal-adc.c, __analogChannelConfig and __analogReadMilliVolts).
  // The load cell's excitation sense (target_hx711.cpp) is read with the
  // same setting, so this must run before GpioHx711Pins::begin().
  analogSetAttenuation(ADC_6db);
  // The first read creates the converter and its calibration, which
  // allocate. It is taken here, at initialization (Power of Ten, rule 3).
  (void)analogReadMilliVolts(board::kPinMotorSupplySense);
  // HardwareSerial::begin converts Arduino pin numbers itself.
  Serial1.begin(kBaud, SERIAL_8N1, board::kPinDriverUartRx,
                board::kPinDriverUartTx);
}

void Tmc2209Uart::discardInput() {
  while (Serial1.available() > 0) {
    (void)Serial1.read();
  }
}

// 12 bit times, rounded up: 105 us at 115,200 baud (DS p. 18).
void Tmc2209Uart::waitIdle() {
  constexpr uint32_t kIdleUs = (12u * 1000000u + kBaud - 1) / kBaud;
  delayMicroseconds(kIdleUs);
}

void Tmc2209Uart::send(const uint8_t* data, size_t len) {
  (void)Serial1.write(data, len);
  Serial1.flush();  // returns when the last bit has left
}

size_t Tmc2209Uart::receive(uint8_t* out, size_t len, uint32_t timeoutUs) {
  size_t n = 0;
  int64_t last = esp_timer_get_time();
  while (n < len) {
    if (Serial1.available() > 0) {
      out[n++] = static_cast<uint8_t>(Serial1.read());
      last = esp_timer_get_time();
    } else if (esp_timer_get_time() - last > timeoutUs) {
      break;
    } else {
      taskYIELD();
    }
  }
  return n;
}

// gpio_set_level, as the design's fault reaction step 2 names it: callable
// from any task.
void Tmc2209Uart::setEnable(bool enabled) {
  if (enableGpio_ >= 0) {
    (void)gpio_set_level(static_cast<gpio_num_t>(enableGpio_), enabled ? 0 : 1);
  }
}

bool Tmc2209Uart::enableLineHigh() {
  return digitalRead(board::kPinEnableSense) == HIGH;
}

// analogReadMilliVolts applies the chip's calibration. It returns 0 when
// the read fails, which the driver module reads as no supply.
int32_t Tmc2209Uart::supplySenseMv() {
  return static_cast<int32_t>(
      analogReadMilliVolts(board::kPinMotorSupplySense));
}

bool Tmc2209Uart::diagHigh() {
  return digitalRead(board::kPinDriverDiag) == HIGH;
}

// ----------------------------------------------------------- step pulses

bool FasStepGenerator::begin() {
  engine_.init(1);  // the library's task on core 1
  const int stepGpio = digitalPinToGPIONumber(board::kPinStep);
  const int dirGpio = digitalPinToGPIONumber(board::kPinDir);
  FastAccelStepper* s =
      engine_.stepperConnectToPin(static_cast<uint8_t>(stepGpio), DRIVER_RMT);
  if (s == nullptr || s->driverType() != DRIVER_RMT) {
    return false;
  }
  s->setDirectionPin(static_cast<uint8_t>(dirGpio));
  if (!startPulseCounter(stepGpio, dirGpio)) {
    return false;
  }
  stepper_ = s;
  return true;
}

// One PCNT unit counts rising edges of the step pin, up while the
// direction pin is high and down while it is low, as FastAccelStepper's own
// counter does with setDirectionPin's default. On ESP-IDF 5.5,
// pcnt_new_channel() only adds the input path to a pin and leaves its
// output alone (esp_driver_pcnt/src/pulse_cnt.c), so it is created after
// the step and direction pins are outputs. accum_count with watch points
// at both limits keeps counting past the 16-bit range (ESP-IDF PCNT guide,
// "Compensate Overflow Loss").
bool FasStepGenerator::startPulseCounter(int stepGpio, int dirGpio) {
  pcnt_unit_config_t unitConfig = {};
  unitConfig.low_limit = -32768;
  unitConfig.high_limit = 32767;
  unitConfig.flags.accum_count = 1;
  pcnt_unit_handle_t unit = nullptr;
  if (pcnt_new_unit(&unitConfig, &unit) != ESP_OK) {
    return false;
  }
  pcnt_chan_config_t chanConfig = {};
  chanConfig.edge_gpio_num = stepGpio;
  chanConfig.level_gpio_num = dirGpio;
  pcnt_channel_handle_t chan = nullptr;
  const bool ok =
      pcnt_new_channel(unit, &chanConfig, &chan) == ESP_OK &&
      pcnt_channel_set_edge_action(chan, PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                                   PCNT_CHANNEL_EDGE_ACTION_HOLD) == ESP_OK &&
      pcnt_channel_set_level_action(chan, PCNT_CHANNEL_LEVEL_ACTION_KEEP,
                                    PCNT_CHANNEL_LEVEL_ACTION_INVERSE) ==
          ESP_OK &&
      pcnt_unit_add_watch_point(unit, unitConfig.low_limit) == ESP_OK &&
      pcnt_unit_add_watch_point(unit, unitConfig.high_limit) == ESP_OK &&
      pcnt_unit_enable(unit) == ESP_OK &&
      pcnt_unit_clear_count(unit) == ESP_OK && pcnt_unit_start(unit) == ESP_OK;
  if (ok) {
    pcnt_ = unit;
  }
  return ok;
}

// "The new value will be used only after call of these functions: move(),
// moveTo(), runForward(), runBackward(), applySpeedAcceleration(),
// moveByAcceleration()" and "no update on stopMove()" (FastAccelStepper.h).
// So a running move gets applySpeedAcceleration(), unless it is stopping.
void FasStepGenerator::applyIfMoving() {
  if (stepper_->isRunning() && !stepper_->isStopping()) {
    stepper_->applySpeedAcceleration();
  }
}

safecracker::Status FasStepGenerator::setSpeedInMilliHz(uint32_t mHz) {
  if (!ready()) {
    return safecracker::Status::IoError;
  }
  const safecracker::Status s = fromLibrary(stepper_->setSpeedInMilliHz(mHz));
  if (s == safecracker::Status::Ok) {
    applyIfMoving();
  }
  return s;
}

safecracker::Status FasStepGenerator::setAcceleration(uint32_t stepsPerS2) {
  if (!ready()) {
    return safecracker::Status::IoError;
  }
  if (stepsPerS2 > INT32_MAX) {
    return safecracker::Status::Invalid;
  }
  const safecracker::Status s =
      fromLibrary(stepper_->setAcceleration(static_cast<int32_t>(stepsPerS2)));
  if (s == safecracker::Status::Ok) {
    applyIfMoving();
  }
  return s;
}

safecracker::Status FasStepGenerator::move(int32_t steps) {
  return ready() ? fromLibrary(static_cast<int>(stepper_->move(steps)))
                 : safecracker::Status::IoError;
}

safecracker::Status FasStepGenerator::run(bool forward) {
  if (!ready()) {
    return safecracker::Status::IoError;
  }
  const MoveResultCode r =
      forward ? stepper_->runForward() : stepper_->runBackward();
  return fromLibrary(static_cast<int>(r));
}

void FasStepGenerator::stopMove() {
  if (ready()) {
    stepper_->stopMove();
  }
}

// "No further step will be issued" (FastAccelStepper.h). The library's
// position is not used: the dial angle comes from the encoder and the
// commanded position from the pulse counter.
void FasStepGenerator::forceStop() {
  if (ready()) {
    stepper_->forceStopAndNewPosition(0);
  }
}

bool FasStepGenerator::isRunning() const {
  return ready() && stepper_->isRunning();
}

// pcnt_unit_get_count "is allowed to run within ISR context" (pulse_cnt.h),
// so the Encoder and Procedure tasks may both call it.
int32_t FasStepGenerator::pulseCount() const {
  int count = 0;
  if (pcnt_ == nullptr || pcnt_unit_get_count(pcnt_, &count) != ESP_OK) {
    return 0;
  }
  return static_cast<int32_t>(count);
}

// -------------------------------------------------------------- together

MotorDriver::MotorDriver()
    : driver_(uart_, steps_,
              safecracker::Tmc2209Board{board::kDriverUartAddress,
                                        board::kDriverSenseMilliohm,
                                        board::kMotorSupplyDivider}) {}

bool MotorDriver::begin() {
  uart_.begin();
  return steps_.begin();
}

}  // namespace target
