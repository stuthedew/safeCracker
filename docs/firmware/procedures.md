# The three lock operations: test a combination, read contact points, count wheels

This page fixes the exact steps of the three operations that the robot does on a lock. Each is written once, in `procedure.cpp`, and used two ways: inside an automatic run, and as a Manual-mode command on the dashboard (`try`, `position`, `wheel_count`; `../firmware-architecture.md`, "Manual cycles"). The reasons and quotes behind each step are in `dialing-procedure.md`; this page links to them.

**Result of the best-practice review (8 Dec 2026).** The three operations as coded follow the lock makers' instructions and the manipulation practice in every step checked below. One gap was found and fixed: the search for the last number (phase 8) stepped 2.5 numbers, which misses 2 gate positions in 5 on a lock whose dialing tolerance is ±0.75. It now makes a second pass halfway between ("Searching the last number"). Two findings are for the rig and the motion settings, not the procedure ("Requirements outside the procedure").

**Nothing here has run on a lock.** The steps were checked against the sources and the simulated wheel pack.

## Sources added by this review

The sources of `dialing-procedure.md` ("Sources") apply. This review added:

| Short name | Document |
| --- | --- |
| S&G guide | Sargent and Greenleaf, Mechanical Safe Lock Guide, 2006 ([PDF from S&G](https://ftp.sargentandgreenleaf.com/pdf/book_mech_locks.pdf)): "Dialing tips" p. 8 and "Troubleshooting/Dialing Diagnostics" pp. 9–12. Same document as in `dialing-procedure.md` |
| S&G troubleshooting sheet | "S&G Mechanical Combination Troubleshooting", a dealer's sheet for S&G locks ([PDF](https://cdn.shopify.com/s/files/1/0712/4326/8388/files/S_G_MECHANICAL_TROUBLESHOOTING.pdf)) |
| Locksmith Ledger | "Opening Safes by Manipulation", Locksmith Ledger, 1 March 2011, no author given ([article](https://www.locksmithledger.com/keys-tools/article/10234161/manipulation-for-mechanical-combination-safe-locks)). A trade magazine for locksmiths; the worked example is an S&G lock |

A search for more practitioner sources (Sieveking's *National Locksmith Guide to Manipulation*, keypicking.com and lockpicking101.com threads) found no text that could be read from the cloud session. One more web page (Bryan Wendt's Physical Red Team Wiki) restates Blaze and the S&G guide without new practice, so it is not used.

## 1. Test a combination

**Used by:** phase 1 (the run's list of trial combinations), phase 8 (the search for the last number), and the Manual command `try`.

**Input:** one dial number for each wheel, wheel 1 first.

**Steps:**

1. **Reset.** Turn the wheel count + 1 full turns in the first number's direction, and stop on the first number. This parks every wheel there.
2. **Go to each next number.** Reverse. For wheel k of N, turn N − k + 1 full turns plus the part turn, and stop on the number. Directions alternate, and the last number is dialed against the opening direction.
3. **Final turn.** Turn in the opening direction at the rapid speed to 1 number before the contact region, then at the watch speed through the watch zone. The turn ends when the load rises by the stop rise (`fin_stop_unm`) above the turn's own baseline: the lock opened, and the dial stays at the stop. If the zone ends with no such rise, the lock did not open.
4. **Report.** The event `trial`: the numbers, `opened`, and the stop number when it opened or the highest rise (`peak_unm`) when it did not.

**After an opening:** a run completes. A Manual `try` stays in Execute with the dial at the stop.

**How it matches the sources:**

| Step | Sources | Agree? |
| --- | --- | --- |
| The sequence | S&G guide p. 8 ("left until the first number … aligns with the opening index the fourth time", then right the third time, left the second, then right "until it stops"), AMSEC, Sparrows p. 10, Blaze p. 15, S&G four-wheel instructions | All agree. Details: `dialing-procedure.md`, "The dialing sequence" |
| Turns of the Reset | Sparrows p. 1: "at least four complete turns". The S&G guide counts arrivals (the 4th time), which is between 3 and 4 full turns | The robot follows Sparrows, which is never shorter |
| Stop exactly on each number | S&G guide p. 8: "If you turn past a number you meant to stop on, you cannot back up to it. Start the entire dialing procedure again"; p. 9: "If you dial past the intended number even slightly, begin the entire dialing procedure again" | The stepper motor stops on the commanded step. A skipped step is a following-error fault; the run then resumes by dialing the combination again from its Reset (checkpoint rule, `dialing-procedure.md`, "What a checkpoint must hold"). That is S&G's "start again". The limit it needs is under "Requirements outside the procedure" |
| The opening turn ends at a stop | S&G guide p. 9: "the dial should reach a positive stop near 95"; Sparrows p. 1; Blaze p. 15: "slowly, until the lock bolt retracts and the dial will turn no further" | Agree. How the robot tells the stop from a fault: `dialing-procedure.md`, "How the Final turn sees the hard stop" |
| How far the opening turn looks | S&G guide p. 8: "If the dial does not stop, carefully repeat the entire opening procedure" | The watch zone is a whole turn until the stop is known (decided 28 Nov). A turn with no stop is reported as not opened, not repeated |

**Weighed and not adopted:**

- **Oscillating the dial in the contact area.** The S&G guide p. 12: "Anytime you are dialing to open a stubborn lock, oscillation of the dial in the contact area can help", because "If the internal parts of the lock are almost lined up to allow the lever to fall and open the lock, this vibration may finish the job for you". It is a lockout remedy for a lock with a stuck fly. In a test it would let a near-miss open, and the run would then record a number that is only close to the gate. Not part of the test.
- **Dialing variations of a known combination.** The S&G troubleshooting sheet tries each number ±1, ±2 and ±3 to check for a shifted dial ring, and the S&G guide p. 10 adds and subtracts up to 10. That is a diagnosis for a known combination that will not open. The robot does it without new code: send the variations as the run's list of trial combinations (up to 16), or as Manual `try` commands.

## 2. Read the contact points at one position

**Used by:** phase 2 (the contact region), phase 4 (Mapping), phase 5 (Narrowing), phase 6 (the test combinations of Wheel identification), phase 7, and the Manual command `position`.

**Input:** one dial number for each wheel.

**Steps:**

1. **Park the wheels.** All on one number: a Reset to it, against the opening direction. Different numbers: dialed as a combination (steps 1 and 2 of operation 1). A last-wheel number that a reading would push goes opposite the contact region.
2. **Into the contact region.** Turn in the opening direction to the middle of the contact region, less than one turn, so no wheel moves.
3. **Each side, left then right.** A locating reading first, then `n_read` repeats. Each reading:
   1. starts 1° of reversal zone plus the free-running line (3°, 5° or 8°, cycled by position) before this side's contact point, or from the middle of the region when none is known yet;
   2. turns outward at the measurement feed rate until the load has risen by the stop rise (`rd_stop_unm`) above the reading's own baseline;
   3. goes on 0.5° (`rd_confirm_mdeg`);
   4. fits a free-running line and a rising line, and takes the contact point where they meet;
   5. passes the line check and the slope check, or is repeated. Four rejections in a row end the position with `reading_rejected`.
4. **Result.** Each side's contact point is the median of its repeats. The width is right minus left. The event `position` reports both and the numbers parked.

**How it matches the sources:**

| Point | Sources | Agree? |
| --- | --- | --- |
| Read both sides | Sparrows pp. 3–5 graphs both and reads a gate where "both the left and right contact points move in to each other". Blaze p. 27: "Adjacent graphs of the left and right contact points facilitate identification of the lowest point". Locksmith Ledger charts the right side only: "The right contact point (highest number) normally provides the largest change". Blaze p. 26 says the opposite for most Group 2 locks: the larger change is "usually the left", and "Some locks will not show any changes in the right contact point at all" | The sources disagree on which side moves more, so reading one side could read the wrong one. The width catches a change on either side. Kept: both sides, as the vault's own manual does. Cost: twice the reading time of one side |
| Approach | Blaze p. 26: "dialing from within the contact region outward" | Agree |
| Speed | Blaze p. 26: "A fluid dialing motion and slow, steady dial movement are critical here" | Agree: every reading runs at the one feed rate |
| Consistency | Blaze p. 26: "The important thing here is consistency", not "accuracy against an absolute standard" | Agree: every reading of a median runs the same procedure (short back-off review, item 3) |
| Precision | Blaze p. 26: "1/4 of a graduation or better"; p. 27: "between 1/4 and 1/8" | Agree: the AS5600's 12 bits are 0.088°, 1/41 of a graduation ([AS5600 datasheet](https://www.infineon.com/assets/row/public/documents/24/49/infineon-as5600-datasheet-en.pdf)) |
| Repeats | Sparrows and Locksmith Ledger record one reading a side. No lock source gives a count | `n_read` is a run setting, 1 to 9, and the median of the repeats is kept. Its trade-off of time against scatter: `../firmware-architecture.md`, the table with "3 readings" |
| Dial in and out play | Blaze p. 26: "there will sometimes be an inward/outward play in the dial, which can cause inconsistent results. One can correct this by pulling gently on the dial before taking each reading" | Not a firmware step: the rig must do it. See "Requirements outside the procedure" |
| Moving between positions | Sparrows p. 4 and Locksmith Ledger move to the next number with a short turn ("Turn the dial CCW, STOP exactly on 2.5") | The robot makes a full Reset at each position. The dial speeds document compared the two and kept the Reset |

Details: `dialing-procedure.md`, "Short back-off", "False contact points" and "4. Mapping".

## 3. Count the wheels

**Used by:** phase 3 and the Manual command `wheel_count`.

**Input:** none.

**Steps:**

1. **Park.** Turn 6 full turns in the opening direction, and stop on the number opposite the middle of the contact region.
2. **Count.** Turn 6¼ turns the other way at 0.4 rev/s, watched. Turning against the opening direction cannot retract the bolt.
3. **Turn means.** The mean torque of each turn. A rise of at least `count_rise_unm` from one turn to the next is a wheel picked up. The count is the rises on consecutive turns from turn 1, and at least one later turn must be level.
4. **Pickup places.** Where each wheel was picked up, to a hundredth of a turn.
5. **Report.** The event `wheel_count`: the count, the turn means and the pickup places. A run goes on with the count (`count_wheels`); a Manual `wheel_count` only reports.

**How it matches the sources:**

| Point | Sources | Agree? |
| --- | --- | --- |
| Park, then count the other way | S&G guide p. 11: "Turn the dial right (clockwise) at least six times, stopping at 60 on the last turn", then left, a pickup each turn as the dial passes 60. Locksmith Ledger: "turn the dial to the left at least 4 revolutions and stop at 0", then right, a pickup each time "As you approach 0" | Agree on the method. They park in opposite directions; either works, because each pickup comes where the wheels were parked. The robot parks the S&G way, in the opening direction |
| Where to park | S&G parks at 60, opposite its contact points "in the vicinity of 6 and 14". Locksmith Ledger parks at 0, next to an S&G contact region (Blaze p. 26: "between about 4 and about 13") | The robot parks opposite the contact region, as S&G does, so pickups do not fall among contact points. Blaze p. 26 tells the two apart by place: a contact point "remains at about the same dial location regardless of the state of the wheel pack" |
| Speed | S&G guide p. 11: "dial smoothly and fairly rapidly". Locksmith Ledger: "quickly" | The robot's 0.4 rev/s comes from the pickup-place precision it must reach (`dialing-procedure.md`, "3. Wheel count"). Neither source gives a number |
| One extra turn | S&G guide p. 11: "You should check another revolution of the dial to be sure you are not dealing with a four-wheel lock" | Agree: at least one level turn after the last pickup |
| Pickup places | S&G guide p. 11: a pickup "between 60 and 62"; "ten to twelve numbers before 60" means a stuck fly; each later pickup "within two numbers of the last" | Reported, not judged, because a lock with fixed flys picks up early by design (Blaze p. 28, note 9) |

Details: `dialing-procedure.md`, "3. Wheel count".

## Searching the last number

Phase 8 tests combinations with every number known but one. This is where the review changed the code.

**The gap.** Locks open when each number is within the dialing tolerance of its gate: "anywhere between ±.75 and ±1.25 in each dialed number, depending on the lock model" (Blaze p. 5), and S&G's R6730 "has a dialing tolerance of ±.75" (Blaze p. 6, note 1). Phase 8 tried the last number every 2.5, from the Sparrows manual: "You test from 0-100 in 2 1/2 increments" (p. 9). A gate can then lie 1.25 from the nearest number tried. On a ±0.75 lock the gates between 0.75 and 1.25 from a tried number open on none: 2 gate positions in 5 (my arithmetic: 0.5 of each 1.25). The run then ends with every number tried and the lock shut. The home safe's lock is not known yet, so this could be the home safe.

**The options** (Final-turn counts are for one run's phase 8; a Final turn takes about 75 s on average with the whole-turn watch zone, `dialing-procedure.md`, "Decisions", item 1):

| Option | Gain | Cost |
| --- | --- | --- |
| One pass every 2.5 (before) | At most 40 Final turns | Misses 2 gate positions in 5 on a ±0.75 lock |
| One pass every 1.5, or a lock-profile setting for the tolerance | Opens any lock of ±0.75 or wider | 67 Final turns at most on every lock, the vault too: about 34 minutes more. A tolerance setting needs the lock's tolerance, which is not known for the home safe |
| Every 2.5, then the 40 numbers halfway between (chosen) | A lock of ±1.25 or wider, such as the vault, opens in the first pass as before. The two passes together step 1.25, which opens any lock of ±0.625 or wider, so every tolerance Blaze names | 80 Final turns at most. On a ±0.75 lock 36 on average, against 34 for one pass every 1.5 (my arithmetic). A run whose known numbers are wrong makes 40 more Final turns before it ends, about 50 minutes |

The robot uses the third. No source describes a two-pass search for a dial; it follows from the tolerance range above, so it is my reasoning on sourced inputs. Mapping keeps its 2.5 steps: "Even if the dialing tolerance is tighter than ±1.25, it is usually adequate to test only at every 2.5 graduations. The fence will usually partially lower into the gate" (Blaze p. 28, note 8). An opening needs the fence fully down, so that note does not cover phase 8.

**What changed with it.** The stop-rise rule counts the Final turns of a run: now at most 96 (16 + 80), so its coverage is p = 0.95^(1/96) = 0.99947 per turn and its factors k1 rise by about 5% (`dialing-procedure.md`, "How large the rise is: the rule once turns are logged"; `dashboard/safecracker_dashboard/stop_rise.py`). On the simulated wheel pack with a ±0.75 tolerance and the last gate at 54, the first pass misses and 53.75 of the second pass opens it, the 62nd trial (`procedure_test.cpp`, `WheelPack.ATightLockMissedByTheFirstPassOpensInTheSecond`).

## Requirements outside the procedure

1. **The rig holds the dial at one axial place.** Blaze p. 26: dial in/out play "can cause inconsistent results", corrected "by pulling gently on the dial before taking each reading". The robot cannot pull before each reading, so the gripper must keep the dial at the same axial place throughout: clamped to the dial with no axial slip, and the motor's mount fixed to the safe door, or pulling outward with a steady force. This goes to the gripper design (`cad/`).
2. **The following-error limit must show one skipped step cycle at rest.** A stalled motor loses 7.2° (dial speeds document, limit 2), 2 numbers. At rest the encoder can read up to 1° short (AS5600 INL) and the drive's windup and play up to 1.2° (`../firmware-architecture.md`, "Following error"). A skip can therefore read as little as 7.2 − 1 − 1.2 = 5.0° once the motor stops (my arithmetic). A `ferr_lim_mdeg` of 5.0° or more can let a skip at the end of a move pass, and every combination after it is then dialed 2 numbers off with nothing to show it. The design's floor for the limit is 3.4° at 1 rev/s but about 5° at the rapid speed of 2.4 rev/s (same section, my interpolation), so one fixed limit cannot serve both. LinuxCNC's established answer is a limit that grows with speed: "MIN_FERROR … the joint is permitted to deviate from commanded position at very low speeds. If MIN_FERROR is smaller than FERROR, the two produce a ramp of error trip points" ([LinuxCNC INI configuration](https://linuxcnc.org/docs/html/config/ini-config.html)). Stuart chose the speed ramp on 8 Dec, and it is built: the robot setting `ferr_min_mdeg` (`../firmware-architecture.md`, "A limit that rises with speed"). With `ferr_min_mdeg` 3.6° and `ferr_lim_mdeg` 8.2° at 4 rev/s, a skip shows at every speed with 1.4° to spare.
3. **The step-count stand-in cannot see a skip.** With `angle_src` 1 the following-error check is off (`../firmware-architecture.md`, "Dial angle from the step count (28 Nov)"), so a skipped step goes unseen. Runs on a breadboard without the angle sensor rely on the speed margin of the skipped-step test.

## What a Manual command adds or leaves out

The Manual commands run these operations with the same code (`../firmware-architecture.md`, "Manual cycles"). Their events carry `"ph":0`. Where a run would hold, a Manual command ends with the cause (`cycle` `"end":"reading_rejected"`), because Manual mode has no Hold. A Manual `position` uses the run settings for repeats, short back-off and the false-contact checks, as a Mapping position does.
