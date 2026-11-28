// PackML state model: states, commands, unit modes and the transition rules.
// Source: OPC 30050 (PackML), 6.3.6 to 6.3.8, and Annex B Table B.1 for the
// state values. Design: docs/firmware-architecture.md, "State machine".
#pragma once
#include <stdint.h>

namespace safecracker {

// State values are those of OPC 30050 Annex B, Table B.1.
enum class State : uint8_t {
  Clearing = 1,
  Stopped = 2,
  Starting = 3,
  Idle = 4,
  Suspended = 5,  // not used: no condition outside the robot can block it
  Execute = 6,
  Stopping = 7,
  Aborting = 8,
  Aborted = 9,
  Holding = 10,
  Held = 11,
  Unholding = 12,
  Suspending = 13,    // not used
  Unsuspending = 14,  // not used
  Resetting = 15,
  Completing = 16,
  Complete = 17,
};
constexpr uint8_t kStateValueMin = 1;
constexpr uint8_t kStateValueMax = 17;

enum class Command : uint8_t { Reset, Start, Stop, Hold, Unhold, Abort, Clear };
constexpr uint8_t kCommandCount = 7;

// Production runs the manipulation procedure. Manual is for jog and setting
// the dial position (OPC 30050, 4.2.4).
enum class UnitMode : uint8_t { Production, Manual };

struct Transition {
  bool accepted;
  State next;
};

// Level 3 of the PackML nesting: the states inside Running.
bool inRunning(State s);
// Level 2: the states inside Cleared (everything except Aborting, Aborted).
bool inCleared(State s);
// True for the states that end by themselves ("acting" states).
bool isActing(State s);
// False for the three Suspend states, and for Hold and Complete states in
// Manual mode.
bool usedInMode(State s, UnitMode m);

// The state a command leads to, or accepted == false.
Transition onCommand(State s, UnitMode m, Command c);
// The state that follows when an acting state finishes ("state complete").
// Returns false when `s` does not end by itself in this mode.
bool onStateComplete(State s, UnitMode m, State& next);
// A unit mode change is accepted only in Stopped.
bool modeChangeAllowed(State s);

const char* stateName(State s);
const char* commandName(Command c);
const char* modeName(UnitMode m);
bool parseCommand(const char* text, Command& out);
bool parseMode(const char* text, UnitMode& out);

}  // namespace safecracker
