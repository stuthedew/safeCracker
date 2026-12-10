# Step 6, Verify and learn

Status: Agreed 10 Dec 2026 01:41Z: Stuart, "didn't really read them but agree to best practice". The contents are Claude's proposal, tested by a fresh-context reviewer against Stuart's null-hypothesis rule.

**Purpose.** Show, with recorded evidence, three things:
- the printed part meets each requirement (verification: the product "was done right");
- the rig does its job on the Sparrows vault (validation: "the right product was done");
- what we learned is turned into changes that the next design will actually read.

Sources: [NASA SE Handbook 5.3](https://www.nasa.gov/seh/5-3-product-verification), [5.4](https://www.nasa.gov/reference/5-4-product-validation).

**Output.** `docs/design/<subject>/verification.md`, holding the verification matrix, the discrepancy reports and the debrief. Lessons also update cad/README, the skills (through rule-change) and the next version's brief and requirements.

**Ends with** Stuart's OK on a card that the part is done. The step closes only when every discrepancy report is closed (NASA 5.3: "closure of all discrepancy and nonconformance reports").

## Contents

1. **Verification matrix.** One row per step-2 requirement, carried out to the plan written in step 5 (item 12), before printing. Each row records:
   - the method: test, inspection or demonstration, or analysis already done in step 4;
   - the pass criterion;
   - the result;
   - the evidence (a measurement, photo or file);
   - the versions of the requirements set, the part, the settings and the tools, from the step-5 print record.

   Instruments are checked first, for example calipers zeroed and read against a known reference (NASA 5.3: report each requirement, method, conditions, results, anomalies, corrective actions and versions; calibrated instruments).
2. **Fit table.** The step-5 fit table is checked feature by feature. Coupon results are reused unless the part differs from the coupon. Measured clearances go under cad/README, "Measured on Stuart's X1C".
3. **Decision rule near a limit (Claude's choice of the ISO default, labelled).**
   - Each measured demand (pass/fail requirement) states its uncertainty, from the instrument's specification plus the repeat scatter.
   - A result closer to the limit than 2u, twice the standard uncertainty, has not been shown to pass. With simple pass/fail near a limit, the chance of a wrong decision "can be as large as 50 %". The ISO 14253-1 default guard band of 2u keeps false acceptance at about 2.3% or less ([JCGM 106:2012](https://www.oiml.org/en/files/pdf_g/g001-106-e12.pdf), 8.3.1.2 and 8.3.2.3).
   - Rows verified by analysis use step 4's stated model error.
   - When a result falls inside the band, Stuart chooses:
     - accept it as is, a documented waiver ([NASA 6.5](https://www.nasa.gov/seh/6-5-configuration-management));
     - measure again with a better instrument;
     - change the design.

   This costs nothing unless a result sits near a limit. Because step 5 picks instruments with an expanded uncertainty of at most a third of the tolerance, it should rarely trigger.
4. **Model check, using only measurements the matrix already takes.** Where a matrix row measures something step 4 predicted, the difference updates the material model and the expected error for the next design ([NAFEMS R0098](https://www.nafems.org/publications/resource_center/r0098/) 10.4, correlation to test). No extra tests: step 4's calibration beam is the dedicated model check.
5. **Validation on the Sparrows vault.** The plain-words "done" items from brief item 7, demonstrated in real use by Stuart, the intended user (NASA 5.4: in the intended environment, by "anticipated operators and/or users whenever possible"). Validation runs again after any fix to a part in the torque path.
6. **Life.** Run any life test from step 2 to its cycle count, comparing the performance checks on the first and last cycles against pass criteria set beforehand ([NASA-STD-5017B](https://standards.nasa.gov/sites/default/files/standards/NASA/B/2022-12-06-NASA-STD-5017B-Approved.pdf) 4.19.3.8-4.19.3.9). A cycle test does not show effects of time, such as creep, because "life testing evaluates cycle life and not calendar life" (same standard, 4.6.3). So each creep requirement, and each high-count fatigue requirement that step 2 leaves untested, is re-inspected after a set number of runs, fixed in the plan (step 2 hold times; [Stankevics et al. 2025](https://www.mdpi.com/2073-4360/17/15/2075), PETG creep). The re-inspection is Claude's idea, labelled.
7. **Discrepancies.**
   - Stop and record.
   - Find whether the part or the test is at fault: list at least three possible causes and change one variable per test (bench-test skill).
   - Fix the right one and re-verify, then re-check earlier passes the fix could affect (NASA 5.3, 5.4).
   - Ways to settle a part that fails: use as is (waiver), rework, or reprint. Stuart decides. A fix that changes an agreed requirement goes to him first.
8. **Debrief (after-action review), right after the event**, on both the part and the process. It asks four questions ([Wharton](https://knowledge.wharton.upenn.edu/article/action-reviews-simple-yet-powerful-tool/)):
   - What did we intend?
   - What happened?
   - Why was there a difference?
   - What will we keep or change?

   Each action gets an owner and is tracked to closure. Evidence: in a meta-analysis, debriefs improved performance by about 25% over controls (d = 0.67), similar for teams and individuals. Facilitated debriefs looked stronger, but few studies lacked facilitation, and the effect of structure was not conclusive ([Tannenbaum & Cerasoli 2013, Human Factors 55(1)](https://cebma.org/assets/Uploads/Tannenbaum-Cerasoli.pdf)). That evidence comes from medical and training teams; applying it here is an inference. Here Claude is both facilitator and participant. The debrief also covers "reflect on the process", which step 3 left for this step (Ulrich & Eppinger, concept selection, slide 4).
9. **Where lessons go (Claude's inference, labelled).** Lessons go into the files the next design reads: cad/README measured values, the skills (through rule-change), the next version's brief (step 1, item 8 reads them) and requirements, and project memory. [GAO-02-195](https://www.gao.gov/products/gao-02-195) found that NASA's lessons were "not routinely identified, collected, or shared" and recommended "a means to disseminate key lessons to users". Putting lessons straight into the working files is Claude's way of meeting that.
10. **Later-version items.** Anything that belongs to a later version (brief item 2) is recorded there, not added to this one.

## How it runs
1. Stuart measures and demonstrates, following the step-5 plan. Claude records and analyses.
2. Discrepancies are handled and re-verified.
3. Debrief with Stuart right after, grounded in the recorded results.
4. Claude makes the updates: cad/README and memory directly; skills only through rule-change with Stuart's OK.
5. Stuart confirms the part is done on a card.

**Scaling (Claude's proposal, labelled):**
- Every part gets matrix rows for its own requirements.
- Validation on the vault runs once per version, and again after a torque-path fix.
- A debrief runs once per print batch and after any discrepancy.

## People vs AI check (Stuart 9 Dec 23:06Z)
- **Debrief:** the evidence comes from people. For Claude's half, AI reflection helped when grounded in outside feedback: [Reflexion, NeurIPS 2023](https://proceedings.neurips.cc/paper_files/paper/2023/hash/1b44b878bb782e6954cd888628510e90-Abstract.html) reached 91% versus 80% on a coding benchmark, using test results as feedback. It fails without outside feedback ([Huang et al., ICLR 2024](https://iclr.cc/virtual/2024/poster/18956)). Carrying that over to an engineering debrief is an inference. The debrief therefore rests on measured results, not on recollection.
