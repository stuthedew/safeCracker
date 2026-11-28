// Simulation layer: what a failed assertion does on the host.
#include <stdio.h>
#include <stdlib.h>

#include "safecracker/assert.h"

namespace safecracker {

void assertFailed(const char* file, int line) {
  (void)fprintf(stderr, "assertion failed: %s:%d\n", file, line);
  abort();
}

}  // namespace safecracker
