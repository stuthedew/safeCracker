#include "safecracker/wheel_id.h"

#include "safecracker/assert.h"

namespace safecracker {

WheelIdResult identifyWheel(const int32_t* width, const bool* tested, int n,
                            int32_t high, int32_t lowest) {
  SAFECRACKER_ASSERT(width != nullptr && tested != nullptr);
  SAFECRACKER_ASSERT(n >= kMinWheels && n <= kMaxWheels);
  WheelIdResult r{};
  // The same halfway level as lowPoint() (low_point.cpp).
  r.half = static_cast<int32_t>((static_cast<int64_t>(high) + lowest) / 2);
  int highCount = 0;
  for (int i = 0; i < n; ++i) {
    if (tested[i] && width[i] > r.half) {
      ++highCount;
      r.wheel = i + 1;
    }
  }
  r.clear = highCount == 1;
  if (!r.clear) {
    r.wheel = 0;
  }
  return r;
}

}  // namespace safecracker
