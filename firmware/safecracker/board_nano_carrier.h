// Board configuration: the pin map and the values the circuit board fixes.
// One header per board (grblHAL keeps its pin maps the same way). Source:
// circuit board document, section 3, and its drawings of 28 Nov 2026. The
// board is not built yet, so this is not final. Pins are added here with the
// driver that uses them.
#pragma once
#include <Arduino.h>
#include <SafecrackerCore.h>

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
// The motor, the driver and the supply at the driver, for the torque-limited
// rapid speed (dial speeds document).
constexpr safecracker::MotorModel kMotor = safecracker::kMotor17Hs19OnTmc2209;

// ---- Sensors work package (docs/firmware/sensors.md)
// AS5600 dial angle sensor on the Qwiic connector J8: I2C on A4 (SDA) and
// A5 (SCL), 4.7 kOhm pull-ups R7 and R8 to 3.3 V (circuit board drawings
// v6, frames 4 and 9). A4 and A5 are also the core's default SDA and SCL
// (variants/arduino_nano_nora/pins_arduino.h).
constexpr uint8_t kPinI2cSda = A4;
constexpr uint8_t kPinI2cScl = A5;
// 400 kHz, the clock the design's read time (about 118 us) assumes
// (docs/firmware-architecture.md, Numbers). The AS5600 takes up to 1 MHz
// (AS5600 datasheet v1-02, p. 12).
constexpr uint32_t kI2cClockHz = 400000;

// HX711 load cell amplifier U5 (board drawings v6, frames 4 and 7): DOUT on
// D6, PD_SCK on D7, RATE on D9 with the 10 kOhm pull-up R4. XI is grounded,
// so the internal oscillator runs: RATE high = 80 samples/s (HX711
// datasheet V2.0, p. 2).
constexpr uint8_t kPinHxDout = D6;
constexpr uint8_t kPinHxSck = D7;
constexpr uint8_t kPinHxRate = D9;
// Load cell excitation sense (breadboard, docs/breadboard-wiring.md, wires
// 5a and 5b): a 22 Ohm resistor carries the bridge current from the load
// cell's E- wire to the HX711's E-, and A1 reads the drop across it, 58 to
// 69 mV for AVDD 2.7 to 3.2 V with the TAL221's 1,000 Ohm bridge. A broken
// E+ or E- wire stops the current and A1 reads 0 V. A1 is GPIO2 on ADC1,
// which Wi-Fi does not use (Nano ESP32 full pinout). The carrier board needs
// the same circuit before it runs this firmware: without it A1 floats.
constexpr uint8_t kPinLcExcitationSense = A1;
// Below this the excitation counts as lost: half the lowest healthy drop,
// 58 mV. The 29 mV margin each side is about three times the converter's
// 10 mV total error at the attenuation the firmware uses (ESP32-S3
// datasheet v2.2, Table 5-6, ATTEN2; target_tmc2209.cpp).
constexpr int kLcExcitationMinMv = 29;

// Sample log: MB85RS2MTA FRAM on the Nano's default SPI bus, D11 data out
// (COPI), D12 data in (CIPO), D13 clock (circuit board document, pin
// table). Chip select has a 10 kOhm pull-up on the board, so the chip stays
// deselected while the Nano starts. WP and HOLD are tied to 3.3 V.
constexpr uint8_t kPinFramSelect = D10;
// 8 MHz: the chip takes up to 40 MHz at 2.7 to 3.6 V (datasheet
// DS501-00032-6v1-E, p. 14); ESP-IDF advises tuning the input delay only
// above 8 MHz. See docs/firmware/sample-log.md.
constexpr uint32_t kFramSpiHz = 8000000;

// ---- Motor driver work package (docs/firmware/motor-driver.md)
// Circuit board drawings v6 of 28 Nov 2026:
// DRV_STEP on D2, DRV_DIR on D3, DRV_UART on D0/RX, UART_TX on D1/TX
// through R5 (1 kOhm) to the same line, DRV_DIAG on A2 through R11 (1 kOhm).
constexpr uint8_t kPinStep = D2;
constexpr uint8_t kPinDir = D3;
constexpr uint8_t kPinDriverUartRx = D0;
constexpr uint8_t kPinDriverUartTx = D1;
constexpr uint8_t kPinDriverDiag = A2;
// "Our 2209 drivers utilise 110 mOhm RSENSE resistors"
// (https://global.bttwiki.com/TMC2209.html).
constexpr int32_t kDriverSenseMilliohm = 110;

}  // namespace board
