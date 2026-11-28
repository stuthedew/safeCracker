# Firmware design notes

One note per firmware work package. Each records what its thread decided, the source of each decision and the checks to run on the robot. The firmware design is `../firmware-architecture.md`; a note adds detail to it and does not replace it. `../../firmware/README.md`, "Working in parallel", lists the packages and the files each owns.

| Note | Work package |
| --- | --- |
| `sensors.md` | AS5600 dial angle sensor and HX711 load cell amplifier drivers |
| `motor-driver.md` | TMC2209 driver module and step pulse generation |
| `sample-log.md` | FRAM chip driver and the sample ring |
| `protocol-schema.md` | JSON Schema of the host protocol and the GitHub checks |
| `lock-simulator.md` | Simulated wheel pack for the laptop simulator and the procedure's tests |
| `run-storage.md` | Run files in flash, the checkpoint and resuming after a restart |
| `dialing-procedure.md` | Moves and phases of the manipulation procedure, with the source of each dialing rule |
| `driver-review.md` | Review of the four chip drivers: the comparison with the established Arduino libraries, and the check against each datasheet |

The notes are written by their threads and may not exist yet.
