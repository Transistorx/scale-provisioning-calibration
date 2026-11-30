# TASK_STATE (keep out of commits)

## Goal
M1: Calibration settles quickly and correctly with a 1 kg weight; +-20 g noise-cancelling on the weight reading.

## Risk level
SAFETY CRITICAL (calibration sets the reported/paid weight). QA >= 90 -> safety reviewer -> user hardware validation.

## Evidence
- User log: zero -724642, net ~109,300 counts, SD ~110 at 1 kg, 0.518 kg shown = default factor 210893 counts/kg (cal_model.c:5) after a failed calibration. Old assumed noise 50 counts, so settle never passed.

## Decisions
- User has NOT yet decided C2: deadband on the published/paid weight (keep / display-only / smaller value).

## Status (all UNCOMMITTED, diff scratchpad m1_r3.diff)
- Dev round 0: cal_session measured noise, 20 g tolerance, scale_core deadband.
- QA r1 83 FAIL -> dev correction 1 -> QA r2 91 PASS.
- Safety r1 REJECT (C1 unbounded drift bias, C2 deadband on paid weight) -> dev correction 2 (fresh developer): 0.25% bias gates, re-zero band, noise learning gated -> QA r3 93 PASS.
- Safety r2: C1/O1/O2 closed; C2 UNSAFE-PENDING-DECISION. Blocked on user.

- 2026-11-22 M2 (UNCOMMITTED): user reported calibration always failing ("unstable"). Root cause: 1 % latch and 0.25 % slope/halves gates fail on noise alone (~+-12 g at 1 kg). USER DECISION: allow 20 g error on a saved point to tolerate +-20 g jitter (10 kg cell, 1 kg+ weights). Changes: cal_session gates use the 20 g tolerance (slope over a 10 s horizon), measure-restart needs a step above 5 median SEs of noise, noise ceiling 40x prior; scale_core stable range +-20 g (SCALE_STABLE_RANGE_KG), display hold only on the tighter band (no ratchet). QEMU full 296/0, idf.py build clean. NOT yet QA or safety reviewed; this relaxes the safety r1 C1 bias budget on purpose.

- 2026-11-22 M2b (UNCOMMITTED): USER DECISION raised calibration tolerance 20 g -> 50 g (CALS_TOLERANCE_G): a saved point may be off by up to 50 g (5 % at 1 kg; the tolerance is still capped at 5 % of the net, so 200 g weights get 10 g). Slope budget 5 g/s over the 10 s horizon. cal_flow TARGET_SE_G 2 g -> tolerance/10 = 5 g, because 2 g is unreachable with 128 samples at +-50 g jitter. scale_core live stable range left at +-20 g. QEMU full 297/0, idf.py build clean. No hardware, no QA or safety review.

## Open defects
- C2 pending user decision. O5 stuck-sensor constant value accepted (pre-existing, follow-up). 100-200 g weights fail safe as FAIL_CREEP.

## Last verified tests
- QEMU: cal_session 27/0, scale_core 31/0, provisioning 70/0, full 293/0; idf.py build clean. No hardware.

## Token log
- scout 77k; fw1 151k+166k(resume); QA 85k+96k+121k; safety 88k+(re-review); fw2 129k
