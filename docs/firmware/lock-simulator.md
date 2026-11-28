# Lock simulator: the simulated wheel pack

The simulated wheel pack lets every phase of the manipulation procedure run on the laptop, without the robot or a safe. It models a lever-fence combination lock, the design [Blaze 2004](https://www.mattblaze.org/papers/safelocks.pdf) describes for Group 2 locks (section 2) and the Sparrows practice vault uses. Its only input is the dial angle. Its only output is the torque the lock puts on the dial.

Code: `firmware/host/sim/lock_model.h`. Tests: `firmware/host/tests/lock_model_test.cpp` (21 tests). The model runs only on the laptop; nothing in it runs on the robot.

## What the model does

| Lock behaviour | How the model produces it | Procedure phase it serves |
| --- | --- | --- |
| Wheels are picked up one after another | Each drive pin and fly is a coupling with lost motion: after a reversal the driver turns one full turn before it carries the next wheel | Reset, Go to number, 1, 3 to 8 |
| Each carried wheel adds running torque | Running torque = cam drag + the drag of every carried wheel | 3 (Wheel count) |
| Contact points | Torque rises at a set slope once the dial passes a contact point, then falls back to drag when the nose is back on the cam's rim | 2, 4 to 7 |
| Contact region narrows at a gate | The highest wheel holds the fence. Its gate under the fence lets the fence drop to the next wheel, and both contact points move in | 4 to 7 |
| Hard stop when the lock opens | With every gate under the fence, the final turn retracts the bolt and ends at a hard stop | 1 and 8 |

Terms, from Blaze 2004: the *drive cam* turns with the dial; the *lever nose* rides on it and drops into its *cam gate*; the *fence* on the lever rests on the *wheels*; each wheel has a *gate* (slot); a *drive pin* on one wheel pushes the *fly* of the next (pp. 9 to 15). *Lost motion* is the travel a driver makes before it moves what it drives.

### Wheel pickup and lost motion

Blaze: "reversing the direction of rotation ... breaks the cycle, and additional complete rotations are required in the new direction to begin picking up the wheels again" (p. 15).

A movable fly is "designed to rotate within a fixed range before moving the wheel; this allows the same combination number to be dialed either clockwise or counterclockwise" (Blaze, Figure 5, p. 11). If a wheel stops on the same number from either side, its driver meets it at the same relative angle from either side. The lost motion after a reversal is then exactly one full turn (360°). This is my derivation from that sentence; no source states the angle.

A fixed fly stops "at slightly different positions depending on whether they were dialed from the left or the right" (Blaze, p. 28, note 9). The model gives each pin and fly an offset (`flyOffsetNum`): a wheel carried in the negative direction stops that much below its driver, and the lost motion is one turn less that offset. The offsets add up along the wheel pack, because each pin and fly is a separate contact.

Check against the dialing pattern: with one turn of lost motion per coupling, "4 CCW #, 3 CW #, 2 CCW #, 1 CW (open)" (Sparrows manual, p. 10) sets each wheel and leaves the wheels set before it. Test `OpensFromAnyStartingState` dials the combination from 15 different starting states.

### Contact region and fence height

Blaze, section 3.3.1: "the fence is blocked from lowering not by all wheels, but only by an effectively largest wheel. When that wheel is rotated so that its gate is under the fence, the fence will be able to lower slightly more, but will then be prevented from lowering further by the next 'largest' wheel" (p. 23).

The model gives each wheel a height (`heightNum`). The fence rests on the highest wheel whose gate is not under it. Each height is expressed as the contact region width it causes, in dial numbers, above the width with every gate under the fence (`openWidthNum`). That unit is what a reading measures, so each step between wheels is set directly by a parameter and no depth-to-width law is needed. Blaze writes that the play "is inversely proportional to the depth of the nose in the cam gate" (p. 23); a wedge nose in a wedge gate gives play that falls linearly with depth. The model uses neither law except across a gate's sloped edge (below), where it interpolates linearly.

When the fence drops, both contact points move toward each other. `highSideShare` sets how much of the narrowing the high-number contact point takes. Blaze: "a given change in the relative fence depth will often cause a larger change in the contact point on the more gently sloping side (usually the left) than on the other. Some locks will not show any changes in the right contact point at all" (p. 26). A share of 1 or 0 models those locks.

**Gate shape.** Within the dialing tolerance (`toleranceNum`) a wheel's gate lets the fence drop fully. Past `indicationNum` it does not drop at all. In between, the wheel's height rises linearly. Blaze: "The fence will usually partially lower into the gate even if it is too far away to drop far enough into it to allow the nose to fully engage the cam gate" (p. 28, note 8).

**Naming.** The model calls the contact points *low* and *high* by dial number, because the two sources name the sides oppositely. Blaze's left contact point is the higher number: "we would check the left contact point by dialing counterclockwise toward 10" in a region from 5 to 10 (p. 26). The Sparrows manual's left contact point is the lower number: left 31, right 41 (p. 3). The existing simulator follows the Sparrows naming.

**Dial direction.** Positive dial angle means the number at the index grows. Blaze's sentence above makes counterclockwise the direction toward higher numbers, so his clockwise final turn (p. 15) is negative: `openDir = -1`.

### Opening and the hard stop

When every wheel is within its tolerance, the fence drops fully, the nose seats in the cam gate, and "Continued clockwise rotation, with the lever nose fully mated with the cam gate, pulls the lever, which in turn retracts the bolt. Once the bolt is fully retracted, the dial cannot be turned further clockwise" (Blaze, p. 10). The Sparrows manual: "Turn the dial CW until the safe bolt retracts and comes to a hard stop" (p. 1). The nose can seat only when the cam gate comes under it: "As the cam gate moves under the lever nose, the nose is pushed downward in to the gate" (Blaze, p. 10). In the model the nose seats when the dial reaches the contact region with every gate under the fence, and lifts out again when the dial turns back out over the other wall by more than `rampDeg`. Once it is seated, the torque past the open-side contact point rises at the contact slope for `boltTravelDeg`, then at `hardSlopeMnmPerDeg`. The first version had no seated state, so a right combination whose last number lay 5.6 to 50 numbers past the open-side contact point stopped where the final turn began (found by the dialing thread, fixed 28 Nov).

## Parameters

Every value is a simulator input. "Assumption" means no source gives the value; the basis and the test that would replace it are listed. The robot's own runs supply most of them, so none needs a separate measurement before procedure tests can use the model.

| Parameter | Default | Source or basis | Test that would supply the Sparrows value |
| --- | --- | --- | --- |
| `wheelCount` | 3 | "most locks have three wheels" (Blaze, p. 15); the VAULT's lever #4 is "used for authentic three wheel safes" (Sparrows, p. 8) | Phase 3 (Wheel count) |
| `graduations` | 100 | "graduated into 100 positions" (Blaze, p. 8) | Count on the dial |
| `wheels[].gateNum` | 35, 80, 53 | The Sparrows manual's "fictional code of 35 / 80 / 53" (p. 1) | None: a test input |
| `wheels[].heightNum` | 5.0, 5.75, 6.5 (wheel 3 highest) | Blaze's Figure 16 (S&G 6730): high-side contact 12.5 → 12.0 and low-side 5.5 → 5.75 at the low point, a 0.75-number narrowing of a 7.0-number region (my reading of the graph, to its 1/4-number grid). The VAULT's first graph is "actually the third number" (Sparrows, p. 4). Assumption: the step to the third wheel equals the first, 0.75; no source shows a second step | Mapping (phase 4) and Remaining wheels (phase 7) on the VAULT |
| `wheels[].dragMnm` | 40 mN·m each | Assumption. With `camDragMnm` the total is 150 mN·m, the middle of 0.13 to 0.17 N·m running torque for S&G 8400/8500 locks (MIL-HDBK-1013/8 §3.2.2.5). The wheel pack carries most of it: 0.11 to 0.17 N·m wheel-pack torque (FF-L-2937 §3.12.3). Both figures are as quoted in the project's [theory document](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy); the [FF-L-2937](https://exwc.navfac.navy.mil/Portals/88/Documents/EXWC/DoD_Locks/PDFs/FF-L-2937.pdf) and MIL-HDBK PDFs returned "Access Denied" to this session | Phase 3 logs the cam-alone torque and each step |
| `camDragMnm` | 30 mN·m | Assumption, as above | Phase 3 |
| `wheels[].startNum` | 0 | None: a test input | |
| `lowContactNum`, `highContactNum` | 5.5, 12.5 | Blaze's Figure 16 (S&G 6730). Blaze puts current S&G R6730 regions "between about 4 and about 13" (p. 26) | Phase 2 (Contact region) |
| `highSideShare` | 2/3 | Blaze's Figure 16: 0.5 of the 0.75 narrowing on the high side | Mapping on the VAULT |
| `openWidthNum` | 0.5 | Assumption. "When the nose is fully engaged in the cam gate, it is a snug fit, with very little lateral play" (Blaze, p. 23) | Readings with the lock open, after the first opening |
| `toleranceNum` | 1.25 | UL Group 2 allows a dialing tolerance of "at most ±1.25" (Blaze, p. 6). S&G R6730: ±0.75 (Blaze, p. 6, note 1) | A dialing tolerance test after the first opening: dial the found combination with one number offset in 1/4-number steps |
| `indicationNum` | 2.5 | Blaze tests every 2.5 numbers and notes partial lowering beyond the tolerance (p. 28, note 8), so an indication reaches at least ±1.25. Figure 16 shows the low point at two positions, 35 and 37.5. Assumption: 2.5 matches both | Narrowing (phase 5) on the VAULT |
| `flyOffsetNum` | 0 (movable fly) | "Most modern Group 2 locks have movable flys" (Blaze, p. 28, note 9) | Mapping one position parked from each side |
| `lowSlopeMnmPerDeg`, `highSlopeMnmPerDeg` | 0.55 mN·m/° | The gentlest slope the design accepts at 0.75 number/s ([firmware design](../firmware-architecture.md), "What ends a reading") | Test T4 (contact slope), both sides |
| `rampDeg` | 6° | Assumption, the earlier simulator's value. It must exceed the reading's travel past the contact point: stop rise 2 mN·m ÷ 0.55 mN·m/° = 3.6°, plus the 0.5° confirmation travel of the false-contact checks ([short back-off review](https://claude.ai/artifact/A9twsrgBMPyrWmCYFax1xD), decided 28 Nov, not coded yet) | Test T4, with the turn run on past the stop rise |
| `openDir` | -1 | Blaze's clockwise final turn (p. 15) and counterclockwise toward higher numbers (p. 26) | The first opening |
| `boltTravelDeg` | 20° | Assumption | The first opening logs it |
| `hardSlopeMnmPerDeg` | 200 mN·m/° | Assumption, the earlier simulator's value | The first opening logs it |
| `noiseMnm` | 0.11 mN·m | Noise per load cell sample used by the design's reading calculation ([firmware design](../firmware-architecture.md), "What ends a reading"). The model is noise-free; the simulator's World adds this at each load cell sample | Test T6 (still noise log) |
| `startDialDeg` | 0 | None: a test input | |

`sparrowsManualExample()` gives a second lock: the Sparrows manual's worked example with lever #1, which opens on two numbers. Contact points 31 and 41 (p. 3), wheel 3 graphed first with a gate at 82 and both contact points moving in by about 1 number there (p. 5), wheel 2 at 25 (p. 10). Wheel 1 has height 0, so the fence never rests on it, which is how the model opens on two numbers. The manual's example is illustrative; the defaults follow Blaze's Figure 16 because it is a measured graph of a real three-wheel lock.

**A source conflict.** The manual says the first graph is "actually the third number" (p. 4), and later that with levers #1 and #2 "wheels #1 and #2 will be graphed first and second" (p. 10). The model follows p. 4, whose graph is labelled "Wheel # 3" (p. 5). Which wheel is highest is a parameter.

## Tests

| Test | What it shows |
| --- | --- |
| `DialingTheCombinationOpensIt`, `OpensFromAnyStartingState` | Blaze's 4-3-2-1 dialing opens the lock and leaves each wheel on its number |
| `AWrongNumberDoesNotOpen`, `OpensWithinTheDialingTolerance` | One wrong number, or numbers in the wrong order, do not open; ±1.25 opens, ±1.5 does not |
| `ReversingLeavesTheWheelsUntilOneFullTurn` | Lost motion of one full turn per coupling |
| `TheWheelCountShowsAsTorqueSteps` | Six turns from a reversal show three steps in running torque, 30 to 150 mN·m |
| `TheContactRegionIsNarrowestAtAGate` | A 40-position Mapping by torque readings finds the low point within 1.25 numbers of wheel 3's gate, 0.75 number narrower |
| `BothContactPointsMoveInAtTheGate` | The high side moves 0.5, the low side 0.25 |
| `AReadingFindsTheContactPointTheModelReports`, `TheContactRiseHasTheSetSlopeAndEnds` | A turn into the contact point finds the model's contact point; slope and ramp are as set |
| `WheelIdentificationFindsTheWheelThatOwnsTheGate` | Of Blaze's three test combinations (p. 28), only the one that moves the highest wheel off the low point reads wide |
| `AFixedFlyShiftsTheNumberDialedTheOtherWay` | A fixed fly parks lower when carried the other way; a movable fly does not |
| `TheSparrowsExampleOpensOnTwoNumbers`, `TheSparrowsExampleNarrowsByTwoNumbersAtItsGate` | The second lock behaves as the manual describes |
| `TheHardStopIsWhereTheBoltEnds` | The final turn stops one bolt travel past the open-side contact point |
| `TheFinalTurnReachesTheContactRegionBeforeTheBoltRetracts`, `TurningBackOutLiftsTheNose` | The bolt retracts only after the final turn reaches the contact region, whatever the last number; turning back out lifts the nose |
| `PeekDoesNotMoveAnything`, `DragHoldsAtRestAndRelaxesWhenReleased`, `DefaultsAreValid`, `RejectsValuesItCannotRun` | The interface the simulator uses |

## What the model leaves out

Each item below is something a real lock does that the model does not. A procedure that passes against the model can still fail on it.

- **Imperfections other than one largest wheel.** The model is Blaze's "simple case" (section 3.3.3). Eccentric wheels, wheels that are not round, and false gates, which make "different wheels being largest with respect to the fence at different rotational positions" and "multiple low points" (section 3.3.4), are not modelled.
- **Drag ripple.** Running torque is constant around a turn. Test T5 measures the ripple on the robot.
- **Clicks at pickup and at the cam gate.** Only the step in running torque is modelled, not the impulse a person feels or hears.
- **Shape of the contact rise.** The rise is a straight line that ends abruptly at `rampDeg`; the real profile comes from the lever spring and the cam gate's shape.
- **Friction effects.** No stick-slip, no difference between static and moving friction, no change of drag with speed.
- **Gate edge shape.** The fence height falls linearly across a gate's edge. Because the fence is set by the highest wheel, the narrowing then appears almost in full or not at all; a real gate's indication may slope more gradually.
- **The forbidden zone.** A last number near the cam gate can trap the nose or keep the lock from opening (Blaze, p. 15). The model opens whatever the last number is.
- **Dial in-and-out play**, which Blaze says "can cause inconsistent results" (p. 26), and the dial ring binding.
- **Relockers and Group 1 features.** Out of scope for this project.

## How the simulator uses it

The model is header-only, like the rest of the Simulation layer (`sim.h`). The host build compiles only `sim/sim_main.cpp` and `sim/assert_host.cpp` from that folder, so a header needs no build change.

`World` in `sim.h` uses the model when `LockParams::wheelPack` is set (PR #64). Each physics step asks the model for the torque at the next angle with `peekTorque()`, moves it with `turnTo()` only if the motor does not stall, and calls `relax()` when the driver is disabled. The model's `noiseMnm` then replaces `LockParams::noiseMnm`. The simulator program takes `--wheel-pack` to use the model with its defaults.

The default drag, 150 mN·m with every wheel carried, is above the simulator's usual torque limit setting of 60 mN·m. `presetSettings(store, true)` sets `torque_lim_unm` to 300 mN·m for wheel-pack runs, about twice the running torque, the starting point of requirement R11 in the theory document. Without the wheel pack the preset keeps 60 mN·m.

## On-target checks

None. The model never runs on the robot. The bench tests in the table above replace its assumptions with the VAULT's values.
