# Step 3, Concepts

Status: Agreed 10 Dec 2026 00:43Z: Stuart, answering the approval card, "whatever is researched best practice" (per-part gate chosen as the researched option). The contents are Claude's proposal, tested by a fresh-context reviewer against Stuart's null-hypothesis rule.

**Purpose.** Compare several ways of working (working principles) against the agreed requirements before any shape is drawn, so the design does not lock onto the first idea or onto Cracker.
**Output.** `docs/design/rig-vN/<subject>/concepts.md`, with sketches and calculation scripts in the same folder.
**Ends with** Claude choosing the concept from the evidence and reporting the choice, the backup and the reasons to Stuart in a few lines. Choosing a concept is an engineering question, so it is not put to him (Stuart, 10 Dec 21:34Z: "he doesn't ask me if the safety factor is adequate. It either is or it isn't"; 11 Dec 01:55Z, after a concept card: "why is it asking me these decisions? Isnt that an engineering question?"). A card goes to him only when the choice turns on his intent or a real trade-off he owns, such as his time, money, or how the robot behaves for him. The chosen concept is the baseline for step 4 (C: he can overrule it). Step 4 starts only after he has looked at the report (design-decision skill).

## What concepts.md contains

1. **Function-means chart** (textbook name: morphological chart). Each function from step 2, ideally no more than 10 at this level, with two or more ways ("means") of doing each, in words. Combinations are checked for compatibility (do the means work together?) before they become concepts. Sources: [Cambridge IfM](https://www.ifm.eng.cam.ac.uk/research/dmg/tools-and-techniques/morphological-charts/) ("Ideally, there should be no more than 10"; carry forward only feasible combinations); Pahl & Beitz combine sub-function solutions into variants ([summary](https://theoriesaboutengineering.org/gerhard_pahl_and_wolfgang_beitz.html)).
2. **Strategies first, then concepts.** A strategy is "an approach to solving a problem, but it does not include mechanism detail"; a concept is how to carry it out. Source: [Slocum, MIT 2.75 Topic 1](https://ocw.mit.edu/courses/2-75-precision-machine-design-fall-2001/fde22c3c1be52641434edbadc992dc84_topic1designisaprocess.pdf), slides 1-7, 1-15, 1-20.
3. **At least two concepts generated.** Quick first-order calculations and the demand screen (item 6a) come first. Only survivors get the full write-up:
   - a rough labelled sketch (Slocum 1-20: "A simple hand-drawn isometric figure often suffices"; "A simple solid model can also be very useful");
   - how it is built: printed, bought, or both (design-decision skill, "Feasibility and fabrication");
   - an FRDPARRC table for its key requirements: functional requirement, design parameter, analysis, references, risk, countermeasure (Slocum 1-13);
   - first-order analysis only: hand calculations or a short script (Slocum 1-20), with the feasibility ratio, signal versus limit with uncertainty (project rule 3);
   - its share of the step-2 error budget for the measurement path (Slocum, [Error Budgets](https://meddevdesign.mit.edu/wp-content/uploads/simple-file-list/FUNdaMentals-Chapters/Precision-Machine-Design-Error-Budget.pdf)).
   If only one concept survives, say so and present it alone (design-decision skill, "Present the options").
4. **Stuart's ideas** from brief item 9 enter as concepts, labelled as his. When his and another are close overall, recommend his (project rule 8).
5. **Prior builds, only after our own concepts exist** (Stuart 16:19Z: "Agree with fixation work and waiting till step 3"; [Linsey et al. 2010](https://www.lrdc.pitt.edu/Schunn/papers/JMD041003.pdf)): Cracker, patents, tools professionals use for the same job (read their manuals, product pages and patents; write "none found" only after those, and say what was searched), published robots. A professional tool outweighs a hobby build (Stuart, 11 Dec 03:49Z: "Why did you look at sparkfun's safe cracker (some guy doing a diy project) over a proffessional auto dialer"). Each enters the same comparison. A consensus among professionals doing the same task outweighs Claude's own reasoning, still checked against physics (Stuart, 8 Dec). Hybrids that borrow from them are allowed.
6. **Comparison.**
   a. Demand screen: drop any concept that fails a demand (pass/fail requirement), with the calculation that shows it.
   b. Pugh matrix against a reference concept (the "datum"). Criteria are the wishes. Marks are better (+), worse (-), same (S), and "?" where the answer is unknown, which triggers an investigation. Combine strengths into hybrids and improve weak points between runs; re-run with a different datum. No weights at this stage. First datum: Cracker, because it is measured, well understood, and works on the vault; if a prior build is clearly stronger, use that instead. Source: [Frey et al. 2009](https://link.springer.com/content/pdf/10.1007/s00163-008-0056-z.pdf), sec. 2.1 (datum "well understood and known to be generally strong"; "?" from Pahl & Beitz; hybrids between runs; their example uses a different datum each run; Pugh found numerical weighting "not well suited to concept design").
   c. Only if two stay close: weighted scoring with the step-2 wish priorities, plus a check whether plausible weight changes flip the winner. Source: Ulrich & Eppinger, [MIT 15.783J concept selection](https://www.ocw.mit.edu/courses/15-783j-product-design-and-development-spring-2006/4a44d148fc00f946862177da626cb069_cls9_cncpt_sel_6.pdf), slides 4, 7, 12 (also "beware of the best average product").
7. **Unknowns.** When a verdict hinges on a number first-order analysis cannot settle, write the question down. If the choice depends on it, settle it before choosing: a calculation, a small test print, or a simulation "where appropriate" (Stuart 15:30Z, 15:55Z), meaning when it answers that stated question. The simulation tool comparison planned for step 4 then happens early. Otherwise it becomes a step-4 risk.
8. **Rig run only: architecture.** Modules, which interfaces stay clean (gripper-to-shaft and rig-to-safe, agreed; [Ulrich 1995](https://me.psu.edu/simpson/courses/me546/ulrich.RP95.prod-arch.pdf)), and the part list. Each part gets its share of the rig requirements and error budget, which its own step 2 starts from ([NASA SE Handbook 4.3](https://www.nasa.gov/seh/4-3-logical-decomposition)). Each part also gets the gate in the open question below.
9. **Decision record and backup.** Why the pick won, and one backup concept in case it fails in step 4 (Pahl & Beitz step 2.5: "one or two back-up solutions").
10. **Requirement changes** found while comparing, listed for Stuart (Ulrich & Eppinger refine specifications after concept selection; step 2 says changes go back to him).
11. **Premortem on the recommended concept.** Assume it failed in use, list why, then add countermeasures or change the pick ([Klein, HBR 2007](https://wiki.duraspace.org/download/attachments/104563925/ProjectPremortem.pdf?api=v2): imagining the failure already happened raised correct reasons by 30%, Mitchell, Russo & Pennington 1989).

## How it runs

1. Before showing any of its own concepts, Claude asks Stuart once for concept ideas not already in the brief. "None" is fine. ([Mullen, Johnson & Salas 1991](https://informahealthcare.com/doi/full/10.1207/s15324834basp1201_1): people who generate ideas alone and pool them afterwards beat groups that brainstorm together, "in terms of both quantity and quality".)
2. Claude builds the function-means chart, then strategies, then concepts. **Claude's idea, labelled:** in parallel, two or three fresh-context helper sessions generate concepts independently from the same brief and requirements, each with a different engineering background (for example precision machine design, robotics, design for 3D printing), asked to reason step by step, never shown each other's work, pooled afterwards. Not more than three: more samples mostly repeat (Si et al. 2024) and adding agents gives diminishing returns (Chen et al. 2026). The backgrounds are for breadth only; they do not make answers more correct (Zheng et al. 2024). Evidence: [Ma et al. 2025](https://codesign.berkeley.edu/papers/ma-llmdiverse-JCISE) (AI concept sets less diverse than human sets); [Feng, Hélie & Panchal 2025](https://www.cambridge.org/core/product/3B346E253508337A4EE899499BE49D9B/core-reader) (separate prompts with different backgrounds gave more diverse concepts; one prompt listing all backgrounds gave the least). Limits: Feng measured diversity of terms only, not quality or feasibility, and neither study used helper sessions.
3. Quick calculations and demand screen; then sketches, FRDPARRC tables and error-budget shares for survivors.
4. Prior-build search; add to the comparison; hybrids.
5. Pugh runs; weighted scoring only if two stay close.
6. Premortem on the leader.
7. Fresh-context review, given the requirements, concepts and premortem but not Claude's pick (design-decision skill, "Fresh-context review").
8. Claude chooses: the best by the evidence, and his concept when it is close (project rule 8). Stuart gets a short report: the choice, the backup, and why.
9. Saved to the repo.

## Open question for Stuart: does every part get its own step 3?

- **A. Gate (recommended).** After the rig's concept, each part's step 3 opens with one question: is a concept choice still open, or does the rig concept already fix how this part works? In a part upgrade, the existing rig takes the rig concept's place. If fixed (a spacer, say), step 3 is a one-line record with the reason, shown on that part's card so Stuart can overrule it. Otherwise, full step 3. Source: Pahl & Beitz decide before conceptual design whether "a conceptual elaboration is really needed", and skip it when known solutions allow going straight to embodiment; also "never systematic for its own sake".
- **B. Full step 3 for every part,** like steps 1 and 2. Costs Stuart a concept card for every part, including parts with only one sensible way to work.

## People vs AI: does research on people apply here?

Stuart asked (9 Dec 23:06Z) whether step 3 assumes AI thinks like people. Each element checked:

| Element | Evidence is about | AI-specific evidence | Verdict |
|---|---|---|---|
| Stuart's ideas first | People | Ideating alone before using an LLM kept more original ideas ([Qin et al., CHI 2025](https://www.arxiv.org/abs/2502.06197)); designers shown AI images fixated more and produced less variety ([Wadinambiarachchi et al., CHI 2024](https://arxiv.org/html/2403.11164v1)); writers' stories moved toward the AI idea they saw ([Doshi & Hauser 2024](https://pmc.ncbi.nlm.nih.gov/articles/PMC11244532)) | Stronger than before |
| Other builds only after own concepts | People (Linsey 2010) | LLMs anchor on hints in the prompt, and telling them to ignore the hint, chain-of-thought or reflection did not fix it ([Lou & Sun 2024](https://arxiv.org/abs/2412.06593v2), preprint). AI also fixates on conventional designs from its training data ([Chen et al. 2025](https://arxiv.org/html/2502.05870v1), preprint, 10 users) | Holds for what is in the prompt; does not remove anchoring on well-known builds Claude already learned in training |
| Separate helper sessions | AI | LLM concept sets less diverse than human ones (Ma et al. 2025); separate persona prompts more diverse (Feng et al. 2025); 4,000 sampled ideas gave about 200 unique ([Si et al. 2024](https://arxiv.org/html/2409.04109v1)); agents that talk to each other converge, so keep them independent ([Chen et al., ICML 2026 workshop](https://icml.cc/virtual/2026/77869)); personas don't improve accuracy ([Zheng et al., EMNLP Findings 2024](https://aclanthology.org/2024.findings-emnlp.888/)) | AI evidence directly; keep independent, 2-3 sessions, breadth only |
| Fresh-context review | AI | LLMs "struggle to self-correct their responses without external feedback" ([Huang et al., ICLR 2024](https://iclr.cc/virtual/2024/poster/18956)) | Supports a separate reviewer; the checks with real weight stay external: calculations, sources, Stuart |
| Premortem | People (Klein 2007; Mitchell et al. 1989) | No study found (searched: LLM premortem, prospective hindsight prompting) | Kept: cheap, and the failure list goes to Stuart, a person; the 30% figure does not carry over to AI |
| Function-means chart, Pugh, scoring, gate | Engineering methods | Not about cognition; work on facts and calculations whoever runs them | Unchanged |

Consequence for the training-data caveat: the function-means chart forces at least two means per function, and Stuart's own ideas come first, so the concept set does not rest on Claude's memory of known builds alone.

## Left for step 6
Reflect on the process after selection (15.783J slide 4).
