# safeCracker

A hobby robot that opens a mechanical combination lock by manipulation: it turns the dial with a stepper motor, measures the dial's reaction torque with a load cell, and reads dial position with an encoder, so it can find the wheel gates from contact-point measurements instead of trying every combination.

**Use:** personal use only, on safes the owner owns or has permission to open.

**First target:** Sparrows practice vault. **Later target:** the owner's home safe.

## Status

The firmware is being written and tested against a simulated lock; see [firmware/](firmware/README.md). The robot itself is not built yet. Hardware choices and bench tests are tracked in the design documents linked in [docs/](docs/README.md).

## License

GNU General Public License v3.0 ([LICENSE](LICENSE)). Copied libraries keep their own licenses: `firmware/libraries/Improv/` is Apache 2.0, which the GPLv3 allows.
