#include "safecracker/devices/hx711_reader.h"

#include "safecracker/assert.h"

namespace safecracker {

void Hx711Reader::takeMissed() {
  SAFECRACKER_ASSERT(!waits_);
  if (!adc_.dataReady()) {
    return;
  }
  ready_.interruptOff();
  waits_ = true;
  // The edge may have come after the caller last asked and before the
  // interrupt went off. It then has its own time.
  late_ = !ready_.takeEdge(false, tUs_);
  if (late_) {
    tUs_ = ready_.nowUs();
  }
}

int Hx711Reader::pass() {
  if (!waits_) {
    waits_ = ready_.takeEdge(true, tUs_);
    late_ = false;
    if (!waits_) {
      takeMissed();
    }
  }
  int reads = 0;
  while (waits_ && reads < kMaxReadsPerPass) {
    const int64_t tUs = tUs_;
    const bool late = late_;
    // Steps 3 and 4. The interrupt is off: its own edge turned it off, or
    // takeMissed() did.
    int32_t counts = 0;
    const Status st = adc_.read(counts);
    ++reads;
    // Step 5. DOUT is sampled before the report is asked for: low with no
    // report means the edge came while the interrupt was off, that is
    // before this read finished, which makes this sample a bad one (step
    // 6, second check). Low with a report means it came afterwards.
    ready_.interruptOn();
    const bool low = adc_.dataReady();
    waits_ = ready_.takeEdge(false, tUs_);
    late_ = false;
    const bool overrun = low && !waits_;
    if (overrun) {
      takeMissed();
    }
    // NotReady: DOUT was high after all, or the chip is still settling.
    if (st != Status::NotReady) {
      sink_.onLoadCell(tUs, overrun ? Status::Invalid : st, counts, late);
    }
  }
  return reads;
}

}  // namespace safecracker
