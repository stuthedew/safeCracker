#include "safecracker/packml.h"

#include <string.h>

#include "safecracker/assert.h"

namespace safecracker {

namespace {

bool valid(State s) {
  const uint8_t v = static_cast<uint8_t>(s);
  return v >= kStateValueMin && v <= kStateValueMax;
}

}  // namespace

bool inRunning(State s) {
  SAFECRACKER_ASSERT(valid(s));
  switch (s) {
    case State::Resetting:
    case State::Idle:
    case State::Starting:
    case State::Execute:
    case State::Holding:
    case State::Held:
    case State::Unholding:
    case State::Completing:
    case State::Complete:
      return true;
    default:
      return false;
  }
}

bool inCleared(State s) {
  SAFECRACKER_ASSERT(valid(s));
  return inRunning(s) || s == State::Stopping || s == State::Stopped ||
         s == State::Clearing;
}

bool isActing(State s) {
  SAFECRACKER_ASSERT(valid(s));
  switch (s) {
    case State::Clearing:
    case State::Starting:
    case State::Stopping:
    case State::Aborting:
    case State::Holding:
    case State::Unholding:
    case State::Resetting:
    case State::Completing:
      return true;
    default:
      return false;
  }
}

bool usedInMode(State s, UnitMode m) {
  SAFECRACKER_ASSERT(valid(s));
  if (s == State::Suspended || s == State::Suspending ||
      s == State::Unsuspending) {
    return false;
  }
  if (m == UnitMode::Manual) {
    return s != State::Holding && s != State::Held && s != State::Unholding &&
           s != State::Completing && s != State::Complete;
  }
  return true;
}

// Abort and Stop are each written once, at the nesting level where PackML
// defines them (hierarchical state machine, Barr Group).
Transition onCommand(State s, UnitMode m, Command c) {
  SAFECRACKER_ASSERT(valid(s));
  SAFECRACKER_ASSERT(static_cast<uint8_t>(c) < kCommandCount);
  const Transition refused = {false, s};
  if (!usedInMode(s, m)) {
    return refused;
  }
  switch (c) {
    case Command::Abort:
      return inCleared(s) ? Transition{true, State::Aborting} : refused;
    case Command::Clear:
      return s == State::Aborted ? Transition{true, State::Clearing} : refused;
    case Command::Stop:
      return inRunning(s) ? Transition{true, State::Stopping} : refused;
    case Command::Reset:
      return (s == State::Stopped || s == State::Complete)
                 ? Transition{true, State::Resetting}
                 : refused;
    case Command::Start:
      return s == State::Idle ? Transition{true, State::Starting} : refused;
    case Command::Hold:
      return (s == State::Execute && m == UnitMode::Production)
                 ? Transition{true, State::Holding}
                 : refused;
    case Command::Unhold:
      return s == State::Held ? Transition{true, State::Unholding} : refused;
  }
  return refused;
}

bool onStateComplete(State s, UnitMode m, State& next) {
  SAFECRACKER_ASSERT(valid(s));
  if (!usedInMode(s, m)) {
    return false;
  }
  switch (s) {
    case State::Clearing:
      next = State::Stopped;
      return true;
    case State::Resetting:
      next = State::Idle;
      return true;
    case State::Starting:
      next = State::Execute;
      return true;
    case State::Holding:
      next = State::Held;
      return true;
    case State::Unholding:
      next = State::Execute;
      return true;
    case State::Completing:
      next = State::Complete;
      return true;
    case State::Stopping:
      next = State::Stopped;
      return true;
    case State::Aborting:
      next = State::Aborted;
      return true;
    case State::Execute:
      // In Manual mode Execute has no end of its own: Stop leaves it.
      if (m == UnitMode::Production) {
        next = State::Completing;
        return true;
      }
      return false;
    default:
      return false;
  }
}

bool modeChangeAllowed(State s) { return s == State::Stopped; }

const char* stateName(State s) {
  SAFECRACKER_ASSERT(valid(s));
  switch (s) {
    case State::Clearing:
      return "Clearing";
    case State::Stopped:
      return "Stopped";
    case State::Starting:
      return "Starting";
    case State::Idle:
      return "Idle";
    case State::Suspended:
      return "Suspended";
    case State::Execute:
      return "Execute";
    case State::Stopping:
      return "Stopping";
    case State::Aborting:
      return "Aborting";
    case State::Aborted:
      return "Aborted";
    case State::Holding:
      return "Holding";
    case State::Held:
      return "Held";
    case State::Unholding:
      return "Unholding";
    case State::Suspending:
      return "Suspending";
    case State::Unsuspending:
      return "Unsuspending";
    case State::Resetting:
      return "Resetting";
    case State::Completing:
      return "Completing";
    case State::Complete:
      return "Complete";
  }
  return "?";
}

static const char* const kCommandNames[kCommandCount] = {
    "reset", "start", "stop", "hold", "unhold", "abort", "clear"};

const char* commandName(Command c) {
  SAFECRACKER_ASSERT(static_cast<uint8_t>(c) < kCommandCount);
  const uint8_t i = static_cast<uint8_t>(c);
  return i < kCommandCount ? kCommandNames[i] : "?";
}

const char* modeName(UnitMode m) {
  return m == UnitMode::Production ? "Production" : "Manual";
}

bool parseCommand(const char* text, Command& out) {
  if (text == nullptr) {
    return false;
  }
  for (uint8_t i = 0; i < kCommandCount; ++i) {
    if (strcmp(text, kCommandNames[i]) == 0) {
      out = static_cast<Command>(i);
      return true;
    }
  }
  return false;
}

bool parseMode(const char* text, UnitMode& out) {
  if (text == nullptr) {
    return false;
  }
  if (strcmp(text, "production") == 0) {
    out = UnitMode::Production;
    return true;
  }
  if (strcmp(text, "manual") == 0) {
    out = UnitMode::Manual;
    return true;
  }
  return false;
}

}  // namespace safecracker
