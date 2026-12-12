# Step 1, Frame the task (agreed 9 Dec 2026)

Purpose: agree in writing on the problem before anyone proposes a solution. Output: a "task brief" (textbook name: project definition), saved as `docs/design/rig-vN/<subject>/brief.md` with its status line ([versions.md](versions.md)), linked from `docs/README.md`. Ends with Stuart's OK on a decision card (his tap, or his words quoted in the brief); after that the brief is the baseline and any change goes back to him.

Contents. Every item names its source (Stuart's message, a repo file, memory) or is marked Assumed or Open:
1. Mission statement: one sentence, names no solution, measurable.
2. Version: which rig version (rig v1 original prototype, rig v2 polished prototype, rig v3 finalish design; [versions.md](versions.md)); what is in it; Stuart's ideas for later versions, quoted. Those ideas shape no other item and no requirement, interface or constraint of this version (Stuart, 12 Dec 04:12Z: "No swappable joint. This is designed only for sparrows vault proof of concept. Will start over for final").
3. Place in the rig: neighbouring parts and what crosses each joint (torque, position, signal). No shapes for the part being designed. In a part upgrade the neighbours are as built: each joint's interface (such as the motor's 5 mm round shaft) goes into item 6 as a constraint with its source, and the neighbours themselves are not reopened (README, "Part upgrades").
4. Use through its life: build, mount on each safe, run, adjust, remove, store, repair, and known faults. For each event give how often, over what period, and what must still be true afterwards (the failure definition); step 2 turns these into life requirements (NASA 4.1 operation timelines and duration; Pugh service life "against what criteria"; ReliaSoft). A usage target Stuart gives, such as on and off "3 times a week for 2 years", goes here in his words, labelled Objective: it guides the requirements but is not one (NASA 4.1: "objectives are not requirements"). Stuart is the only user, so this replaces a stakeholder list.
5. Resources: Stuart's time, parts on hand, X1C and filaments, Fusion, budget.
6. Constraints, each with its reason; layers 1 and 2 cited, not copied. In a part upgrade, layer 2 is the existing rig as built. For a printed part, layer 1 is one line pointing to the `printable-part-design` skill and `cad/README.md`; the brief does not restate printing rules or pick a filament, which step 4 does through that skill (Stuart, 11 Dec: "these will always be the constraints for printing parts. Why do we need to spell this out each time instead of pointing it to a single set of directions or skill"). Question any constraint with no stated reason.
7. What "done" means, in plain words; step 2 turns each into a number with a verification method.
8. Lessons from earlier builds, written as problems seen (e.g. Cracker "kind of wobbly", Stuart 9 Dec 02:10Z per project memory), never as their geometry.
9. Stuart's ideas in the request, quoted with his qualifiers: candidate concepts for step 3 unless he marks one binding.
10. Open items and assumptions, listed at the top.

How it runs:
1. Claude drafts from Stuart's request, repo and memory. No designs, sketches, part numbers, or other robots.
2. Claude asks only about Open items and about assumptions where a different answer changes the work; each question says what Claude would assume.
3. Stuart reads the brief (about one phone screen) and approves on a decision card.
4. Claude saves it to the repo.

Scale: in a new rig, the rig gets one full brief and each part's brief cites it and adds what differs. A part upgrade needs no rig brief: the part's brief cites the existing build, or a rig brief where one already records it. Every part gets all 10 items. Stuart 16:19Z: 'No cut down brief. Should be standard approach for all'.

Approval: the step-1 definition above is Claude's proposal. Stuart asked 'is this best practice?' (16:17Z), changed the brief size (16:19Z), then answered the card 'Approve step 1: when may it look at other robots?' in words: 'Agree with fixation work and waiting till step 3' (16:19Z).

Decided with Stuart: other robots and builds are NOT read in step 1; they wait for step 3, after our own concepts (Stuart 16:19Z: "Agree with fixation work and waiting till step 3"). Known source conflict: textbooks list competitive-product analysis early (Northwestern p. 56; McGill problem definition); fixation research says early examples get copied (Linsey et al. 2010).

Sources for step 1 (checked 9 Dec):
- Northwestern, Engineering Design and Communication ch. 3: project definition = mission statement, constraints, users/stakeholders, requirements; solution-independent (pp. 49-50); measurable mission (p. 51); question constraints without rationale, umbrella example (p. 52); competitive products (p. 56); keep versions (p. 64). https://nuwrite.northwestern.edu/communities/design/docs/engineering-design-and-communication-principles-and-practice/chapter_03.pdf
- NASA SE Handbook 4.1: needs ("What problem are we trying to solve?"), constraints, implementation-free ConOps, MOEs, success criteria, traceability, commitments, baseline (4.1.1.2.3-4.1.1.2.9). https://www.nasa.gov/reference/4-1-stakeholder-expectations-definition/
- Slocum, MIT 2.75 Topic 1, slides 1-15 to 1-17: resources first, then what must be accomplished and the constraints. https://ocw.mit.edu/courses/2-75-precision-machine-design-fall-2001/fde22c3c1be52641434edbadc992dc84_topic1designisaprocess.pdf
- Ulrich & Eppinger mission statement (slides 30-31): description, key business goals, primary market, assumptions and constraints, stakeholders. https://www.slideshare.net/slideshow/product-design-and-development-ch4/53239755
- Yang & Wang 2026, arXiv 2611.04077, sec. 5.3 and 6.2: agents that cannot ask guess missing facts; Claude Code with Opus 5.5 asked 7 questions vs 59 and delivered 4/50 wrong specifications; authors suggest requiring explicit resolution of needed fields. One preprint, author-built benchmark, topology optimization. https://arxiv.org/pdf/2611.04077
- Fiorineschi et al. 2020: "few studies have checked the effectiveness of requirements checklists". https://www.mdpi.com/2076-3417/10/9/3259
- Linsey et al. 2010 J Mech Des 132(4) 041003: engineering faculty fixate on an example and "only partially perceive its effects". https://www.lrdc.pitt.edu/Schunn/papers/JMD041003.pdf
- NASA SE Handbook 4.1, read again 10 Dec for item 4: the ConOps covers "scenarios for all significant operational situations, including known off-nominal situations", with "operation timelines" and mission duration; objectives are "specific target levels" and "objectives are not requirements" (4.1.1.2.3-4.1.1.2.4). https://www.nasa.gov/reference/4-1-stakeholder-expectations-definition/
- Pugh's product design specification, from course handouts of Total Design ch. 3 (the book itself not obtained): service life "How long, how short, and against what criteria? (i.e. hours, days of operation ... no. of cycles"; shelf life; quantify from the start, even as estimates; guard against over-specification. https://courses.grainger.illinois.edu/me170/fa2019/PDS.pdf ; https://www.rose-hulman.edu/class/ee/voltmer/ECE362/Lectures/PDS_Guidelines.pdf
- ReliaSoft, Reliability Requirements and Specifications: a life requirement states the usage and environment, the time in the units that age the product (such as cycles), a failure definition, and a confidence. https://help.reliasoft.com/articles/content/hotwire/issue80/relbasics80.htm
- Practitioner order: FRC 1511 problem -> strategy -> criteria and constraints before brainstorming. https://penfieldrobotics.com/robot-design-process
