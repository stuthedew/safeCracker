#include "safecracker/devices/hx711.h"

#include "safecracker/assert.h"

namespace safecracker {

// "When DOUT goes to low, it indicates data is ready for retrieval. By
// applying 25~27 positive clock pulses at the PD_SCK pin, data is shifted
// out from the DOUT output pin ... MSB bit first ... The 25th pulse at
// PD_SCK input will pull DOUT pin back to high" (p. 4).
Status Hx711::read(int32_t& counts) {
  if (pins_.doutHigh()) {
    return Status::NotReady;
  }
  uint32_t raw = 0;
  for (int i = 0; i < hx711::kDataBits; ++i) {
    raw = (raw << 1) | (pins_.pulse() ? 1u : 0u);
  }
  const bool endHigh = pins_.pulse();  // pulse 25
  SAFECRACKER_ASSERT(raw <= 0xFFFFFFu);
  counts = hx711::signExtend(raw);

  if (!restarted_) {
    restart();
  }
  if (pins_.nowUs() - restartUs_ < hx711::kSettlingUs) {
    return Status::NotReady;
  }
  // The checks of the design's step 6 that the driver can see. The third,
  // a new sample ready before this read ended, needs the data-ready
  // timestamp and the interrupt, so the Load cell task makes it.
  // With no excitation the bridge gives no signal at all, so this is the
  // sample's single cause, whatever its value.
  if (pins_.excitationLost()) {
    bad_.fetch_add(1);
    return Status::IoError;
  }
  const bool slipped = !endHigh;
  const bool saturated = raw == hx711::kRawMin || raw == hx711::kRawMax;
  if (slipped || saturated) {
    bad_.fetch_add(1);
    return Status::Invalid;
  }
  good_.fetch_add(1);
  return Status::Ok;
}

// Klipper's HX71x driver keeps reporting an error once one sample was bad,
// until the sensor is restarted (sensor_hx71x.c, "forever send errors until
// reset"). The self-test is as strict: one bad sample since the last
// self-test fails it.
Status Hx711::selfTest() {
  const uint32_t good = good_.exchange(0);
  const uint32_t bad = bad_.exchange(0);
  if (bad > 0) {
    return Status::Invalid;
  }
  return good > 0 ? Status::Ok : Status::Timeout;
}

}  // namespace safecracker
