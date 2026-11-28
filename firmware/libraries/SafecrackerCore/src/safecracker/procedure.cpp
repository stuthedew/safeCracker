#include "safecracker/procedure.h"

#include "safecracker/assert.h"

namespace safecracker {

namespace {

int32_t median(const int32_t* v, int n) {
  SAFECRACKER_ASSERT(v != nullptr);
  SAFECRACKER_ASSERT(n >= 1 && n <= kMaxReadings);
  int32_t sorted[kMaxReadings];
  for (int i = 0; i < n; ++i) {
    int j = i;
    while (j > 0 && sorted[j - 1] > v[i]) {
      sorted[j] = sorted[j - 1];
      --j;
    }
    sorted[j] = v[i];
  }
  if (n % 2 == 1) {
    return sorted[n / 2];
  }
  return static_cast<int32_t>(
      (static_cast<int64_t>(sorted[n / 2 - 1]) + sorted[n / 2]) / 2);
}

}  // namespace

Procedure::Procedure(const Settings& settings, Reporter& out,
                     const DialUnits& units)
    : settings_(settings), out_(out), units_(units) {}

void Procedure::start() {
  atMid_ = false;
  done_ = false;
  hold_ = nullptr;
  side_ = 0;
  index_ = 0;
  repeats_ = 0;
}

void Procedure::resume() {
  atMid_ = false;
  hold_ = nullptr;
}

// Each reading starts from the middle of the contact region and turns toward
// one side of it.
ProcStep Procedure::step() const {
  SAFECRACKER_ASSERT(side_ >= 0 && side_ <= 2);
  ProcStep st{};
  if (hold_ != nullptr) {
    st.kind = ProcStep::Kind::Hold;
    st.why = hold_;
  } else if (done_) {
    st.kind = ProcStep::Kind::Complete;
  } else if (!atMid_) {
    st.kind = ProcStep::Kind::GoToNumber;
    st.mnum = settings_.get(Key::CrMidMnum);
  } else {
    const int32_t span = settings_.get(Key::CrSpanMnum);
    st.kind = ProcStep::Kind::Reading;
    st.side = side_;
    st.travelMnum = side_ == 0 ? -span : span;
  }
  return st;
}

void Procedure::moveDone() {
  SAFECRACKER_ASSERT(!atMid_ && !done_ && hold_ == nullptr);
  atMid_ = true;
}

void Procedure::readingDone(const ReadingOutcome& o) {
  const int n = settings_.get(Key::ReadingsPerPoint);
  SAFECRACKER_ASSERT(side_ == 0 || side_ == 1);
  SAFECRACKER_ASSERT(index_ >= 0 && index_ < kMaxReadings);
  SAFECRACKER_ASSERT(n >= 1 && n <= kMaxReadings);
  out_.reading(side_, index_, o.fit, o.ok,
               o.ok ? units_.mdegToMnum(o.breakpointMdeg) : 0, o.seq);
  atMid_ = false;
  if (o.ok) {
    cp_[side_][index_++] = o.breakpointMdeg;
    repeats_ = 0;
  } else if (!o.contact || ++repeats_ > kMaxRepeats) {
    // Hold and ask on the dashboard. A reading that found no contact point
    // is not repeated: the same move would end the same way, and a CNC
    // controller reports a probing move that met nothing at once (Grbl alarm
    // 5, LinuxCNC G38.2, Klipper "No trigger on probe after full movement").
    // A reading whose fit is rejected is repeated first (kMaxRepeats).
    repeats_ = 0;
    out_.event("reading_rejected", o.seq);
    hold_ = kHoldReadingRejected;
    return;
  }
  if (index_ >= n) {
    index_ = 0;
    ++side_;
  }
  if (side_ >= 2) {
    // Keep the median of the readings on each side.
    out_.position(settings_.get(Key::CrMidMnum),
                  units_.mdegToMnum(median(cp_[0], n)),
                  units_.mdegToMnum(median(cp_[1], n)), o.seq);
    done_ = true;
  }
}

}  // namespace safecracker
