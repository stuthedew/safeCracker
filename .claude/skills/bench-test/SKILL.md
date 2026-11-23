---
name: bench-test
description: Use when planning a bench test or measurement, choosing filter or threshold settings for analysis, interpreting test data, or explaining an unexpected result or observation from the robot or test rig.
---

# Bench tests and anomalies

Stuart runs the tests and reports the data. Propose the test and wait for his result instead of estimating it.

## Before a test

1. Show the feasibility calculation for the effect being measured (expected signal, opposing noise or limit, ratio with uncertainty).
2. State the result that would show the design wrong.
3. Fix the filter and threshold settings before the run. Adjusting the analysis after seeing data produces false positives.
4. Validate detection on runs where the combination is known before trusting it on unknown ones.

## When something unexpected happens

Settling on the first explanation is the most common cause of misdiagnosis. So:

1. List at least three plausible causes, covering the mechanism, the sensor, the setup and the code.
2. For each cause, give the test that would separate it from the others.
3. Change one variable per test.
4. Choose a fix only after the tests point to one cause.

Treat Stuart's description of what he saw (for example "readings seemed to ramp before steady state") as an observation to check against the data, not as an established fact.
