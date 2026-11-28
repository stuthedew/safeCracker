// Target layer of the sample log. See target_fram.h.
#include "target_fram.h"

#include <Arduino.h>
#include <SPI.h>
#include <esp_random.h>

#include "board_nano_carrier.h"

namespace target {

namespace {

// SPI mode 0, most significant bit first (MB85RS2MTA datasheet
// DS501-00032-6v1-E, p. 1 and the timing diagrams on pp. 6-9).
SPISettings framSettings() {
  return SPISettings(board::kFramSpiHz, MSBFIRST, SPI_MODE0);
}

void select() {
  SPI.beginTransaction(framSettings());
  digitalWrite(board::kPinFramSelect, LOW);
}

void deselect() {
  digitalWrite(board::kPinFramSelect, HIGH);
  SPI.endTransaction();
}

}  // namespace

void SpiFramBus::begin() {
  pinMode(board::kPinFramSelect, OUTPUT);
  digitalWrite(board::kPinFramSelect, HIGH);
  SPI.begin();  // SCK D13, CIPO D12, COPI D11: the board's defaults
}

safecracker::Status SpiFramBus::write(const uint8_t* head, size_t headLen,
                                      const uint8_t* data, size_t dataLen) {
  select();
  SPI.writeBytes(head, headLen);
  if (data != nullptr && dataLen > 0) {
    SPI.writeBytes(data, dataLen);
  }
  deselect();
  return safecracker::Status::Ok;
}

safecracker::Status SpiFramBus::read(const uint8_t* head, size_t headLen,
                                     uint8_t* out, size_t len) {
  select();
  SPI.writeBytes(head, headLen);
  // A null data pointer clocks out 0xFF while reading (esp32-hal-spi.c,
  // spiTransferBytesNL).
  SPI.transferBytes(nullptr, out, len);
  deselect();
  return safecracker::Status::Ok;
}

uint32_t ringId() { return esp_random(); }

}  // namespace target
