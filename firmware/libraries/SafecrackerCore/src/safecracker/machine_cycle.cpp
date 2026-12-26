// Manual cycles: one step of the manipulation procedure that a Manual-mode
// command runs on its own (docs/firmware-architecture.md, "Manual cycles").
// The procedure gives the moves exactly as it does in a run (procedure.h,
// Procedure::startCycle); this file carries them out in Execute in Manual
// mode, as tickProcedure does in a run, and ends the cycle where the run
// would go on to its next step or hold.
//
// The host commands the cycle, so it stops when the host goes quiet, as a
// move the host commands does (kHeartbeatTimeoutUs).
#include "safecracker/assert.h"
#include "safecracker/machine.h"

namespace safecracker {

namespace {
// The settings a cycle reads besides those that enable the driver: those of
// a run (machine.cpp, kRunKeys) less the resume tolerance, which only a run
// uses.
const Key kCycleKeys[] = {Key::ReadingsPerPoint, Key::CrMidMnum,
                          Key::CrSpanMnum, Key::ReadStopUnm};

Cycle cycleOf(Op op) {
  if (op == Op::Try) {
    return Cycle::Trial;
  }
  return op == Op::Position ? Cycle::Position : Cycle::WheelCount;
}

const char* opName(Op op) {
  if (op == Op::Try) {
    return "try";
  }
  return op == Op::Position ? "position" : "wheel_count";
}
}  // namespace

// cmdManual has checked the state and that no move or save is under way.
// Why the cycle cannot start, or nullptr when it has started.
const char* Machine::cmdCycle(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::Try || m.op == Op::Position ||
                     m.op == Op::WheelCount);
  SAFECRACKER_ASSERT(state_ == State::Execute && mode_ == UnitMode::Manual);
  if (!dialPositionKnown()) {
    return positionRefusal();
  }
  StartRefusal r{};
  r.why = "not_set";
  if (!settings_.require(kCycleKeys, sizeof(kCycleKeys) / sizeof(kCycleKeys[0]),
                         r.key)) {
    return startRefusalText(r, cycleWhy_, sizeof(cycleWhy_));
  }
  // A stop rise below one load cell count could never be reached.
  if (unmToCounts(settings_.get(Key::ReadStopUnm)) < 1) {
    return "stop_too_small";
  }
  const Cycle c = cycleOf(m.op);
  const int count = c == Cycle::WheelCount ? 0 : m.numberCount;
  const char* why = proc_.cycleRefusal(c, m.numbers, count);
  if (why != nullptr) {
    return why;
  }
  proc_.startCycle(c, m.numbers, count);
  SAFECRACKER_ASSERT(owner_ == ExecuteOwner::Commands);  // cmdManual's check
  owner_ = ExecuteOwner::Cycle;
  cycle_ = CycleRun{};
  cycle_.op = opName(m.op);
  return nullptr;  // the first move starts on the next pass
}

// Every pass, after the state's own activity.
void Machine::cycleService(int64_t now) {
  if (owner_ != ExecuteOwner::Cycle) {
    return;
  }
  if (state_ != State::Execute) {
    cycleFinish("stopped");  // Stop; a fault ends it sooner (cycleAborted)
    return;
  }
  if (!cycle_.stopWanted && now - lastHostUs_ > kHeartbeatTimeoutUs) {
    cycle_.stopWanted = true;
    cycle_.end = "heartbeat";
    if (move_.kind != MoveKind::None && !move_.stopping) {
      move_.stopping = true;
      move_.why = "heartbeat";
      reading_.cancel();
      d_.stepper.stopMove();
    }
  }
  if (cycle_.stopWanted) {
    if (moveFinished(now) && state_ == State::Execute) {
      endMove(move_.why);
      cycleFinish(cycle_.end);
    }
    return;
  }
  if (move_.kind == MoveKind::None) {
    cycleStep();
    return;
  }
  if (!moveFinished(now) || state_ != State::Execute) {
    return;
  }
  if (move_.kind == MoveKind::Read) {
    procFinishReading();  // procEnd leaves the end to cycleStep
  } else if (move_.kind == MoveKind::Watch) {
    endMove(move_.why);
    proc_.watchDone(lastSeq_);
  } else {
    endMove("target");
    proc_.moveDone();
  }
}

// The dial is at rest: the procedure's next step. No move starts during a
// save, as in cmdManual.
void Machine::cycleStep() {
  SAFECRACKER_ASSERT(owner_ == ExecuteOwner::Cycle &&
                     move_.kind == MoveKind::None);
  if (save_.step != SaveStep::None) {
    return;
  }
  const ProcStep st = proc_.step();
  Status s = Status::Ok;
  switch (st.kind) {
    case ProcStep::Kind::GoToNumber:
      s = beginMove(MoveKind::Goto, 0, deltaToNumber(st.mnum, st.dir, st.turns),
                    rapidMHz());
      break;
    case ProcStep::Kind::Reading:
      s = procStartReading(st.travelMnum);
      break;
    case ProcStep::Kind::Watch:
      s = procStartWatch(st);
      break;
    case ProcStep::Kind::Hold:
      // Where a run would hold and ask, the cycle ends with the cause.
      cycleFinish(st.why);
      return;
    case ProcStep::Kind::Complete:
      cycleFinish("complete");
      return;
  }
  // The driver check before the move has passed (a failed check has left
  // Execute), so what refused the move is the step pulse generator.
  if (s != Status::Ok && state_ == State::Execute) {
    fail(Fault::StepGenerator, "move_refused");
  }
}

// A fault ends the cycle with its result.
void Machine::cycleAborted() {
  if (owner_ == ExecuteOwner::Cycle) {
    cycleFinish("fault");
  }
}

void Machine::cycleFinish(const char* end) {
  SAFECRACKER_ASSERT(owner_ == ExecuteOwner::Cycle && end != nullptr);
  out_.cycle(lastSeq_, cycle_.op, end);
  proc_.endCycle();
  cycle_ = CycleRun{};
  owner_ = ExecuteOwner::Commands;
}

}  // namespace safecracker
