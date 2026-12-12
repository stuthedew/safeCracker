# Task brief: rig v2 dial holder

Rig v2 · Status: Approved by Stuart 12 Dec 2026

Design process step 1 (frame the task). Stuart approved it on a decision card on 12 Dec 2026 at 02:12Z. The dial holder joins the stepper motor's front shaft to the Sparrows vault's dial; Stuart calls it the "gripper" (design-decision skill line 12). This brief cites the rig v2 brief (`docs/design/rig-v2/rig/brief.md`) and adds what differs. No designs here. On 12 Dec, after that approval, the two lock items in item 6 were brought into line with his 11 Dec decision on lock damage, and at his request (04:04Z) his 12 Dec 03:59Z intent replaced an 11 Dec 12:09Z quote about how tight the press fit is.

Order: the holder is a part upgrade (design-decision skill, "Around every step"). It runs the design steps on its own, with the rest of Cracker as fixed context, and its step 2 does not wait for rig-wide steps. Stuart, 12 Dec 03:47Z: "Why does this scope the whole rig? I said just the gripper? I imagine I will make this finished prototype will be replacing parts on my current prototype to make them better." This line changed on those words after his approval of the brief.

## 10. Open items and assumptions

- **Settled (question 1): the holder comes off the dial and stays pressed on the motor shaft.** Stuart: "1. dial, 3.Yes." (12 Dec 02:09Z)
- **Settled (question 2):** service life is not a major design criterion; sturdy enough "to solidly connect to everything and transmit the torque accuretely" (12 Dec 02:06Z, rig brief item 10).
- **Settled (question 3):** the dial in Stuart's model is measured from his vault (same message; item 6).
- **Open, for step 2:** the knob's material and surface finish (not in the model).
- **Open, for step 2:** whether the Sparrows dial moves in and out. Blaze (2004, *Safecracking for the Computer Scientist*, p. 26, project files): "there will sometimes be an inward/outward play in the dial, which can cause inconsistent results. One can correct this by pulling gently on the dial before taking each reading."
- **Open, for step 2:** heat from the motor at the shaft. `cad/README.md` asks for a heat check on any part that touches the stepper motor.
- **Assumed:** the motor is the 17HS19-1684D (rig brief). Its [drawing](https://www.omc-stepperonline.com/download/17HS19-1684D.pdf) shows a round 5 mm front shaft (tolerance 0 to −0.012 mm), 24 ± 1 mm long from the mounting face. In Stuart's model this longer shaft faces the dial.

## 1. Mission

Make the Sparrows vault's dial follow the motor's front shaft in both directions, losing so little angle between them that contact-point readings meet target R6 (rig brief), and come off the dial without harming the lock.

## 2. Version

- **In version 2:** one holder for the Sparrows vault's dial only (9 Dec 15:58Z, rig brief).
- **Later versions:** "maybe a universal gripper" (same message). An idea, not a commitment.

## 3. Place in the rig

| Joint | Neighbour | What crosses |
|---|---|---|
| A | The motor's front shaft, plain round 5 mm (11 Dec 05:53Z) | Torque both ways; the angle; heat (Open) |
| B | The vault's dial knob | Torque both ways; the angle; possibly an axial pull (Open) |

- **Torque:** in steady driving the motor cannot pass its holding torque, 0.44 N·m at 1.68 A ([motor drawing](https://www.omc-stepperonline.com/download/17HS19-1684D.pdf); firmware line 1118), and the firmware caps run current at 1.68 A (line 694). Only an impact, such as a sudden stop at the hard stop, loads the holder above that (line 1118). Step 2 sets the values.
- **Angle:** the angle sensor reads the motor's rear shaft, so a slip at either joint leaves the dial number wrong by the slip (line 1116). Twist in the holder does the same (my inference). No sensor sees this directly; the firmware's dial slip check infers slow slip later from the contact points (line 1156).
- **Measured torque:** if the rig keeps Cracker's arrangement, with the motor body reacting against the load cell (project memory, hardware context), the holder carries the torque the load cell measures.

## 4. Use through its life

| Event | How often | What must still be true afterwards |
|---|---|---|
| Build | Print, then press onto the shaft once | Fits the shaft |
| On and off the dial | No life target (rig brief); the shaft end stays on; left on "days/weeks" between (10 Dec 21:49Z) | Holder still grips; lock undamaged |
| Run | Rig brief | No slip the firmware flags; lock undamaged |
| Store | On the motor shaft (item 10), on the desk (Assumed) | – |
| Adjust | None (not adjustable) | – |
| It cracks or wears out | Unknown | Reprint, or address it then (rig brief) |
| Slip that the firmware keeps flagging (it cannot tell which joint slipped) | Unknown | Redesign: "if that starts happening, then we will go back and redesign" (11 Dec 12:08Z) |
| Stall or hard-stop fault | Open | Holder intact or reprinted; lock undamaged; Set zero (firmware lines 1112-1157) |

**Failure definition:** damage to the lock (rig brief), or slip that the firmware keeps flagging (12:08Z).

**Objective:** as the rig brief.

## 5. Resources

As the rig brief, plus Stuart's own holder in his Fusion export `cad/trial/prototype/prototype.step`, dated 8 Dec.

## 6. Constraints

- **Layer 1, every printed part:** the `printable-part-design` skill and `cad/README.md`. **Layer 2, the rig:** rig brief, item 6.
- **The shaft is plain round 5 mm and cannot change** (11 Dec 05:53Z). Reason: it is the bought motor's shaft (rig brief, item 10).
- **Plastic-only press fit on the shaft** (11 Dec 12:08Z, item 9). Stuart's intent for how tight: "it just has to go on and not slip. Not the exact correct tightness" (12 Dec 03:59Z). The lock side is settled (next item). An impact can still load the holder above the motor's holding torque (firmware line 1118), so step 2 counts impacts among the holder's own load cases.
- **Comes on and off the dial** (10 Dec 21:13Z).
- **Must not damage the lock** (11 Dec 05:34Z), **and the robot cannot** (Stuart's decision, 05:20Z): "We will not damage a safe with our little robot overpowering. We will at most break some plastics stuff on our rig". Step 2 cites this and does not re-check it (rig brief, item 6; evidence in `docs/lock-torque.md`).
- **Fits the dial in Stuart's model** (`prototype.step`, component "Dial", measured from his vault; item 10):
  - knob 20 mm tall, 51.5 mm across at its base, tapering to about 50.0 mm at its flat top (2.15° per side);
  - 36 grooves round the knob, 1.2 mm wide, open at the top, 18 mm long, about 1.4 mm deep at the bottom and 0.8 mm at the top;
  - below the knob, the dial's sloped face is a cone from 79 mm across at the vault to 51.5 mm at the knob, 10 mm tall.

## 7. What "done" means

1. The dial follows the motor through whole runs, with no slip flag in normal use.
2. Contact-point readings meet R6.
3. It comes on and off the dial with the lock undamaged.
4. It survives hard stops with the lock undamaged.

## 8. Lessons from earlier builds

- On Cracker, the press fit on the shaft is loose and does not by itself stop the holder turning: "It's not the best" (11 Dec 05:57Z).
- Cracker as a whole "seems kind of wobbly" (rig brief). Whether the holder adds to it is not known.

## 9. Stuart's ideas

- **Decision:** "Let's us my gripper as a starting point then. Executive decision." **Information, meaning not clear:** "It's more than a tight fit." (11 Dec 11:38Z)
- **Decision:** "so let's do our best guess on the press fit plastic only connection to the shaft. Put put something in software to catch drift and flagging error and if that starts happening, then we will go back and redesign. But I don't want to get into paralysis by analysis by printing a bunch of test pieces to make sure that never happens. Just catch it and we will revisit it if it becomes an issue." (11 Dec 12:08Z)
- **Intent, how tight:** "It still has to be able to be put on the shaft ... it just has to go on and not slip. Not the exact correct tightness" (12 Dec 03:59Z, item 6).
- **Hunch (information):** "i feel like if I had made the press fit tighter and lengthed the hole length so more contact area with shaft it would work just as well if not better" (11 Dec 05:57Z). A candidate for step 3, inside the press-fit decision.

So the holder's step 3 starts from his holder "as a starting point" and a plastic press fit on the shaft, instead of open concepts (design-decision skill line 26: a part first asks whether a concept choice is still open).
