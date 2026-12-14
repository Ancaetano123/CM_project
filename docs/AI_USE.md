# AI-use statement

The course allows AI tools for preliminary research, clarifying concepts, supporting implementation,
supporting testing and linguistic review. It does not allow presenting AI-generated text, code or
analyses as your own. This file says what was what in this project.

## Tools

- Claude (Anthropic), used by Nilabh Pandey in chat sessions from 10 to 14 December 2026. Earlier in
  the project the same tool was used for topic ideas, pointers to literature and the wording of messages.
- TO CONFIRM: other AI tools used by group members (name them and say for what, or write "none").

## What the AI tool produced

- `firmware/`: all source files of the test firmware, `platformio.ini` and the board file.
  (`firmware/lib/` holds unmodified third-party libraries by Arduino; RadioLib and M5GFX are downloaded at build time.)
- `tools/station.py` and `tools/dashboard.html`: the logger and the live page.
- `tools/pen.py`: the driver for the Waveshare pens, including the synchronised interferer and the delay measurement.
- `tools/sniff.py`: the loop that sends `listen` commands to the logger.
- `sim/sim.cpp`: the PC simulation used to test the firmware logic, and the files in `sample_data/` made with it.
- The text of `README.md` and of the files in `docs/`, including the step lists for the pen tests.
- The worksheet `analysis/README.md`, the empty function skeleton that `analysis/analysis.py` started from,
  and `analysis/selfcheck.py` with its expected values.
- The idea of the four pen tests and of listening for other LoRa devices was proposed by the tool and chosen by us.
- Support during testing: step-by-step instructions for each measurement, a check of all log files for
  completeness on 13 December, and explanations in chat of what individual log lines show (for example the
  header fields of a LoRaWAN packet and the reading of the interferer run).

## What we did ourselves

- Chose the topic, the measurement spots and the settings to compare.
- Flashed the boards and carried out every measurement in `logs/` and `firmware/logs/`.
- Decided which experiments to run, which to drop and which to present.
- Interpretation of the results, the slides and the description of the permanent demonstrator.
- TO CONFIRM: who wrote the function bodies now in `analysis/analysis.py` and the plotting code. If an AI tool
  wrote them, move this line to the section above and name the tool.
- We made no changes to the firmware or the logger.

## How the AI-built parts were checked

- By the tool itself: the firmware logic in the PC simulation, the logger against a simulated board, `pen.py`
  against a simulated pen.
- By us: every tool was run on the real boards and pens. The logs show that the counters of sender and
  receiver agree and that the measured time on air matches the firmware's formula to within 0.3 ms.
- Known flaws found this way are listed under "Limits" in `README.md`.

## What we can explain and reconstruct

Each of us can explain the questions listed at the end of `docs/HOW_IT_WORKS.md`.