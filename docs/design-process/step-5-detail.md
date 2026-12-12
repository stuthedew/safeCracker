# Step 5, Detail and print prep

Status: Agreed 10 Dec 2026 01:41Z: Stuart, "didn't really read them but agree to best practice". The contents are Claude's proposal, tested by a fresh-context reviewer against Stuart's null-hypothesis rule.

**Purpose.** Turn the agreed layout into a part Stuart can print in one action, with every feature finished, checked and traceable. Textbook name: detail design (Pahl & Beitz phase 4; [Slocum Topic 1](https://ocw.mit.edu/courses/2-75-precision-machine-design-fall-2001/fde22c3c1be52641434edbadc992dc84_topic1designisaprocess.pdf) steps 7-8: "detailed engineering & manufacturing review", detailed drawings).
**Output.**
- The Fusion design: parametric, every dimension a user parameter with its source.
- Draft STEP exports in `cad/trial/<part>/` for checks (skill step 4); the released STEP committed at `cad/rig-vN/<part>/`.
- A print package.
- `docs/design/rig-vN/<subject>/detail.md`: check results, review, fit table, parts list, assembly steps, print record.

**Ends with** Stuart's go-ahead to print, on a decision card, because it spends his time and filament.

## What step 5 contains

1. **Detailed model** in Fusion through the Fusion MCP server, as in the printable-part-design skill, step 4:
   - one design per part;
   - bought parts as linked components;
   - every dimension a user parameter whose comment gives its source;
   - sketches fully constrained;
   - never saving over Stuart's designs.
2. **Design rules.** Every feature follows cad/README.md (overhangs, bridges, walls, holes, pins, bed-edge chamfers, heat-set inserts), using the clearances measured on Stuart's X1C where they exist.
3. **Change control.** The step-4 layout is the baseline. Any feature added now that sits in the load path or alignment chain (a hole, slot, fillet, insert boss or cable notch) is a change to that baseline, so the step-4 check it touches runs again. Sources: [NASA SE Handbook 6.5](https://www.nasa.gov/seh/6-5-configuration-management) (changes to a baseline are evaluated, approved, and then verified as implemented); [NASA 5.3](https://www.nasa.gov/seh/5-3-product-verification) (a fix may need verification "planned and performed again").
4. **Interference and fit check** in the assembly, with [Fusion Inspect > Interference](https://help.autodesk.com/cloudhelp/ENU/Fusion-Model/files/SLD-INTERFERENCE.htm). Only intended overlaps (press fits) remain, each listed with its reason. Interference finds overlaps but not gaps that are too small, so fits are also checked against step 4's tolerance stack-up.
5. **Printability check.** Run `python cad/tools/print_check.py` with the stress direction and the views image. Claude looks at the image itself, and every flag is fixed or explained (skill step 5).
6. **Fit table**, in place of detailed drawings. For each fit-critical feature, list:
   - drawn size;
   - intended fit;
   - acceptable range;
   - how step 6 checks it (calipers or a test fit).

   The model is the part's definition, so formal drawings and GD&T are not used. That is Claude's judgment that they would be overkill here, agreed by the reviewer.
7. **Test coupons.** Each fit-critical feature without a measured clearance (press fit, bearing seat, insert hole, locating pin) is printed first as a small piece cut from the part, in the same filament, orientation and settings. All coupons go on one plate (skill step 8). Results go into cad/README, "Measured on Stuart's X1C".
8. **Engineering and manufacturing review** by a fresh-context reviewer (skill step 6; Slocum step 7), for parts that carry load or set alignment, as the skill scopes it.
   - **Engineering half:** every step-2 requirement and step-4 limit traces to a feature or parameter of the model, with no drift from the layout.
   - **Manufacturing half:** the Design for Additive Manufacturing worksheet as a checklist ([Booth et al. 2017, J Mech Des](https://engineering.purdue.edu/cdesign/wp/wp-content/uploads/2017/08/Joran-JDM.pdf)). It has eight categories and took a median of 2.7 minutes. In a university print lab, failed or reprinted prints fell from 33.1% to 6.0% when the worksheet was required and a lab monitor reviewed it (only 33 prints used the worksheet). A course study with no review or iteration found no effect. The worksheet was built for novices and overlaps print_check, so it is a prompt for review, not a score.
9. **Parts list and assembly steps.** List the bought parts, fasteners and inserts with quantities and links. Write 5 to 10 assembly lines: order of steps, insert installation, screw tightness. Sources: Pahl & Beitz detail phase (parts lists, assembly instructions); Slocum step 10 ("Fully document process").
10. **Print package, one action for Stuart** (his 28 Nov rule: he is the developer and only user).
    - **Target:** a Bambu Studio project file (3MF) with the step-4 settings table applied and the plate, orientation and supports already set. He opens it, checks the preview and prints.
    - **Claude's idea, likely to hit problems.** Bambu Studio's [command line](https://github.com/bambulab/BambuStudio/wiki/Command-Line-Usage) can export a project, but users report that it crashes on macOS ([forum](https://forum.bambulab.com/t/add-stl-step-file-to-a-3mf-from-the-command-line/221244)) and that it does not apply outside presets ([forum](https://forum.bambulab.com/t/cli-cannot-apply-external-presets/197842)).
    - **Candidates, tried in order on the first part, time-boxed:**
      1. the command line;
      2. editing a template project Stuart saves once;
      3. Claude driving Bambu Studio on his Mac.
    - **Fallback:** the settings sheet from the agreed flow.
    - **The package also gives:** the filament and why, the orientation, the supports expected, post-processing (support removal, heat-set inserts, drilling critical holes per cad/README), and what to look for in the preview (skill step 7). The slicer preview has the last word.
11. **Print record:**
    - filament (brand, type, colour);
    - the settings file;
    - Bambu Studio version;
    - nozzle;
    - printer;
    - date;
    - the part's revision, its STEP git commit and its Fusion version number.

    This lets step 6 results trace back to exactly what was printed ([NASA 5.3](https://www.nasa.gov/seh/5-3-product-verification): record the version of the product and of the tools used). cad/README notes "Filament for these prints was not recorded" for the 8-9 Dec prints; this closes that gap.

12. **Verification plan, written before printing** (added 10 Dec from the step-6 review). For each requirement verified by test, inspection or demonstration, write down:
    - the instrument;
    - the steps;
    - the number of repeats;
    - the pass criterion.

    Choose each instrument with a feasibility calculation (rule 3) so that its expanded uncertainty is at most one third of the tolerance. Follow bench-test skill steps 1-3: state up front the single question each test answers (Stuart's rule). Fixing the criteria before the data exists keeps them honest ([NASA 5.3](https://www.nasa.gov/seh/5-3-product-verification), verification preparation; [JCGM 106](https://www.oiml.org/en/files/pdf_g/g001-106-e12.pdf) 8.2.3).

## How it runs
1. Claude models in Fusion through a Remote Control session on Stuart's Mac (Fusion open). Stuart can watch and edit.
2. Checks 3-6, then fixes.
3. Coupons for fit-critical features with no measured clearance, and any other test print skill step 8 calls for. Stuart prints the one plate and reports the result.
4. Fresh-context review.
5. Print package and record. Stuart approves printing on a card.

**Scaling:** every printed part gets items 1-7 and 9-11. The review (item 8) covers parts that carry load or set alignment, as the skill already says.

## People vs AI check (Stuart 9 Dec 23:06Z)
- **Claude writing CAD:** in one study, rendering AI-generated CAD and checking the pictures cut geometric errors modestly ([Alrashedy et al. 2025](https://arxiv.org/html/2410.05340v2): 7.3% lower point-cloud distance, 5.5% higher compile rate). That study used GPT-4 writing CadQuery code, not Fusion through MCP. Our checks are the views image, the interference check and the fit table. Stuart watching in Fusion is Claude's idea, not a tested method.
- **DfAM worksheet:** validated with people (students and print-lab users). Here it is a checklist for an AI reviewer, and no AI study was found.
