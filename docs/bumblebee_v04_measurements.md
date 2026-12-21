# Air Wick Board Revision Bumblebee-V04: Measurements

Some Air Wick units ship with a board marked **Bumblebee-V04**, which differs from the one in the [modification guide](airwick_mod.md). These measurements show where to connect the ESP32-H2 motor pins after removing U1.

## How the measurements were taken

- Multimeter in resistance (Ω) mode.
- Board orientation: **UPT9852** label at the top, R1 and R2 to the left of U1.
- U1 left-row pads are numbered **top to bottom** (1 = top, 4 = bottom).
- "Top" and "bottom" of a resistor are its upper and lower terminals in that orientation (R1 and R2 are mounted vertically).

| Reading | Meaning |
|---|---|
| 0–1 Ω | Direct connection |
| ~100 Ω | Connected through a resistor |
| OL | No connection |

## R1 (marking 101, 100 Ω, the lower of the two resistors next to U1)

| U1 left pad | R1 top | R1 bottom |
|---|---|---|
| 1 (top) | 0 Ω | 0 Ω |
| 2 | 200 Ω | 200 Ω |
| 3 | 100 Ω | **0 Ω** |
| 4 (bottom) | 100 Ω | 100 Ω |

## R2 (marking 101, 100 Ω, the upper of the two resistors next to U1)

| U1 left pad | R2 top | R2 bottom |
|---|---|---|
| 1 (top) | 0 Ω | 0 Ω |
| 2 | 100 Ω | **0 Ω** |
| 3 | 200 Ω | 200 Ω |
| 4 (bottom) | 100 Ω | 100 Ω |

## Result

| U1 left pad | Connected to | ESP32-H2 pin |
|---|---|---|
| 2 | R2, bottom terminal | **GPIO11** (`MOTOR_UP_PIN`) |
| 3 | R1, bottom terminal | **GPIO12** (`MOTOR_DOWN_PIN`) |
| 4 | Most likely GND (~100 kΩ through pull-downs R3/R4) | Leave unconnected |
| 1 | Unclear: 0 Ω on both resistor terminals is not plausible, probably OL. Re-check before use. | Leave unconnected |

With this wiring the motor direction matches the default pin assignment in `main/common.h`; no firmware change is needed.
