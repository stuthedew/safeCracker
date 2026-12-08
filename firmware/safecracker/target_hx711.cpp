#include "target_hx711.h"

#include "board_nano_carrier.h"

namespace target {

// RATE high selects 80 samples/s (HX711 datasheet V2.0, p. 2, pin 15); the
// board also pulls it up through R4. "When PD_SCK pin changes from low to
// high and stays at high for longer than 60 us, HX711 enters power down
// mode", and low again returns it to normal operation (p. 5). Klipper's
// driver holds PD_SCK high until it starts measuring
// (sensor_hx71x.c, command_config_hx71x). 1 ms is the shortest delay()
// step and is well over 60 us.
//
// DOUT has the processor's pull-up on, so that with no HX711 connected the
// pin reads high, "not ready", and does not pick up noise that would look
// like samples. Klipper sets it (sensor_hx71x.c, gpio_in_setup(args[2], 1);
// the second argument is pull_up, generic/gpio.h) and so does Rob Tillaart's
// HX711 library (HX711.cpp, INPUT_PULLUP). bogde/HX711 sets it too, except
// on Espressif chips, with the comment "ESP8266 doesn't read values between
// 0x20000 and 0x30000 when DOUT is pulled up" (HX711.cpp). This chip is an
// ESP32-S3, not an ESP8266; on-target check 7 of docs/firmware/sensors.md
// reads that range with the pull-up on.
void GpioHx711Pins::begin() {
  pinMode(board::kPinHxRate, OUTPUT);
  digitalWrite(board::kPinHxRate, HIGH);
  pinMode(board::kPinHxDout, INPUT_PULLUP);
  pinMode(board::kPinHxSck, OUTPUT);
  digitalWrite(board::kPinHxSck, HIGH);
  delay(1);
  digitalWrite(board::kPinHxSck, LOW);
  // The excitation sense is read with the attenuation the motor driver
  // module set for all pins before this runs (6 dB, ATTEN2, total error
  // 10 mV: target_tmc2209.cpp). The first read configures the pin as an
  // analog channel and allocates, so it is taken here, at initialization.
  (void)analogReadMilliVolts(board::kPinLcExcitationSense);
}

bool GpioHx711Pins::doutHigh() {
  return digitalRead(board::kPinHxDout) == HIGH;
}

// The high phase runs inside a spinlock critical section, which also masks
// interrupts on this core, so no interrupt can stretch it past the 60 us
// that powers the chip down. Klipper turns interrupts off for each pulse the
// same way (sensor_hx71x.c, hx71x_raw_read). High and low phases are 1 us,
// the datasheet's typical value (p. 5, T3 and T4: 0.2 us minimum, high at
// most 50 us). DOUT is read after the falling edge, as Klipper does; it
// holds its bit until the next rising edge (p. 5, Fig. 2).
bool GpioHx711Pins::pulse() {
  portENTER_CRITICAL(&mux_);
  digitalWrite(board::kPinHxSck, HIGH);
  delayMicroseconds(1);
  digitalWrite(board::kPinHxSck, LOW);
  portEXIT_CRITICAL(&mux_);
  delayMicroseconds(1);
  return digitalRead(board::kPinHxDout) == HIGH;
}

int64_t GpioHx711Pins::nowUs() { return esp_timer_get_time(); }

// analogReadMilliVolts applies the chip's calibration
// (esp32-hal-adc.c, __analogReadMilliVolts). Read once per sample, in the
// Load cell task, after the sample's 25 pulses.
bool GpioHx711Pins::excitationLost() {
  return static_cast<int>(analogReadMilliVolts(board::kPinLcExcitationSense)) <
         board::kLcExcitationMinMv;
}

}  // namespace target
