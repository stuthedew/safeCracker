# Repository security settings

The repository became public on 28 Nov 2026. This note records the protections it uses, why each fits a one-person project where Claude threads open and merge their own pull requests, and the settings Stuart sets in GitHub himself (threads cannot write repository settings).

## Constraints

- Stuart is the only person. Claude threads push branches and merge their own pull requests as `stuthedew` (for example, PR #26 shows `merged_by: stuthedew`).
- So a rule that needs a second person's approval would block every merge, and any bypass given to Stuart would also let the threads skip the rules.
- The firmware checks (`.github/workflows/firmware.yml`) build and test only when a pull request changes firmware.

## Decisions

| Protection | Choice | Source and why it fits |
| --- | --- | --- |
| Ruleset on `main`: restrict deletions, block force pushes | On | OpenSSF Scorecard Branch-Protection Tier 1 is "Prevent force push" and "Prevent branch deletion" ([Scorecard checks](https://github.com/ossf/scorecard/blob/main/docs/checks.md)) |
| Require a pull request before merging | On, 0 approvals | Rulesets: "The pull request doesn't necessarily have to be approved, but it must be opened" ([available rules](https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-rulesets/available-rules-for-rulesets)). Approvals stay at 0 because nobody else can approve |
| Require status checks | The three jobs of `firmware.yml` and the two of `dashboard.yml` | "All required status checks must pass before collaborators can merge" (same page). Scorecard Tier 3 asks for at least one status check. Auto-merge waits only for required checks ([auto-merge](https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/configuring-pull-request-merges/managing-auto-merge-for-pull-requests-in-your-repository)): before the dashboard checks were required, PR #96 merged before its dashboard tests had finished |
| Checks on doc-only pull requests | Jobs skipped by `if:`, not by a `paths:` filter | GitHub: a workflow skipped by path filtering leaves checks "Pending" and blocks merging, while a job skipped by a conditional "reports Success" ([troubleshooting required checks](https://docs.github.com/en/pull-requests/how-tos/merge-and-close-pull-requests/troubleshooting-required-status-checks)) |
| Require "Find firmware changes" and "Find dashboard changes" too | On | Same page: a job that depends on a failed job "is skipped and may not block merging". Requiring the gate job stops a failed gate from letting a firmware change merge untested |
| Require branches to be up to date | Off | Several threads merge in parallel; each merge would make every other open pull request stale. Scorecard puts this setting in Tier 2, which also needs one reviewer, so it would not raise the score here |
| Bypass list | Empty | Threads act as `stuthedew`, so a bypass for Stuart is a bypass for them. In an emergency Stuart can set the ruleset to Disabled |
| Linear history, signed commits | Off | Both are optional rules; neither is in a Scorecard tier, and linear history would forbid the merge commits this repository uses |
| Allow auto-merge | On | A pull request then merges "when all merge requirements are met" ([auto-merge](https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/configuring-pull-request-merges/managing-auto-merge-for-pull-requests-in-your-repository)), so a thread does not have to wait for the checks to finish |
| Private vulnerability reporting | On | "Owners and administrators of public repositories can allow security researchers to report vulnerabilities securely" ([private vulnerability reporting](https://docs.github.com/en/code-security/how-tos/report-and-fix-vulnerabilities/configure-vulnerability-reporting/configuring-private-vulnerability-reporting-for-a-repository)) |
| `SECURITY.md` | Added | GitHub calls a `SECURITY.md` "good practice" ([quickstart](https://docs.github.com/en/code-security/getting-started/quickstart-for-securing-your-repository)); Scorecard's Security-Policy check wants contact details and disclosure text |
| Secret scanning and push protection | On | In GitHub's quickstart; "Secret Protection features are available for all public repositories" (same page) |
| Dependabot alerts and security updates | On | In GitHub's quickstart (same page) |
| Dependabot version updates for actions (`.github/dependabot.yml`) | Weekly | The workflow pins actions to commit SHAs; "Dependabot will now update the semver version in comments when updating Actions workflows with a commit SHA version" ([changelog](https://github.blog/changelog/2022-10-31-dependabot-now-updates-comments-in-github-actions-workflows-referencing-action-versions/)). Weekly is the interval in GitHub's example ([keeping actions up to date](https://docs.github.com/en/code-security/dependabot/working-with-dependabot/keeping-your-actions-up-to-date-with-dependabot)). Scorecard's Dependency-Update-Tool check looks for this file |
| CodeQL code scanning, default setup | On | In GitHub's quickstart. Default setup analyzes C/C++ "without requiring a build" ([CodeQL for compiled languages](https://docs.github.com/en/code-security/how-tos/find-and-fix-code-vulnerabilities/manage-your-configuration/codeql-for-compiled-languages)). Scorecard's SAST check looks for CodeQL |
| Workflow token: read-only; Actions may not create or approve pull requests | On | Scorecard Token-Permissions wants read-only permissions by default ([Scorecard checks](https://github.com/ossf/scorecard/blob/main/docs/checks.md)) |
| Require actions pinned to a full commit SHA | On | "All actions must be pinned to a full-length commit SHA to be used" ([Actions settings](https://docs.github.com/en/enterprise-cloud@latest/repositories/managing-your-repositorys-settings-and-features/enabling-features-for-your-repository/managing-github-actions-settings-for-a-repository)). The workflow already pins every action |
| Fork pull requests: approval before workflows run | All external contributors | The strictest of the three options; the default covers first-time contributors only (same page) |

## Scores to expect

- Scorecard Branch-Protection stops at Tier 1 (3 of 10), because Tier 2 needs one reviewer.
- Scorecard Code-Review stays low. The Scorecard page says reviews for all changes are "infeasible for some projects, such as those with only one active participant."

## Settings Stuart sets

GitHub menu names as of 28 Nov 2026. Steps 1 to 4 can be done now. Step 5 waits until PR #25 (the firmware checks with the `if:` gate) has merged, because a required check that never reports blocks every pull request.

1. **Settings > Advanced Security.** Enable Private vulnerability reporting, Dependency graph, Dependabot alerts, Secret Protection, and Push protection. Under Code scanning > CodeQL analysis, click Set up > Default > Enable CodeQL.
2. **Settings > Actions > General.**
   - Actions permissions: tick "Require actions to be pinned to a full-length commit SHA".
   - Approval for running fork pull request workflows: choose "Require approval for all external contributors".
   - Workflow permissions: choose "Read repository contents and packages permissions"; untick "Allow GitHub Actions to create and approve pull requests". Save.
3. **Settings > General > Pull Requests.** Tick "Allow auto-merge".
4. **Settings > Rules > Rulesets > New ruleset > New branch ruleset.**
   - Name `main`; Enforcement status Active; leave the bypass list empty.
   - Target branches: Add target > Include default branch.
   - Tick Restrict deletions, Block force pushes, and Require a pull request before merging (Required approvals 0).
   - Create.
5. **After PR #25 merges:** open the `main` ruleset, tick Require status checks to pass, leave "Require branches to be up to date before merging" unticked, and add `Find firmware changes`, `Host checks (check.sh)` and `Robot build (build.sh)`, each with source GitHub Actions. Save.
6. **Dashboard checks** (done 28 Nov 2026): in the `main` ruleset, under Require status checks to pass, add `Find dashboard changes` and `Dashboard tests (pytest)`, each with source GitHub Actions. Save. The tests job runs when a pull request changes `dashboard/`, `firmware/` or `.github/workflows/dashboard.yml`, and is skipped (reported as passed) otherwise.
