// Core layer of the safeCracker firmware (docs/firmware-architecture.md,
// "Module structure and testing"). Includes no Arduino, ESP-IDF or FreeRTOS
// header, so it compiles unchanged for the robot and for the host.
#pragma once
#include "sc/assert.h"
#include "sc/faults.h"
#include "sc/fit.h"
#include "sc/hal.h"
#include "sc/improv_serial.h"
#include "sc/links.h"
#include "sc/machine.h"
#include "sc/packml.h"
#include "sc/protocol.h"
#include "sc/sampler.h"
#include "sc/settings.h"
