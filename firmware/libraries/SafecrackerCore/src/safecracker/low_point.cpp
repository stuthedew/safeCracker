#include "safecracker/low_point.h"

#include "safecracker/assert.h"

namespace safecracker {

int32_t graphMedian(const int32_t* width, int n) {
  SAFECRACKER_ASSERT(width != nullptr);
  SAFECRACKER_ASSERT(n >= 1 && n <= kMaxGraph);
  int32_t sorted[kMaxGraph];
  for (int i = 0; i < n; ++i) {
    int j = i;
    while (j > 0 && sorted[j - 1] > width[i]) {
      sorted[j] = sorted[j - 1];
      --j;
    }
    sorted[j] = width[i];
  }
  if (n % 2 == 1) {
    return sorted[n / 2];
  }
  return static_cast<int32_t>(
      (static_cast<int64_t>(sorted[n / 2 - 1]) + sorted[n / 2]) / 2);
}

int32_t graphMad(const int32_t* width, int n, int32_t median) {
  SAFECRACKER_ASSERT(width != nullptr);
  SAFECRACKER_ASSERT(n >= 1 && n <= kMaxGraph);
  int32_t dev[kMaxGraph];
  for (int i = 0; i < n; ++i) {
    const int64_t d = static_cast<int64_t>(width[i]) - median;
    dev[i] = static_cast<int32_t>(d < 0 ? -d : d);
  }
  return graphMedian(dev, n);
}

bool standsOut(int32_t below, int32_t mad) {
  SAFECRACKER_ASSERT(mad >= 0);
  // 0.6745 * below / mad > 3.5, without the division.
  return below > 0 &&
         static_cast<int64_t>(below) * 6745 > static_cast<int64_t>(mad) * 35000;
}

LowPoint lowPoint(const int32_t* width, int n, bool round, int32_t high,
                  int32_t mad) {
  SAFECRACKER_ASSERT(width != nullptr);
  SAFECRACKER_ASSERT(n >= 1 && n <= kMaxGraph);
  LowPoint r{};
  int at = 0;
  for (int i = 1; i < n; ++i) {
    at = width[i] < width[at] ? i : at;
  }
  r.high = high;
  r.lowest = width[at];
  if (r.lowest >= high || !standsOut(high - r.lowest, mad)) {
    return r;
  }
  r.found = true;
  const int64_t half = (static_cast<int64_t>(high) + r.lowest) / 2;
  // The run of positions at or below the half level, either side of the
  // narrowest one. Round the dial it is never longer than the graph.
  int first = at;
  int last = at;
  while (last - first < n - 1) {
    const int next = last + 1;
    if ((!round && next >= n) || width[next % n] > half) {
      break;
    }
    last = next;
  }
  while (last - first < n - 1) {
    const int before = first - 1;
    if ((!round && before < 0) || width[(before + n) % n] > half) {
      break;
    }
    first = before;
  }
  r.centre2 = first + last;
  return r;
}

}  // namespace safecracker
