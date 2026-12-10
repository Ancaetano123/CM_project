# AI-use statement (draft: edit it until every line is true)

The course allows AI tools for preliminary research, clarifying concepts, supporting implementation,
supporting testing and linguistic review. It does not allow presenting AI-generated text, code or
analyses as your own. This file says what was what in this project.

## Tools

- Claude (Anthropic), used by Nilabh Pandey. The tooling listed below was produced in a chat session
  on 10 December 2026. Earlier in the project the same tool was used for topic ideas, pointers to
  literature and the wording of messages.
- Other AI tools used by group members: (fill in, or write "none").

## What the AI tool produced

- `firmware/`: all source files of the test firmware, `platformio.ini` and the board file.
  (`firmware/lib/` holds unmodified third-party libraries by Arduino; RadioLib and M5GFX are downloaded at build time.)
- `tools/station.py` and `tools/dashboard.html`: the logger and the live page.
- `sim/sim.cpp`: the PC simulation used to test the firmware logic, and the files in `sample_data/` made with it.
- The text of `README.md` and of the files in `docs/`, and the worksheets in `analysis/` and `modem_sim/`.
- The empty function skeletons (`analysis/analysis.py`, `modem_sim/modem.py`) and both `selfcheck.py` files with their expected values.

## What we did ourselves

(Fill in. Examples of what belongs here if it is true.)

- Chose the topic, the measurement spots and the settings to compare.
- Flashed the boards, carried out all measurements, wrote the notes.
- Wrote the bodies of every function in `analysis/analysis.py` and all plotting and statistics code.
- Wrote `modem_sim/modem.py` and its experiments.
- Wrote the motion detector and the collision and adaptive-link analysis.
- Interpreted the results, wrote the demonstrator tutorial and the slides.
- Changes we made to the firmware or the logger: (list them, with the reason).

## How we checked the AI-built parts

- (For example: read `bench.h` and `plan.h` together and walked through one sweep by hand.)
- (For example: compared the measured time on air with our own formula from stage 1.)
- (For example: ran `plan` and checked the pause between packets against the 10 % rule.)

## What we can explain and reconstruct

Each of us can explain the questions listed at the end of `docs/HOW_IT_WORKS.md`.
