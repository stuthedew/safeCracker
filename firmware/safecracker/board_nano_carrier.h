// Board configuration: the pin map and the values the circuit board fixes.
// One header per board (grblHAL keeps its pin maps the same way). Source:
// circuit board document, section 3, and its drawings of 28 Nov 2026. The
// board is not built yet, so this is not final. Pins are added here with the
// driver that uses them.
#pragma once
#include <Arduino.h>

namespace board {

// Drives the EN_CMD net, which reaches the TMC2209's ENN pin through the
// latching Stop button. HIGH = driver disabled (ENN high switches the power
// stage off, TMC2209 datasheet rev 1.09, p. 10).
constexpr uint8_t kPinEnableCommand = D4;
// Reads the DRV_EN net after the Stop button.
constexpr uint8_t kPinEnableSense = D8;
// Reads the driver's motor supply (VM) after the Stop button's second
// contact, through R9 (100 kOhm) over R10 (10 kOhm): the pin sees VM / 11.
// A0 is on ADC1, which Wi-Fi does not use (circuit board document, section
// 6). This is how the firmware sees the button while the driver is disabled.
constexpr uint8_t kPinMotorSupplySense = A0;
constexpr int32_t kMotorSupplyDivider = 11;
// MS1 and MS2 are tied to 3.3 V: UART address 3 and 16 microsteps after a
// driver reset (datasheet p. 15).
constexpr uint8_t kDriverUartAddress = 3;
constexpr int32_t kMotorFullSteps = 200;
constexpr int32_t kMicrosteps = 16;
constexpr int32_t kStepsPerRev = kMotorFullSteps * kMicrosteps;

// Sample log: MB85RS2MTA FRAM on the Nano's default SPI bus, D11 data out
// (COPI), D12 data in (CIPO), D13 clock (circuit board document, pin
// table). Chip select has a 10 kOhm pull-up on the board, so the chip stays
// deselected while the Nano starts. WP and HOLD are tied to 3.3 V.
constexpr uint8_t kPinFramSelect = D10;
// 8 MHz: the chip takes up to 40 MHz at 2.7 to 3.6 V (datasheet
// DS501-00032-6v1-E, p. 14); ESP-IDF advises tuning the input delay only
// above 8 MHz. See docs/firmware/sample-log.md.
constexpr uint32_t kFramSpiHz = 8000000;

}  // namespace board
