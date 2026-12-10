---
name: part-selection
description: Use when recommending, pricing, comparing or buying an electronic, electromechanical or mechanical part for the safe robot, including looking up a price or vendor.
---

# Part selection

1. **Check requirements.** Check the part against every derived requirement (torque, voltage, current, resolution, sensor range, I/O, memory, mechanical fit) using its datasheet, so it does not fail one later.
2. **Real, off-the-shelf parts at typical prices.** Use the price survey as the yardstick for a reasonable price per part type: https://claude.ai/artifact/QbSBPGkbgPH65UuH9Y2AaH. There is no hard budget cap; flag a part well above the typical range and give the reason.
3. **Confirm an example exists.** For each recommended part type, give at least one example part that exists and fits, with a link and price.
4. **Vendor order.** Prefer Amazon, then Adafruit or SparkFun, then others when those lack the part. When a vendor page cannot be read automatically (Amazon blocks automated readers), mark the price or delivery as unverified.
5. **Present the options** as in the `design-decision` skill, "Present the options", including shipping cost and delivery time.
6. **Review before buying.** Before recommending a purchase, run the fresh-context review in the `design-decision` skill ("Fresh-context review").

During design, name the part type and an example part. Exact part numbers, pins and wiring come at implementation.
