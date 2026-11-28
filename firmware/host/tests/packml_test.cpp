// All transitions coverage (ISTQB syllabus 4.0.1, section 4.2.4): every
// valid transition is exercised and every command is attempted in every
// state where it is not valid, in both unit modes.
#include "safecracker/packml.h"

#include <gtest/gtest.h>

#include <map>
#include <tuple>

using safecracker::Command;
using safecracker::State;
using safecracker::UnitMode;

namespace {

// The valid transitions, written out from the State machine section of the
// design and independent of the code under test.
std::map<std::tuple<State, Command>, State> validTransitions(UnitMode mode) {
  std::map<std::tuple<State, Command>, State> v;
  const State running[] = {
      State::Resetting, State::Idle,       State::Starting,
      State::Execute,   State::Holding,    State::Held,
      State::Unholding, State::Completing, State::Complete};
  const bool manual = mode == UnitMode::Manual;
  auto used = [manual](State s) {
    return !manual ||
           (s != State::Holding && s != State::Held && s != State::Unholding &&
            s != State::Completing && s != State::Complete);
  };
  for (State s : running) {
    if (used(s)) {
      v[{s, Command::Stop}] = State::Stopping;
      v[{s, Command::Abort}] = State::Aborting;
    }
  }
  for (State s : {State::Stopping, State::Stopped, State::Clearing}) {
    v[{s, Command::Abort}] = State::Aborting;
  }
  v[{State::Aborted, Command::Clear}] = State::Clearing;
  v[{State::Stopped, Command::Reset}] = State::Resetting;
  v[{State::Idle, Command::Start}] = State::Starting;
  if (!manual) {
    v[{State::Complete, Command::Reset}] = State::Resetting;
    v[{State::Execute, Command::Hold}] = State::Holding;
    v[{State::Held, Command::Unhold}] = State::Unholding;
  }
  return v;
}

class Transitions : public ::testing::TestWithParam<UnitMode> {};

TEST_P(Transitions, EveryCommandInEveryState) {
  const UnitMode mode = GetParam();
  const auto valid = validTransitions(mode);
  int accepted = 0;
  for (uint8_t sv = safecracker::kStateValueMin;
       sv <= safecracker::kStateValueMax; ++sv) {
    for (uint8_t c = 0; c < safecracker::kCommandCount; ++c) {
      const State s = static_cast<State>(sv);
      const Command cmd = static_cast<Command>(c);
      const safecracker::Transition t = safecracker::onCommand(s, mode, cmd);
      const auto it = valid.find({s, cmd});
      SCOPED_TRACE(std::string(safecracker::stateName(s)) + " + " +
                   safecracker::commandName(cmd));
      if (it == valid.end()) {
        EXPECT_FALSE(t.accepted);
        EXPECT_EQ(t.next, s);
      } else {
        EXPECT_TRUE(t.accepted);
        EXPECT_EQ(t.next, it->second);
        ++accepted;
      }
    }
  }
  EXPECT_EQ(accepted, static_cast<int>(valid.size()));
}

TEST_P(Transitions, StateComplete) {
  const UnitMode mode = GetParam();
  std::map<State, State> expected = {{State::Clearing, State::Stopped},
                                     {State::Resetting, State::Idle},
                                     {State::Starting, State::Execute},
                                     {State::Stopping, State::Stopped},
                                     {State::Aborting, State::Aborted}};
  if (mode == UnitMode::Production) {
    expected[State::Execute] = State::Completing;
    expected[State::Holding] = State::Held;
    expected[State::Unholding] = State::Execute;
    expected[State::Completing] = State::Complete;
  }
  for (uint8_t sv = safecracker::kStateValueMin;
       sv <= safecracker::kStateValueMax; ++sv) {
    const State s = static_cast<State>(sv);
    State next = s;
    const bool ends = safecracker::onStateComplete(s, mode, next);
    SCOPED_TRACE(safecracker::stateName(s));
    EXPECT_EQ(ends, expected.count(s) == 1);
    if (ends) {
      EXPECT_EQ(next, expected[s]);
    }
  }
}

INSTANTIATE_TEST_SUITE_P(Modes, Transitions,
                         ::testing::Values(UnitMode::Production,
                                           UnitMode::Manual));

TEST(Packml, ModeChangeOnlyInStopped) {
  for (uint8_t sv = safecracker::kStateValueMin;
       sv <= safecracker::kStateValueMax; ++sv) {
    const State s = static_cast<State>(sv);
    EXPECT_EQ(safecracker::modeChangeAllowed(s), s == State::Stopped)
        << safecracker::stateName(s);
  }
}

TEST(Packml, StateValuesMatchOpc30050AnnexB) {
  EXPECT_EQ(static_cast<int>(State::Clearing), 1);
  EXPECT_EQ(static_cast<int>(State::Stopped), 2);
  EXPECT_EQ(static_cast<int>(State::Starting), 3);
  EXPECT_EQ(static_cast<int>(State::Idle), 4);
  EXPECT_EQ(static_cast<int>(State::Execute), 6);
  EXPECT_EQ(static_cast<int>(State::Stopping), 7);
  EXPECT_EQ(static_cast<int>(State::Aborting), 8);
  EXPECT_EQ(static_cast<int>(State::Aborted), 9);
  EXPECT_EQ(static_cast<int>(State::Holding), 10);
  EXPECT_EQ(static_cast<int>(State::Held), 11);
  EXPECT_EQ(static_cast<int>(State::Unholding), 12);
  EXPECT_EQ(static_cast<int>(State::Resetting), 15);
  EXPECT_EQ(static_cast<int>(State::Completing), 16);
  EXPECT_EQ(static_cast<int>(State::Complete), 17);
}

TEST(Packml, CommandNamesRoundTrip) {
  for (uint8_t c = 0; c < safecracker::kCommandCount; ++c) {
    Command parsed = Command::Reset;
    ASSERT_TRUE(safecracker::parseCommand(
        safecracker::commandName(static_cast<Command>(c)), parsed));
    EXPECT_EQ(static_cast<uint8_t>(parsed), c);
  }
  Command parsed = Command::Reset;
  EXPECT_FALSE(safecracker::parseCommand("jump", parsed));
  EXPECT_FALSE(safecracker::parseCommand(nullptr, parsed));
}

}  // namespace

// Power of Ten rule 5: a failed assertion stops the program. On the robot
// that is a panic, and the firmware starts again in Aborted.
TEST(AssertDeathTest, FailedAssertionStopsTheProgram) {
  EXPECT_DEATH(
      (void)safecracker::commandName(static_cast<safecracker::Command>(99)),
      "assertion failed");
}
