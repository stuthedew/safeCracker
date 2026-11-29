// Core layer of the safeCracker firmware (docs/firmware-architecture.md,
// "Module structure and testing"). Includes no Arduino, ESP-IDF or FreeRTOS
// header, so it compiles unchanged for the robot and for the host.
#pragma once
#include "safecracker/angle_source.h"
#include "safecracker/assert.h"
#include "safecracker/assert_record.h"
#include "safecracker/credentials.h"
#include "safecracker/faults.h"
#include "safecracker/fit.h"
#include "safecracker/hal.h"
#include "safecracker/host_name.h"
#include "safecracker/improv_serial.h"
#include "safecracker/links.h"
#include "safecracker/machine.h"
#include "safecracker/motor_model.h"
#include "safecracker/packml.h"
#include "safecracker/protocol.h"
#include "safecracker/run_store.h"
#include "safecracker/sampler.h"
#include "safecracker/settings.h"
#include "safecracker/storage.h"
#include "safecracker/update_guard.h"
