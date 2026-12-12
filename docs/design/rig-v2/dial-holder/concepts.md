# Concepts: rig v2 dial holder

Rig v2 · Status: Draft

Design process step 3 (concepts) for the rig v2 dial holder, the part Stuart calls the gripper. The holder runs as a part upgrade (design-decision skill, "Around every step"), so the rest of Cracker is fixed context. Inputs: `brief.md` and the requirements Stuart approved on 12 Dec 2026 (`requirements.md`, DH-1 to DH-15).

**Result:** no concept choice is open. Stuart's own gripper, with a plastic-only press fit on the shaft, is the concept, and step 4 sizes it.

## 1. Gate: is a concept choice still open?

No. In a part upgrade, step 3 first asks whether the existing build already fixes how the part works; if it does, step 3 records that instead of comparing new concepts (`docs/design-process/step-3-concepts.md`, open question, option A; Pahl and Beitz skip conceptual design when known solutions allow it). Stuart's decisions fix all four functions (brief item 9):

- "Let's us my gripper as a starting point then. Executive decision." (11 Dec 11:38Z)
- "so let's do our best guess on the press fit plastic only connection to the shaft. Put put something in software to catch drift and flagging error and if that starts happening, then we will go back and redesign." (11 Dec 12:08Z)
- How tight: "it just has to go on and not slip. Not the exact correct tightness" (12 Dec 03:59Z).

These are his decisions, so they change only after a case is put to him (project rule 6). "Starting point" is his word: step 4 may resize any feature of his gripper. This record goes to Stuart at the step 3 hand-off so he can overrule it (option A).

## 2. The concept, measured from his model

Source: the `Dial Mount` body in his Cracker model (`cad/trial/prototype/prototype.step` in his local copy of the repository on his Mac, not committed; his Fusion export of 8 Dec 2026), measured by `concepts_measure.py`. Its output is in `concepts_measure_output.txt`.

| Function (`requirements.md`) | How his gripper does it | Measured in his model |
|---|---|---|
| FN-3, attach to the dial and release by hand | A ring slides over the knob; 36 teeth sit in the knob's 36 grooves | Ring 61.4 mm outside, 51.4 mm inside, 5.0 mm tall. Teeth 1.16 mm deep, 1.05 mm wide |
| FN-1 and FN-2, carry torque and angle | Four arms run from the ring up to a cross-shaped plate on the hub | Arms 7.6 mm (around the dial) by 5.1 mm (radially). Plate spokes 5.3 mm wide by 4.7 mm thick |
| FN-4, stay fixed on the shaft | A hub with a round bore | Bore 5.30 mm across, 5.0 mm long. The shaft's tip is flush with the bore's lower end |

The teeth carry torque by pressing on the groove walls (a form fit), so the knob side does not rely on friction.

**Room around the gripper (DH-12):** the motor's mounting face is 34.0 mm above the knob's top, and the front shaft is 24.0 mm long from that face, matching DH-11. The shaft passes through Cracker's front bearing, whose lower face, like the front mount's, is 24.0 mm above the knob. So 14.0 mm of shaft lies between its tip and the front mount, and the bore uses 5.0 mm of it today. A longer bore can only grow toward the motor: below the hub there is no shaft.

**What his decision changes:** the bore becomes a plastic-only press fit. Today a metal ring does most of the holding: "a small metal ring mount screwed into plastic with a set screw against metal shaft is currently the main the keeping it from spinning but. It's not the best" (11 Dec 05:57Z). That ring is not in the model.

## 3. Demand screen

Each demand checked against how the concept works, not its present sizes.

| Requirement | Can the concept meet it? | Where it is settled |
|---|---|---|
| DH-1, scatter added to contact-point readings | Yes, by sizing: depends on stiffness and tooth fit | Step 4 |
| DH-2, twist per torque | Yes, by sizing the arms and spokes | Step 4 |
| DH-3, no slip | Knob side: form fit. Shaft side: his press-fit decision, with the firmware's slip check in use | Step 4 sizes the bore |
| DH-4, fixed offset | Yes: the tooth clearance sets it | Step 4 |
| DH-6, on and off by hand | Yes: his ring "has been on and off a million times" (10 Dec 21:16Z). The new press fit must also keep the gripper on the shaft when it is pulled off the knob | Step 4 |
| DH-7, no marks | Yes: no screw or clamp touches the dial | Inspection after each set-up |
| DH-8, holds for months | Yes, if the press fit keeps its grip as the plastic relaxes | Step 4, creep |
| DH-9, generous margin | Yes, by sizing | Step 4 |
| DH-10 to DH-12, fits knob, shaft and Cracker | Yes: his gripper sits there today. A longer bore has up to 14.0 mm of shaft to grip | Step 4 checks his assembly |
| DH-13, room temperature | Yes, by filament choice | Step 4 |
| DH-14, number at the index readable | To check: seen from in front, the 61.4 mm ring covers the dial's cone out to that size, and the arms pass over it | Step 5 inspection |
| DH-15, printed or bought | Yes: printed | Kept |

No demand fails because of how the gripper works. Everything still open is sizing.

## 4. Backup

None chosen ahead of time. If the slip check flags drift, Stuart's plan is to "go back and redesign" (11 Dec 12:08Z).

## 5. Premortem: if this gripper failed, why?

1. **The bore slips, or loosens over months as the plastic relaxes** (DH-3, DH-8). Countermeasure: step 4 sizes the bore's length and fit, starting from his hunch, "if I had made the press fit tighter and lengthed the hole length so more contact area with shaft it would work just as well if not better" (11 Dec 05:57Z). Stuart offered a small test print to check it (12 Dec 05:15Z: "We can print some small test piece for press fit"). The firmware's slip check catches drift in use (his 12:08Z decision).
2. **The arms or spokes twist too much, so readings scatter** (DH-1, DH-2). Countermeasure: step 4 sizes them to DH-2.
3. **The tooth clearance adds play** (DH-4). Countermeasure: step 4 sets the clearance, using fits measured on his X1C where they exist (`cad/README.md`, "Measured on Stuart's X1C").
4. **A longer hub rubs on Cracker's front mount** (DH-12). Countermeasure: step 4 keeps a clearance below the front mount, inside the 14.0 mm of shaft.
5. **The gripper comes off the shaft when Stuart pulls it off the knob** (DH-6). Countermeasure: step 4 sizes the press fit for the pull as well as the torque.

Checked and dropped: the hub splitting along a layer line from the press fit. The `printable-part-design` skill (steps 1 to 3) shows why it is not a risk. The press fit stretches the plastic around the bore. The bore is a fit-critical hole, so it prints with its axis vertical (skill, step 3), as the 5 mm shaft bore Stuart has already printed did (`cad/README.md`, "Measured on Stuart's X1C"). The stretch then runs along the layers, not across them. Stuart raised this on 12 Dec 05:11Z: "It didn't do the 3d printer skill and see won't print in an orientation that would all a layer line split at hub".

Checked and dropped: the motor's axis sitting off the dial's. In his model the motor shaft, the dial and the gripper share one centre line (`concepts_measure.py` reads all three centres at 0.000 mm). Stuart, 12 Dec 05:14Z: "The prototype rig is sized and the sparrows vault and prototype are sitting on a flat surface they are perfectly in line".

## 6. Requirement changes

None found.

## 7. Left out, and why

The function-means chart, new concepts, helper sessions, the prior-build search and the Pugh comparison were not run, because the gate found no open choice (step-3 file, option A: "never systematic for its own sake").
