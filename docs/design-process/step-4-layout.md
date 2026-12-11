# Step 4, Layout and sizing

Status: Agreed 10 Dec 2026 00:54Z (Stuart tapped "Approve, pilot both tools"); tool decision changed 00:57Z to CalculiX only, with picture summaries (his words below). The contents are Claude's proposal, tested by a fresh-context reviewer against Stuart's null-hypothesis rule.

**Purpose.** Turn the chosen concept into sized geometry before the detailed model: layout, load path, main dimensions, bought parts, filament, print orientation and print settings, each with a stated basis and checked by analysis. Textbook name: embodiment design (Pahl & Beitz phase 3; [Slocum Topic 1](https://ocw.mit.edu/courses/2-75-precision-machine-design-fall-2001/fde22c3c1be52641434edbadc992dc84_topic1designisaprocess.pdf) steps 5-6, modules then components; [NASA SE Handbook 4.4](https://www.nasa.gov/reference/4-4-design-solution-definition/)).
**Output.** `docs/design/<subject>/layout.md`, with calculation scripts, simulation files and result images in the same folder.
**Ends with** a short report to Stuart; the layout is then the baseline for step 5. Layout and sizing are engineering, so there is no approval card unless a choice turns on his intent or a real trade-off he owns (see step 3, "Ends with").

## What layout.md contains

1. **Spatial layout.** Envelope of each module, rough scale layout, interference, cable routing (stepper, AS5600 board), and tool access for assembly (Slocum 1-22: a module has an envelope and defined inputs and outputs; Pahl & Beitz preliminary layouts). Where two layouts are both open, compare them as in step 3 (NASA 4.4).
2. **Load path.** Trace every step-2 load case from the dial to the table through each part and joint, and say how each joint carries it (clamp, press fit, bearing, bolt). Paths short, direct and symmetric (Skakoon, *The Elements of Mechanical Design*, ASME Press 2008, Part I rule 4; [outline](https://www.secs.oakland.edu/~latcha/me486/MechanicalDesign.pdf)).
3. **Constraint check.** Each part held exactly once in each direction; no over-constraint that binds, for example between the stepper shaft and the dial (Skakoon Part I rule 3).
4. **Internal loads per part,** derived from the outer load cases (step 2 left these to step 4). Includes assembly loads: bolt clamping, heat-set insert installation, press fits.
5. **Error budget split.** The step-2 measurement-path total divided among parts and joints, giving each a stiffness or deflection limit ([Slocum, Error Budgets](https://meddevdesign.mit.edu/wp-content/uploads/simple-file-list/FUNdaMentals-Chapters/Precision-Machine-Design-Error-Budget.pdf)). Joints count; a printed clamp can be the softest link.
6. **Tolerance stack-up** along the alignment chain, using the clearances measured on Stuart's X1C (cad/README.md, "Measured on Stuart's X1C").
7. **Bought parts,** chosen by the part-selection skill, with datasheet dimensions.
8. **Filament per part,** chosen by the printable-part-design skill, "Choosing the filament": screen the Bambu Lab store's filaments only on limits a bigger section cannot fix (temperature, exposure, rubbing), rank the survivors PETG, PLA, ASA (Stuart, 10 Dec 22:02Z), and size the top survivor here. Stiffness, across-layer strength and creep are met by sizing in items 10-13. Data-sheet strengths come from ideal specimens and are a best case (cad/README: "at best this strong"); the calibration test in item 11 gives the real value. Creep under held load checked for the chosen filament (PETG: [Stankevics et al. 2025](https://www.mdpi.com/2073-4360/17/15/2075); creep data for any other filament researched at first use). Fatigue is checked if step 2 sets a cycle count; sources for printed-part fatigue are researched at first use.
9. **Orientation,** set from the functional surfaces before detailed geometry (skill, "When a limit fails") and ranked by printable-part-design step 3 (the stretched direction runs along the layers first). Run the print check on the rough layout body.
10. **Main dimensions sized by first-order calculation** (beam, plate, torsion, bolted-joint formulas) against each limit, with margins only from a researched basis (rule 1).
11. **Simulation where appropriate** (Stuart 15:30Z, 15:55Z): only when a question written down first cannot be answered by first-order calculation within its uncertainty, for example stress around a hole or the stiffness of a shape no formula covers. Every run follows [NAFEMS R0098](https://www.nafems.org/publications/resource_center/r0098/) (Adams 2008: 5.2 convergence, 6.3 boundary conditions, 9.1-9.2 pre- and post-analysis checks, 10.4 correlation to test):
    - a hand-calculation estimate before the run, compared after;
    - mesh convergence;
    - reaction forces equal to the applied loads;
    - the expected error stated honestly. For stiffness, published models of printed parts came within about 9% at full density ([Gonabadi et al. 2022](https://link.springer.com/article/10.1007/s00170-021-07940-4), PLA, detailed model) and mostly within 15%, up to 25% over, with explicit infill ([Martulli et al. 2021](https://re.public.polimi.it/bitstream/11311/1189096/1/Preprint.pdf)). Neither covers strength.
    - **Calibration test (Claude's idea, from R0098 10.4):** the first time a filament and settings combination is modelled, Stuart prints one small beam and measures its deflection under a known weight, to check the model's stiffness. One test per combination, not per part.
12. **Print settings table, with every setting's basis** (Stuart 16:53Z). Columns: setting, value, basis (cited test, calculation or simulation), source.
    a. **Process settings** (layer height, line width, nozzle temperature, cooling, speed): held at the conditions behind the data used, because the data apply only at those conditions. Basis: "data valid at these settings".
    b. **Walls and top and bottom skins, sized from the requirement (Claude's method, labelled).** In bending and torsion the outer material carries most of the load. Size the shell thickness so that the shell alone meets the stiffness and strength limits, with the infill ignored (conservative). Wall count = that thickness divided by line width, rounded up. A fully dense part is the analysis anchor and the upper bound, not the default.
    c. **Infill, sized from what it must do:** carry shear and bearing under bolts and inserts, keep walls and top skins from buckling or sagging, and add core stiffness where the limit needs it. Pattern and density are taken from measured moduli for that pattern, for example [Bean et al. 2025](https://link.springer.com/article/10.1007/s40964-025-01200-7) for PETG gyroid. The shell-and-core model is Claude's simplification and covers stiffness only.
    d. **Variable infill** (denser where stress is high), only when a mass or print-time wish exists. Candidate tool: [Strecs3D](https://3dprinting.com/news/keios-strecs3d-brings-free-stress-driven-infill-to-3d-printing-slicers/) (Keio University, free; stress-driven infill regions exported to Bambu Studio). Its authors measured 1.88 times the bending stiffness at equal mass, against uniform 14% infill in PLA; that is stiffness, not strength. Conflict: [Hutton & Bartolai (SFF 2023)](https://utw10945.utweb.utexas.edu/sites/default/files/2023/063%20NovelConceptstoIntegrateDenseandSparseInfillRegionsinMaterialExtrusionAMParts.pdf), citing Bartolai's thesis, report that dense infill added at a high-stress region "does not significantly increase the strength of the region, due to the defects at the boundary". Stuart's CNC Kitchen suggestion (simulate, then reinforce stressed regions with slicer modifiers) is the manual version of this idea.
    e. **A part with no load case** (checked after item 4's assembly loads) gets Bambu Studio's system-profile values for that filament, with "no load case; maker's profile" as the basis.
    f. **Shape and settings together** (Stuart 15:55Z, "synergistically"): the model carries the wall thickness and the infill core, and settings are re-derived after every shape change. Neither is fixed first.
13. **Across-layer re-check.** Stresses across the layers against the data-sheet Z strength, using a combined-stress criterion researched and cited at first use; keep stresses in the linear range, because linear analysis does not predict strength near yield (Bean et al. 2025). Change shape or orientation and repeat (agreed loop). Move to another filament only after the fixes in the skill's "When a limit fails" section fail.
14. **Assembly and maintenance.** How the part goes in, comes out and is repaired; whether to split or merge parts ([ISO/ASTM 52910:2018](https://www.iso.org/standard/67289.html), 5.2 design opportunities, 6.6 geometry, 6.7.2 mechanical properties).
15. **Premortem** on the layout (agreed in the flow); then a fresh-context review of load path and orientation (printable-part-design step 6).

## Simulation tool comparison (Stuart 16:23Z: not chosen yet; compare, with Fusion as one candidate)

| Tool | For | Against |
|---|---|---|
| Hand-calculation scripts | Fast, checkable, already the step-2 pattern | Simple shapes only |
| Fusion Simulation | Same CAD, no export; Stuart sees and clicks the model; adaptive mesh refinement with convergence plots, bonded and separation contacts ([Autodesk](https://www.autodesk.com/products/fusion-360/blog/static-stress-simulations-autodesk-fusion/)); nonlinear, modal and shape optimisation; unlimited education credits; CNC Kitchen's workflow | Isotropic materials (matters less for near-dense parts); cloud solve; no simulation API found, so Stuart clicks Solve each run |
| CalculiX, run by Claude | Orthotropic materials; scripted and rerunnable in the cloud; no Stuart time per run. Pilot 10 Dec: a plain cantilever within 1.2-1.6% of beam theory ([script](fea-example/cantilever.py)) | Only a plain box tested so far; orthotropic run not checked against a known answer; meshing a real part, contacts and bolts untested. AI agents make setup errors ([FEABench](https://www.arxiv.org/pdf/2504.06260): runnable calls 88% of the time, almost no correct answers, defaults mistaken for results), so item 11's checks are mandatory |
| FreeCAD FEM (CalculiX inside) | Free, runs on a Mac; Stuart can open and inspect Claude's CalculiX model | Another program to learn |
| Ansys Student / Discovery | Industry standard | Windows only ([Ansys](https://ansys.synopsys.com/academic/students/ansys-student)) |
| SimScale | Browser-based | Free plan: 10 full simulations a year ([pricing](https://www.simscale.com/product/pricing/)) |
| Onshape Simulation | Browser-based | Listed for the Educator plan; Student plan not confirmed |
| Physical test print | The real answer | Stuart's time; used only as the calibration test in item 11 |

**Decided (Stuart, 10 Dec 00:57Z): "Calculix only."** Claude runs every simulation in CalculiX. Before each new kind of analysis, Claude runs the setup on a published known-answer problem: NAFEMS-style benchmarks, a plate with a hole for stress concentrations, a textbook contact problem for contact. Plain bending is already checked (cantilever within 1.6% of beam theory). Fusion stays as a fallback for a case no known-answer problem covers. Hand calculations still come first, and Stuart's calibration beam test still checks the model against reality.

**Visuals for Stuart** (his request, 00:57Z: "can you still give me visuals on simulation so i can watch and understand what is going on to (can be summary after the simulation is run) just because i find it interesting"): every simulation ends with a short picture summary: the mesh, the deformed shape (exaggerated), the stress map with the highest point marked, and the convergence plot, each with one plain sentence on what it shows.

## How it runs
1. Claude drafts layout.md from the concept, requirements and error budget: layout, load path, constraint check, internal loads, hand-calculated sizes.
2. Simulation questions are written down, then run with item 11's checks.
3. Settings table, across-layer re-check; loop until every limit passes.
4. Premortem; fresh-context review.
5. Stuart gets a one-screen report per part (load-path sketch, key numbers, settings table). No approval card, unless a choice turns on his intent or a trade-off he owns.

**Scaling:** every part gets all items. Simulation scales by itself ("where appropriate"), and a part with no load case gets the maker's profile with that stated basis. No separate gate is needed.

## People vs AI check (Stuart 9 Dec 23:06Z)
- Premortem: evidence comes from studies of people only; no AI study found.
- Fresh-context review: [Huang et al., ICLR 2024](https://iclr.cc/virtual/2024/poster/18956) (AI models do not self-correct without outside feedback).
- Claude running simulations: FEABench (above). Hence the hand-calculation check, reaction check, convergence check and calibration test.
