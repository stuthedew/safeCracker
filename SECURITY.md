# Security policy

safeCracker is a one-person hobby project. Only the latest code on `main` is supported; there are no releases.

## Reporting a vulnerability

Report a security problem privately: open the repository's **Security** tab and click **Report a vulnerability**, or go straight to <https://github.com/stuthedew/safeCracker/security/advisories/new>. Please do not open a public issue for it.

Include:

- what is affected (for example the firmware update path, the Wi-Fi link or a GitHub workflow),
- the steps that show the problem,
- what an attacker could do with it.

The maintainer works on this in spare time, so there is no fixed response time. The report stays private until a fix is on `main`; after that the advisory is published, with credit to the reporter unless they ask otherwise.

## What counts

In scope: the firmware in `firmware/`, its update signing and the robot's network interface, the tools in `firmware/tools/`, and the GitHub workflows in `.github/`.

Out of scope: weaknesses of the safe locks themselves. The robot is meant for safes the user owns or has permission to open.
