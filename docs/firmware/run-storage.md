# Run storage: checkpoints, run files and resume

This note belongs to the Run storage work package (`firmware/README.md`, "Working in parallel"). It records the checkpoint record, the run file and the save sequence, the decisions behind it with their sources, what the state machine must call, and the checks to run on the first board. The design is `../firmware-architecture.md`, "Checkpoints and resume", "No flash access while the motor turns" and "Data logging"; this note adds detail to it.

**None of this code has run on a board.** It is tested on the host against stores that can lose power after any byte.

Status, step by step:

| Step | What | State |
| --- | --- | --- |
| 1 | Checkpoint record, two copies, CRC-32 in the Core | Merged (PR #56) |
| 2 | Run file in flash and the save sequence (ring, file, checkpoint, ring mark) | Merged (PR #63) |
| 3 | Resume decision with a named reason for every failure | Merged (PR #67). Dial moved during the cut: Set zero, then resume (Stuart, 28 Nov) |
| 4 | Save rule at 75% of the ring; update refused while records are unsaved | Merged (PR #69) |
| 2b | Compressed samples in the run file | Merged (PR #73) |
| 6 | Resume and End run in the state machine (`run_resume`, the Production-mode Reset, the save after a restart) | Built on 29 Nov by the Integration thread; design, "Resume as built" |
| 7 | The laptop's copy in the state machine (`run_read`, `run_copied`, the retry after a `flash_full` hold) | Built on 29 Nov by the Integration thread; design, "Copying a run as built" |
| 5 | Full flash: at Start, delete only runs the laptop has copied until a whole run fits, else refuse Start (Stuart, 28 Nov: "Delete copied runs"). The dashboard copies every uncopied run before it sends Start. If a run outgrows the room, the robot deletes copied runs at the next save, and holds only when none is left. "Copied" means the laptop has confirmed the whole run with a matching check value | This pull request |

## Summary

- After each position, while the motor is stopped, the robot saves a checkpoint: how far the run has got, the run settings, the dial position offset, the dial angle and the last sample saved to flash.
- Two copies are kept and written in turn. Each carries a generation count and ends with a CRC-32. A power cut can damage only the copy being written; the other one still holds the previous checkpoint.
- At start-up the robot reads both copies and takes the newest one that passes its check.
- The procedure's own progress (phase, positions done, contact points, the deferred list) is a block that the dialing thread defines. Storage keeps it unchanged.
- Each run has one file in flash. Each save appends the sample ring's unsaved records to it, commits the file, saves the checkpoint, and only then marks the records saved in the ring. A power cut at any point loses no record and stores none twice.
- Phase 1 (now, store everything): the file keeps every sample that the robot stores, compressed without loss the way FLAC compresses audio. On simulated signals that is about 2.4 bytes a sample, against 31 uncompressed.

## Files

- `firmware/libraries/SafecrackerCore/src/safecracker/checkpoint.h` and `.cpp`: the record (`Checkpoint`), its encoding, the store interface `CheckpointStore` and the two-copy logic (`Checkpoints`).
- `firmware/libraries/SafecrackerCore/src/safecracker/crc32.h` and `.cpp`: the one CRC-32 of the firmware. The sample ring moves to it in a pull request of the Sample log package.
- `firmware/libraries/SafecrackerCore/src/safecracker/run_store.h` and `.cpp`: the file system interface `FileSystem`, the checkpoint copies as two files (`FileCheckpointStore`), the run file and the save sequence (`RunStore`).
- `firmware/safecracker/target_run_store.h` and `.cpp`: `FileSystem` over LittleFS on the `ffat` partition, and `RunStorage`, which builds the run store and the checkpoint copies in PSRAM. The sketch mounts the file system at start-up.
- `firmware/libraries/SafecrackerCore/src/safecracker/storage.h` and `.cpp`: the Storage task's logic. The state machine asks it for a job (so far: the list of runs) and picks the result up later.
- `firmware/host/sim/mem_fs.h`: the file system in memory that the tests and the simulator use.
- `firmware/host/tests/run_store_test.cpp`: the tests.

## The checkpoint record

All numbers are little-endian. One copy is 2,274 bytes. Format version 1 changed three times before any board stored it: step 3 added the encoder reading (bytes 44 to 47), the procedure block grew from 1,024 to 1,536 bytes, and the "ring lost" flag was added (byte 34).

| Bytes | Content |
| --- | --- |
| 0 to 15 | Header: `SCCP`, format version (2), zero (2), length of the copy (4), generation count (4) |
| 16 to 57 | Run status (1: in progress, 2: ended), run id, ring id, last ring record saved, a flag and the sequence number of the last sample saved, the "ring lost" flag (1: the sample ring was formatted since a save of this run, and no resume has reported it yet), a flag and the dial position offset, the dial angle at the save (0.001°), the encoder's own reading and its counts per turn (2 + 2), the robot's time at the save (µs), the count of run settings (2) |
| 58 to 729 | Run settings: 32 entries of name (16), value (4) and set flag (1) |
| 730 to 2269 | Procedure block: its version (2), its length (2), 1,536 bytes |
| 2270 to 2273 | CRC-32 of bytes 0 to 2269 |

### Procedure block

The thread "Write remaining dialing phases" defines and fills it: version 1 (`kProcedureBlockVersion`), 626 bytes for any dial (`kProcedureBlockBytes`, `procedure.h`; a `static_assert` there holds it within `kProcedureBlockMax`). It holds the widths of each position read, 40 Mapping and 11 Narrowing at 4 bytes each, so a resume goes on from the next position. It also holds the deferred positions as a 64-bit mask, the hold being asked for, the last wheel count (49 bytes) and the trial list (273 bytes). The byte layout is in `dialing-procedure.md`, "What a checkpoint must hold". The earlier estimates in this note (545, 818 and 1,040 bytes) are superseded.

The block was raised from 1,024 to 1,536 bytes (PR #89) when the estimate passed 1,024. At 626 bytes it now has 910 bytes to spare. A copy is 2,274 bytes, one 4 KB flash block, so the flash margin below is unchanged. Keeping 1,536 costs about 1 KB of RAM; it was kept for room as the procedure grows.

A block can pass check 10 and still fail: `restore()` returns false when one of its dial numbers is not on the dial of the restored settings. Integration treats that as `procedure_rejected` too.

## The run file

One file per run, `/run_XXXXXXXX.scr` with the run id in hexadecimal. All numbers are little-endian. The file is a sequence of chunks:

| Bytes of a chunk | Content |
| --- | --- |
| 0 to 3 | `SCHK` |
| 4 | Type: 1 Format, 2 Info, 3 Records, 4 Gap, 5 Samples, 6 Fault window |
| 5 | Flags: bit 0 set when the file holds a sample |
| 6 to 7 | Payload length, at most 2,048 |
| 8 to 11 | Ring id the records came from |
| 12 to 15 | Last ring record number the file holds, this chunk included |
| 16 to 19 | Sequence number of the last sample the file holds |
| 20 to 21 | Run file version (1) |
| 22 to 23 | Zero |
| 24 to 24 + length | Payload |
| then 4 | CRC-32 of bytes 4 to the end of the payload |

The first chunks of every file are Format and Info:

- **Format** is text that names each field of the chunk header and of each record, with its type, in the order stored. A reader that knows only this text can read the file.
- **Info** is the run header as `key=value` lines: firmware and protocol versions, the run settings, the host's clock at Start. The Integration thread fills it.

A Records chunk holds whole ring records, each with its ring record number. Protocol lines always go here; a sample goes here only when it cannot be compressed (below):

| Record | Bytes |
| --- | --- |
| Sample | Tag 1 (1), record number (4), sequence number (4), time in µs (8), motor steps (4), dial angle in 0.001° (4), raw load cell reading (4), flags (2): 31 bytes |
| Protocol line | Tag 2 (1), record number (4), slots it took in the ring (1), source (1: 0 for a line the robot sent, else the host link it came on plus 1), time in µs (8), length (2), the text: 17 bytes plus the text |

A Samples chunk (type 5) holds up to 256 consecutive samples, one per ring record number. A protocol line, a gap or a break in the numbers ends the block. It begins with the first record number (4 bytes), the count (2) and the encoder's counts per turn (2; 0 when the angle is kept in 0.001°). Then the six fields follow one after another as bit streams, most significant bit first. Each field is coded as FLAC codes one audio channel ([RFC 9639](https://www.rfc-editor.org/rfc/rfc9639.txt)):

- a fixed predictor of order 0 to 4, in 3 bits. The predictors are those of Table 20, for example order 2 predicts "2 * a(n-1) - a(n-2)";
- as many warm-up values as the order, "stored unencoded" at the field's width (section 9.2.5);
- the residual, as FLAC's "Partitioned Rice code with 5-bit parameters" with one partition, the escape code `0b11111` for unencoded residuals, and zigzag folding (section 9.2.7).

The encoder tries every order and every parameter and keeps the fewest bits, field by field and block by block. A block that cannot be coded, for example a residual outside FLAC's 32-bit limit (section 9.2.7.3), is split. A single sample that still cannot be coded is stored uncoded in a Records chunk.

The angle is coded in encoder counts when the run store knows the encoder's counts per turn (`setAngleCountsPerRev()`) and every angle in the block is one the Sampler makes from counts. One count is 88 thousandths of a degree, so this takes about 0.35 bytes a sample instead of 1.1.

**Phase 1 size (store everything):** about 2.4 bytes a sample, by field:

| Field | Bytes a sample |
| --- | --- |
| Time | 0.77 |
| Sequence number | 0.12 |
| Motor steps | 0.32 |
| Angle | 0.35 |
| Load cell | 1.17 |
| Flags | 0.09 |

The signals are those of the dashboard's `lossless_storage_sim.py`: 80 samples a second, the dial at 1 number/s, a 4,096-count encoder, 59 counts rms of load cell noise and 3 µs of timing jitter. That is about 11.5 kB of samples a position (4,800 samples, the design's figure of 8.4 kB ÷ 1.75 bytes), 13.5 kB with the design's 2 kB of events. A 150-position run takes about 2.0 MB, so the 9.8 MB partition holds about 4.8 such runs (my arithmetic). The design estimated 1.75 bytes a sample for time, angle and load alone (firmware architecture, "Storage phases"). This codec spends 2.29 on those three fields, because it has only FLAC's fixed predictors: the simulation also had a straight-line predictor and started a block at each reversal. The other 0.5 bytes go to the three fields the simulation left out. The real figure comes from the first bench logs. Without compression a position took about 149 kB and no whole run fitted the partition.

A Fault window chunk (type 6) holds samples of the fault window (firmware architecture, "The fault window as built"): samples that were not stored, from the 60 s before a fault or a restart. It is coded as a Samples chunk with the first record number 0, because these samples have no ring record. Their own sequence numbers and flag 32 are in the fields. They may overlap samples a reader already has from the laptop, and after a power cut during the save the same samples can come twice; a reader keeps one of each sequence number.

The laptop reads run files with `dashboard/safecracker_dashboard/runfile.py`, which a dashboard test checks against the firmware tests' own reader (`parseRun` in `firmware/host/tests/run_file.h`) on a file the firmware writes (`LaptopDecoder` in `firmware/host/tests/laptop_decoder_test.cpp`).

A Gap chunk names records the file lacks: the first and last record number and why (1: the ring could not read them twice in a row, 2: the ring no longer held them). It does not happen in a run that stays within the 75% rule (step 4).


### The save

`RunStore::commit()`, at standstill:

1. Copy the ring's unsaved records into the stage buffer (`stage()`, which may also run while the motor turns, because the FRAM chip is not on the flash bus).
2. Open the file, append the staged chunks, close it. littlefs commits a file only at sync or close, so a cut before the close leaves the file as it was.
3. Save the checkpoint, which now names the file's last record and last sample.
4. Move the ring's saved mark to that record.

A cut after step 2 and before step 4 leaves records in the ring that the file already holds. At the next start, `reopenRun()` reads the newest whole chunk at the end of the file and copies from the record after it, so none is stored twice. It does not trust the ring's saved mark for this, because the mark is the last thing to move.

If a save fails, the mark stays where it was. The ring then refuses new records rather than overwrite ones the file lacks (`SampleRing` returns `Full`), and the next save copies them all.

## The save rule

`saveDue(log)` is true once the ring's unsaved slots reach 75% of its slots: about 47 s of samples on the 256 KB chip in phase 1, beside the fault window (firmware architecture, "Ring length"). The state machine checks it on every pass.

- **The motor stands between two moves, in Execute or in Held:** the machine saves, and the next move waits for the save. The state does not change. The design text has a Hold here ("holds at the end of the current reading, saves, and carries on"); the save is taken in place because an Unhold makes the procedure locate the contact point again or redo a trial combination, which a save does not need (firmware architecture, "Saving a run as built").
- **The motor turns:** flash cannot be written. The Storage task runs `stageAhead()`: it copies the ring's unsaved records into the stage buffer and tells the ring they are saved, so the ring takes new records in their place. The save after the move writes the buffer. A power cut before that save loses what the buffer held, and the next save writes a Gap chunk for it. When the stage buffer is full too, the ring fills and refuses records, which is the fault `sample_log`.

This is item 5 of the design's "Data logging". The threshold works as a write-ahead log's size trigger does: "SQLite does a checkpoint automatically when the WAL file reaches a threshold size of 1000 pages" ([SQLite, write-ahead logging](https://www.sqlite.org/wal.html)). The commit at the end of each position remains the normal save. The 75% rule acts only where more than about 47 s pass between two saves.

`logSaved(log)` is true when the ring holds no unsaved record. A firmware update is accepted only then, and otherwise is refused with `log_unsaved`. The reason is data loss: a new firmware may use another ring layout, and the ring refuses a layout it does not know (`sample-log.md`, Decisions), so the records would never reach flash. The state machine saves the ring at power-up in Stopped (design, States table), so the refusal lasts only until that save has run.

With the robot setting `run_store` at 0 no run is stored, and `machine.cpp` releases ring records without saving them once half the ring is unsaved. It does the same before the first Start and after a run whose last save succeeded.

## Full flash

Stuart decided this on 28 Nov: "Delete copied runs". The robot deletes only runs the laptop has copied, oldest first. It never deletes the run being written or the run the checkpoint names.

**Copied.** The run's file is renamed from `run_XXXXXXXX.scr` to `run_XXXXXXXX.cpy` once the laptop has confirmed the whole file:
1. The laptop reads the file and sends its size and CRC-32.
2. `markCopied()` computes both from the file in flash and renames it only when they match. A mismatch is refused with `copy_mismatch`.
3. The rename is a single step that a power cut cannot split: "All POSIX operations, such as remove and rename, are atomic, even in event of power-loss" ([littlefs README](https://github.com/littlefs-project/littlefs/blob/master/README.md)). The tests cut the power at each step and find each run under one name.

The rule is the one rsync's `--remove-source-files` uses: it deletes a source file only once it has been "successfully duplicated on the receiving side" ([rsync manual](https://download.samba.org/pub/rsync/rsync.1.html)). An open run is refused until `closeRun()`, because the robot may still write to it.

**At Start.** `makeRoom(need, keep)` deletes copied runs, oldest first, until `need` bytes plus a margin are free. PX4 cleans its logs in the same way when a log starts: "The oldest logs are deleted until the free space meets this threshold", and the threshold "reserves headroom so that a full new file always fits after cleanup" ([PX4, logging](https://docs.px4.io/main/en/dev_log/logging.html)). If no copied run is left and the room is still short, Start is refused with `flash_full`. Phase 1: a 150-position run is about 2.0 MB (above), so that is the room to ask for at Start until the bench logs give a figure.

**During a run.** Each save checks the free space first. If it is short, the save deletes copied runs. If none is left, it returns `Status::Full` without writing, the ring keeps the records, and the state machine holds with `why` = `flash_full`. After the laptop has copied a run, the next save goes on. This only happens when the run outgrows the room asked for at Start.

**Margin.** 24 KB (six 4 KB blocks) is kept free beyond the bytes a save writes. These are the blocks littlefs itself takes during one save, each found in its source:

| Blocks | What takes them | Source |
| --- | --- | --- |
| 1 | Appending to a file copies its incomplete last block to a new one: "just copy out the last block if it is incomplete" | `lfs_ctz_extend` in [lfs.c](https://github.com/littlefs-project/littlefs/blob/master/lfs.c) |
| 1 | The checkpoint copy rewritten whole. At 2,274 bytes it fits one block but is too large to live inside the metadata: inline files must be "<= cache_size, <= attr_max, and <= block_size/8", and block_size/8 is 512 bytes | `inline_max` in [lfs.h](https://github.com/littlefs-project/littlefs/blob/master/lfs.h) |
| 2 × 2 | Each of the save's two commits (run file, checkpoint) may move its metadata to a new pair of blocks. A pair is split once it passes half full (DESIGN.md: "we split the metadata pair once we exceed 50% capacity"), and moved after `block_cycles` erases ("evicts metadata logs and moves the metadata to another block", lfs.h) | `lfs_dir_alloc`: "allocate pair of dir blocks" |

The block size is 4,096 bytes: esp_littlefs's "ESP32 can only operate at 4kb" ([esp_littlefs.c](https://github.com/joltwallet/esp_littlefs/blob/master/src/esp_littlefs.c)). The free space the robot reads errs on the safe side. esp_littlefs counts used bytes as `block_size * lfs_fs_size()`, and littlefs warns that this count "is best effort. If files share COW structures, the returned size may be larger than the filesystem actually is" (lfs.h).

The loggers' larger margins do a different job. ArduPilot's `LOG_FILE_MB_FREE` is "Old logs on the SD card will be deleted to maintain this amount of free space. Set this such that the free space is larger than your largest typical flight log" ([AP_Logger.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Logger/AP_Logger.cpp)). PX4's `SDLOG_MAX_SIZE` "also reserves headroom so that a full new file always fits after cleanup" ([PX4 logging](https://docs.px4.io/main/en/dev_log/logging)). Here that job is done by the room for a whole run asked for at Start (about 2.0 MB in phase 1, "Full flash" above). PX4 also keeps "at least `(100 - SDLOG_ROTATE)%` of the disk" free (`SDLOG_ROTATE` default 90, so 10%); the page states no reason for the 10%.

On-target check 7 confirms the 24 KB on the board.

**Run ids.** The robot has no clock, so runs are numbered: one above the highest run in flash and above the checkpoint's run. PX4 numbers its log sessions the same way when it has no time ("session directories (`sess001`) when it doesn't", [PX4, logging](https://docs.px4.io/main/en/dev_log/logging.html)). The laptop names a run by the host clock time in its Info chunk.

## Resume

`planResume()` runs these checks in order after a restart, in Resetting with the driver disabled, and stops at the first failure. Its name goes to the host.

| Order | Check | Name on failure |
| --- | --- | --- |
| 1 | A valid checkpoint is stored | `no_checkpoint`, `checkpoint_damaged`, `checkpoint_version` |
| 2 | It says the run is in progress | `run_ended` |
| 3 | It holds a dial position, or one was set since the restart. Start needs one, so a run has one until a stall or a hard stop clears it (design, "Dial position after a stall or a hard stop") | `dial_position_lost` |
| 4 | The self-test passes (U16) | `self_test` |
| 5 | The encoder is the same kind (counts per turn) | `encoder_changed` |
| 6 | The dial stands within `resume_tol_mdeg` of where it stood at the save (U16) | `dial_moved` |
| 7 | The motor is still | `motor_running` |
| 8 | The run's file opens and ends in a whole chunk | `run_file_missing`, `run_file_damaged`, `run_file_unreadable` |
| 9 | The file holds every record the checkpoint says it does | `run_file_short` |
| 10 | The procedure accepts its block | `procedure_rejected` |
| 11 | The run settings go back | `settings_invalid` |

On success the file is open again, the run settings are back, and the plan gives:
- the dial position offset for this start-up;
- how far the dial moved while the robot was off;
- whether the sample ring was formatted since the save. The save at a restart puts the new ring's id into the checkpoint, so that save also sets the checkpoint's "ring lost" flag, and a second restart before the resume still reports the loss. The run's first save after the resume clears the flag. ext4 keeps what it found in its stored record in the same way: its superblock state holds "Errors detected" ([ext4 super block](https://docs.kernel.org/filesystems/ext4/super.html)), and "a file system error will cause e2fsck(8) to check the file system on the next boot" ([tune2fs(8)](https://man7.org/linux/man-pages/man8/tune2fs.8.html), option -e);
- the run's `auto_resume` setting.

The procedure then continues at the first unfinished position (design, "Checkpoints and resume").

**The dial angle across a restart.** The Sampler's angle counts from 0 at every start-up (`Sampler::unwrap`), so the angle alone cannot show where the dial stood. The encoder's own reading within one turn can, so the checkpoint keeps both. The difference between the two readings, taken the short way round, is how far the dial moved. The dial position offset then moves by the whole turns between the two start-ups' angles, which keeps the dial number of every position unchanged.

**If the dial moved.** The analogs set the position reference again before they resume:
- Duet's power-failure resume: "it is still best to home any axes that you can", with a dialog the operator confirms before the job continues ([Duet forum, resurrect-prologue.g](https://forum.duet3d.com/post/283591)).
- A CNC mill's guide: "Find Home", then "Return to Home 0", re-enter Z=0 by hand, and restart the file ([Tworks wiki](https://tworks-wiki.gitbook.io/cnc-3-axis-turn-mill/tips-and-tricks/recovering-loss-of-power)).
- Marlin homes X and Y before it resumes ([Marlin, Power-loss Recovery](https://marlinfw.org/docs/features/power_loss_recovery.html); read in summary, not word for word).

For the robot that means Set zero. When the zero has been set since the restart, checks 5 and 6 are skipped and the new zero is used. Every other check still applies. Decided by Stuart, 28 Nov: "Set zero, then resume". The other option was to refuse and offer only End run. Its cost was losing the run's finished positions; this option's cost is that a wrongly entered number offsets later readings from earlier ones in the same run.

**Order.** The checks that change nothing come first, and the run settings are restored last. A refused resume therefore leaves the settings as they were, and a later Start does not run with the old run's settings.

## Decisions

| Decision | Reason and source |
| --- | --- |
| Two copies written in turn, a generation count, a check value on each | Three sources do the same job this way and agree. ESP-IDF keeps the ESP32's own boot record so: "The OTA data partition is two flash sectors (0x2000 bytes) in size, to prevent problems if there is a power failure while it is being written. Sectors are independently erased and written with matching data, and if they disagree a counter field is used to determine which sector was written more recently" ([ESP-IDF, Over The Air Updates](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)). littlefs keeps its metadata in pairs of blocks for the same reason ([DESIGN.md](https://github.com/littlefs-project/littlefs/blob/master/DESIGN.md), "Metadata pairs"), and the sample ring keeps its saved mark that way (`sample-log.md`, Decisions). Marlin's power-loss recovery, the 3D printer firmware's version of this feature, keeps one copy with a sequence byte at each end, `valid_head` and `valid_foot`, and trusts it only when they match ([powerloss.h](https://github.com/MarlinFirmware/Marlin/blob/bugfix-2.1.x/Marlin/src/feature/powerloss.h)): that finds a torn write, but a cut then loses the previous checkpoint as well |
| Two copies even though littlefs commits a file atomically | littlefs: "All POSIX operations, such as remove and rename, are atomic, even in event of power-loss. Additionally, file updates are not actually committed to the filesystem until sync or close is called on the file" ([README](https://github.com/littlefs-project/littlefs/blob/master/README.md)). One file would therefore survive a cut on its own. The second copy also covers a copy that becomes unreadable later, and lets the host tests check the worst case: a copy torn byte by byte, as on raw flash. The cost is 2,273 bytes of flash and one more file read at start-up |
| CRC-32/ISO-HDLC, the ring's CRC | The same CRC as the sample ring and littlefs (`sample-log.md`, Decisions, with Koopman's figures). A copy is 14,024 bits, past the 268 bits up to which this polynomial has Hamming distance 6, so the guarantee is the general one: every burst of up to 32 wrong bits, and all but about one in 4 × 10^9 other errors (Koopman, [CRC notes](https://users.ece.cmu.edu/~koopman/crc/notes.html)). The test `AnyChangedBitIsCaught` flips one bit in every byte |
| Generation counts compared with serial number arithmetic | A wrap at 2^32 then does no harm. The same rule as the ring's saved mark ([RFC 1982](https://www.rfc-editor.org/rfc/rfc1982)) |
| A copy of another format version is reported, not read | `CheckpointFound::OtherVersion` with the version seen. The sample ring refuses another layout in the same way, as SQLite and LevelDB do (`sample-log.md`, Decisions). The run cannot resume from it; the run file in flash still holds the run's data |
| A copy that passes its CRC but holds an impossible value counts as damaged | A run status other than 1 or 2, a flag other than 0 or 1, a setting name without its end, a procedure length above 1,536. It does not happen without a firmware fault, and it is stored data, so it is checked and never asserted (design, "Assertions") |
| Run settings stored by name | A firmware update between the cut and the resume may add or reorder settings. The design allows an update in Stopped, and a run that stopped is resumed from Stopped. A name this firmware does not know, a robot setting, or a value out of range refuses the restore and changes nothing |
| Run status "ended" instead of deleting the copies | Deleting two files is two operations, and a cut between them leaves one. Saving a record that says the run ended is one save, with the same protection as every other |
| Save order: file, commit, checkpoint, ring mark | The write-ahead log order. SQLite moves frames into the database and only then resets the log ([SQLite, write-ahead logging](https://www.sqlite.org/wal.html)); the design's "write to the safe place first, then copy to the main store, then mark it done" (firmware architecture, "Data logging"). The sample ring writes its own stored mark before the mark in RAM for the same reason (`sample-log.md`, Decisions). The tests `AFailedSaveKeepsTheRecordsInTheRing` and the power-cut tests catch the other order |
| The file's last chunk, not the ring's mark, says where copying resumes | The mark moves last, so after a cut it can lag the file. littlefs commits whole appends, so the file ends at a whole chunk; the backward search for the newest whole chunk also skips a torn tail on a file system that does not. A changed ring id (the ring was formatted) starts a new segment at the ring's oldest unsaved record; the chunks' ring ids keep the two numberings apart |
| A self-describing file | PX4 ULog: "the format is self-describing", with definitions written at the start of the file; ArduPilot writes FMT messages for the same purpose (`sample-log.md`, Decisions; [ULog file format](https://docs.px4.io/main/en/dev_log/ulog_file_format.html); [LogStructure.h](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Logger/LogStructure.h)). The laptop, and any later tool, reads the file from its Format chunk instead of from this firmware's source |
| A CRC-32 per chunk | The ring's CRC, once per chunk instead of once per record. SQLite WAL frames and littlefs commits each carry a checksum "to guard against incomplete writes" (`sample-log.md`, Decisions). PX4 ULog has none |
| Open, append and close at each save | One file is open at a time, and the close commits it (littlefs README, quoted above). A file left open across positions would hold uncommitted bytes in RAM that a cut loses, and would keep a file handle during motion |
| Records copied whole, with their ring numbers | Phase 1, store everything (Stuart, 28 Nov). The numbers let the laptop find any lost or doubled record, and let the tests check that none is |
| Refused while the motor turns, flash mutex held for each store access | The flash rule (design, "No flash access while the motor turns"). Enabled at standstill is allowed: Holding saves a checkpoint with the driver enabled (design, "States") |

## What the state machine must call

These go to the Integration thread, and to the dialing thread for the procedure block.

Connected so far (29 Nov, Integration thread): every item, 1 to 9. The calls go through the Storage task's logic, `safecracker/storage.h`: the state machine asks it for a job and never calls the run store itself. The jobs are `ListRuns`, `Format`, `OpenRun` (items 7 and 2 and the first commit), `Save` (items 5 and 6), `Stage` (item 4, as `stageAhead()`), `Resume` (item 3), `EndRun` (item 6 for a run that did not complete) `Tail` (after a restart with a run in progress: what the ring still held goes into the run's file), `ReadRun` (`RunStore::readRun()`, a part of a run's file for `run_read`) and `MarkCopied` (item 9). After a `run_copied` that succeeds in a `flash_full` hold, the save is tried again and the robot unholds by itself (item 8). How each call is made is in the firmware architecture, "Storage task as built", "Saving a run as built", "Resume as built" and "Copying a run as built".

Item 3 as built differs from the text below in two ways. `Job::Resume` runs `planResume()` in the Storage task on a `Settings` object of its own, so a refusal changes nothing; the state machine then puts the run settings and the procedure back in its own task, because they belong to it. And the self-test is not one of the plan's checks any more in practice: Resetting runs it before it asks for the job, and a failed self-test is a fault, so the plan's `self_test` name is never sent.

1. At start-up, after the settings are loaded and before the driver can be enabled: `Checkpoints::load()`. Report `checkpointFoundName(report.found)` and `report.otherDamaged` in the boot record.
2. In Starting, before the driver is enabled: `RunStore::openRun(runId, info, infoLen)` with the run header as `key=value` lines. Once at start-up, `RunStore::setAngleCountsPerRev(angle.countsPerRev())`, so the angle is coded in counts. The `RunStore` object holds about 22 KB (the sample block, the codec's working memory, two chunk buffers and the directory listing), so it belongs in static memory, not on a task's stack.
3. On a resume, in Resetting: `planResume(cp, report, now, procedure, runStore, settings)` instead of `openRun()`. It opens the file again itself. `now` holds the self-test result, the Sampler's angle, the encoder's own reading and counts per turn, `resume_tol_mdeg`, and whether Set zero was done since the restart (with its offset). On `ResumeWhy::Ok`, set the dial position offset to `plan.zeroMdeg`, restore the procedure from `cp.procedure`, and resume by itself only if `plan.autoResume` is set. Otherwise report `resumeWhyName(plan.why)` and offer End run.
4. While the motor turns, optionally: `RunStore::stage()`, which reads FRAM only, to shorten the next save.
5. At each save point (end of a position, Holding, Stopping, Completing): fill a `Checkpoint` (run settings with `captureRunSettings()`, dial position offset, dial angle, the encoder's own reading and counts per turn, procedure block from the procedure), then `RunStore::commit()`. It fills the ring id, last record and last sample and calls `Checkpoints::save()` itself. While the driver is enabled, set the Sampler's flash flag around the call (design, item 4 of the flash rule). `Status::Refused` means the motor still turns: a firmware error, since the save points are at standstill.
6. When the run ends (Complete, or End run): commit with `RunStatus::Ended`. Then `closeRun()`.
7. Before Start, in Idle: `makeRoom(runBytes, cp.runId, deleted)`. On `Status::Full`, refuse Start with `flash_full`. Then `nextRunId(cp.runId)` for the new run.
8. A save that returns `Status::Full`: hold with `why` = `flash_full`, and retry the save after each `run_copied`.
9. Protocol for the laptop's copy, as built (`firmware/README.md` has each line):
   - `runs` replies with each run's id, size and whether it is copied (`listRuns()`); it is taken where a run's file is read, Held at a standstill included;
   - `run_read` with `run`, `at` and `len` sends that part of the file as `run_data` lines of up to 144 bytes in base 64, then a closing `run_read` event (`readRun()`, 8,064 bytes a read); `run_read_stop` ends a read in course, and the closing event then has `why` `stopped`;
   - `run_copied` with `run`, `bytes` and `crc` calls `markCopied()`, and the `run_copied` event carries the result. Its refusals: `copy_mismatch` (Invalid), `run_open` (Refused), `not_found` (NotReady). Since 7 Dec `readRun()` reads the open run too, as far as its last save; only the mark is refused for it (design, "Copying during a run as built").
   All of these run only at standstill, and they take the flash mutex themselves, so the caller must not hold it.

The run store takes the ring id from `SampleLog::ringId()`. The Sampler does not yet expose the encoder's own reading; the lines it needs went to Integration.

## Host tests

| Test group | What it shows |
| --- | --- |
| `Crc32.*` | The check value 0xCBF43926 for "123456789"; the table agrees with the bit-by-bit definition and gives the same CRC in pieces |
| `Checkpoint.*` | Every field survives a round trip, at the edges of its range; a changed bit in any byte is caught; a short or long copy is damaged; another version is reported with its number; impossible values are damaged; run settings go back by name; an unknown name, a robot setting or a value out of range changes nothing |
| `Checkpoints.*` | Nothing stored; saves alternate and the newest wins; the newest wins across the wrap of the generation count; one damaged copy falls back to the other, and the next save replaces the damaged one; both damaged or unreadable; another version, then replaced; refused while the motor turns and allowed at standstill with the driver enabled; every store access holds the flash mutex; a failed write keeps the newest copy |
| `CheckpointPower.*` | Four saves with the power cut after every byte, for a copy written in place, a file truncated and rewritten, and a random byte at the cut. After each restart the robot finds the last record whose save returned Ok, unchanged, or none before the first; then it saves again and finds that one after another restart |
| `RunStore.*` | A run without a cut keeps every record once; a small stage buffer still copies everything; refused while the motor turns with nothing written; a formatted ring starts a new segment; no file, a damaged file; the Format and Info chunks; a failed save keeps the records in the ring, which refuses new ones rather than overwrite them; `stageAhead()` lets four laps of the ring reach the file with no flash access before the save, releases only what a full stage buffer holds, and after a power cut leaves one Gap chunk and no record twice |
| `SampleCodec.*` | The simulated signals take under 3 bytes a sample; every block length from 1 to 256 comes back exact; random values come back exact or are refused; values no predictor can reach are refused and constant extremes are coded; the angle in counts is smaller, and an angle not made from counts falls back; a block cut short anywhere is refused, never read past its end |
| `RunStorePower.*` | Four positions of 20 samples and 2 protocol lines each, with the power cut before every write to flash or FRAM in turn. After each restart the robot reopens the run, carries on for 2 more positions and ends it. The file then holds every record the ring accepted, each once, in whole chunks, every sample's fields come back from the Samples chunks, and the checkpoint names its last record and last sample. Once with a large stage buffer and once with one chunk's worth |
| `SaveRule.*` | Not due one slot below 75%, due at 75%; a commit clears it and `logSaved()` turns true; the protocol name |
| `RunSave.*` | The state machine's side, on the simulator: a Start makes the file with its header and what the ring held before; a bad `time` is refused; a Stop saves every record once; a run saves after each trial combination and ends its file at Complete; Holding saves; a new Start ends the run before it; a fault saves up to the fault record; the 75% rule saves in Execute with no state change; a failed save holds with `save_failed` or `flash_full` and Unhold retries; a failed last save keeps the records for the next run's file and refuses `restart`; Manual mode goes on unstored after a failed save; Start is refused with `no_storage` or `flash_full` unless `run_store` is 0; a file that cannot be made is the fault `run_store` with the driver never enabled; a Stop while the file is made; a jog of 130 s and a Final turn of about 200 s are stored whole |
| `FullFlash.*` | Only run files are listed; run ids go up past every file and the checkpoint; a copy is marked only when its size and CRC match, never for the open run or while the motor turns; copied runs go oldest first, never an uncopied run or the one named, and every copied run when the room needs them all; a save deletes a copied run or holds with the records kept, then goes on once a run is copied; a cut during a mark or a delete leaves each run under one name |
| `RunResume.*` | The state machine's side, on the simulator: a stopped run goes on from its checkpoint and tries every combination once; a run cut by a power failure ends with the same trials as the uncut run, and its file holds both start-ups; a dial that moved is refused until its position is set; a ring lost in the cut leaves a gap and the run goes on, and the loss is still reported when the robot restarts once more before the resume; `auto_resume` goes on with no command; nothing to resume and a missing run file are refused, and End run still ends the run; a refused Start leaves the run in progress; a Stop during the checks gives the resume up; a run that met a fault goes on after Clear; End run after a power cut finishes the run's file |
| `RunCopy.*` | The laptop's copy, on the simulator: a whole run comes back byte for byte in lines of at most 256 characters; a part is read from any byte, and past the end gives no byte; a run is marked only when size and CRC-32 match, is then listed as copied and can still be read; the refusals (fields missing, no such run, a second read, Execute, the run in progress, no file system); a `hello` ends a read; a hold after a failed save lasts ten minutes without a fault and stores no sample meanwhile (design, "Storing samples where they are used"); `run_read_stop` ends one while a part is read and between two lines of a part, and the next read goes on from there; a run held by a full flash goes on by itself once the laptop has copied an older run in Held |
| `Base64.*` | The test vectors of RFC 4648, section 10; the alphabet's last characters; a buffer too small gets nothing |
| `Resume.*` | A resume from the checkpoint keeps every dial number; a small move across the encoder's wrap is accepted; `auto_resume` follows the run setting; a formatted ring is reported and the run goes on; each of the 15 failures gives its name and leaves the settings unchanged; the tolerance is inclusive; names are distinct snake_case; Set zero after the restart replaces the angle check and keeps the rest |

Deliberate faults caught: writing always to the same checkpoint copy, and no CRC check (`CheckpointPower`); resuming the copy from the ring's mark instead of the file (`RunStorePower`); moving the ring's mark before the file is written (`AFailedSaveKeepsTheRecordsInTheRing`).

## On-target checks

Each needs a bare Nano ESP32 (the FRAM chip too for check 3); none needs the motor.

1. **Save time.** Time 100 checkpoint saves, and 100 commits of one position's records (phase 1), with `esp_timer_get_time()`. Record the median and the longest: they add to the stop at the end of each position.
2. **Power cut during saves.** Save once a second and cut all power (USB) 20 times. After each restart the newest copy is valid and its generation is at most one below the last one printed before the cut.
3. **Power cut during commits.** Commit a fake position once a second and cut all power 20 times. After each restart, `reopenRun()` succeeds and the file read on the laptop has every record number once, with no gap.
4. **Unreadable copy.** Delete one copy's file by hand: the robot reports `otherDamaged` false and loads the other. Overwrite it with zeros: `otherDamaged` true.
5. **Copy before Start.** Time the copy of one whole run (about 1.6 MB in phase 1) to the laptop over Wi-Fi and over USB, and time the delete of one run file. Both hold up Start. Espressif's best lab figure for ESP32-S3 TCP is 20 Mbit/s ([ESP-IDF, Wi-Fi throughput](https://docs.espressif.com/projects/esp-idf/en/v6.0/esp32s3/api-guides/wifi-driver/wifi-performance-and-power-save.html)).
6. **Resume across a cut.** (Check 13 of `firmware/README.md` is the same check through the protocol, with a ring in RAM.) Set zero, save a checkpoint, cut the power. With the dial untouched, the resume is `ok` and the dial number read back matches the one before the cut. Turned by hand past `resume_tol_mdeg` while off, it is `dial_moved`. Record the move the encoder shows with the dial untouched: it sets a floor for `resume_tol_mdeg`.
7. **Full flash.** Fill the partition with run files until an append fails. Record what `freeBytes()` reported just before. Then fill again with saves only, and check that none fails while `freeBytes()` is above the save's bytes plus 24 KB. Then mark one run copied and check that the next save deletes it and succeeds.
