---
name: rule-change
description: Use when Stuart asks to add, change or remove a project rule, when editing CLAUDE.md, a skill, or any instructions or brief written for AI agents in this project, or when departing from one of the project rules.
---

# Changing project rules

Stuart is not a prompt-writing expert, so writing and reviewing instruction text is Claude's job. He confirms intent, never wording. This process does not change who decides design, safety or other substantive questions.

## Where the rules live

| Layer | Location | Loads |
|---|---|---|
| Core rules | Claude project instructions; version-controlled copy in `docs/project-instructions.md` | Every thread |
| Procedures | `.claude/skills/<name>/SKILL.md` | When the task matches; the project instructions tell threads which file to read |
| Repository facts | `CLAUDE.md` | When a session reads files in the repository |

Put a rule in the narrowest layer that covers every case where it applies.

## Steps

1. **Settle intent.** Agree with Stuart in plain language what should happen, when, and why. Ask only when readings of his request would lead to different behavior.
2. **Read current guidance** before writing: https://platform.claude.com/docs/en/build-with-claude/prompt-engineering/claude-prompting-best-practices and https://code.claude.com/docs/en/best-practices, plus any guidance specific to the behavior being targeted.
3. **Write.** Use the fewest clear words and give the reason with the rule. Merge with or replace existing lines rather than appending, because instruction-following degrades as rule count grows. Use plain wording, not capitals or "MUST"; a rule that cannot bend needs a hook, not emphasis.
4. **Test** against a few realistic cases, including at least one where the rule should not apply. When testing shows the intent is ambiguous, ask Stuart about the intent, not the wording.
5. **Ship.** Change the files through a pull request. For a core-rule change, edit `docs/project-instructions.md` and give the coordinator the full new text to paste into the project instructions, so the two stay identical. Running threads do not see instruction changes; send them the changed text.
6. **Report to Stuart:** (a) one or two sentences on where the instruction lives, how it takes effect, and which guidance shaped its wording; (b) a behavior preview: "In X it does Y; in Z it doesn't apply." Show the instruction text only if he asks.

## Overrides

Log every override or modification of a project rule in project memory: date, rule, what was chosen, why. When an override repeats, propose a rule change to Stuart; change rules only with his agreement on the intent.
