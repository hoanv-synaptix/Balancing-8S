# DCDC UART commissioning

## Line format

Commands are ASCII and should be terminated with `CRLF` (`\r\n`).
Commands are case-insensitive. Extra spaces and tabs are accepted.

Invalid commands are rejected and do not modify the active configuration.
Runtime configuration is stored in RAM only and returns to defaults after MCU
reset.

## Quick command reference

### Recommended commissioning flow

For a complete PACK â†’ CELL balance session, use this order:

```text
DCDC SETUP CC_CV <VSET_MV> <IMAX_MA> <OVP_MV> <OCP_MA> <KP_I> <KI_I> <KP_V> <KI_V>
BLC SCAN
BLC STATUS
BLC BALANCE START <TIME_MS>
BLC BALANCE STOP
```

Example:

```text
DCDC SETUP CC_CV 6000 1000 15000 3000 500 200 350 80000
BLC SCAN
BLC BALANCE START 1000
```

Do not send `DCDC START` before `BLC BALANCE START`. The BLC controller first
selects the HC595 route and turns `EN` on, then starts DCDC PWM at duty zero.
When the balance session ends, it stops PWM, waits for DCDC to become idle, turns `EN`
off, clears the route, and scans the cells again.

### All supported commands

| Command | Purpose |
| --- | --- |
| `DCDC SETUP CC ...` | Configure current-control mode and select `CC`. |
| `DCDC SETUP CC_CV ...` | Configure cascade mode and select `CC_CV`. |
| `DCDC CAL CURRENT ...` | Set PA7 offset/current correction while idle. |
| `DCDC OPEN_START ...` | Commissioning-only open-loop start with protection. |
| `DCDC START` | Start DCDC directly; do not use during auto-balance. |
| `DCDC STOP` | Stop DCDC; delegates to BLC stop during auto-balance. |
| `DCDC STATUS` | Print status and toggle periodic 1-second status. |
| `DCDC STATUS 0` | Disable periodic status. |
| `DCDC STATUS 1` | Enable periodic status and print one sample. |
| `DCDC TRACE ON [HZ]` | Enable Teleplot trace, default 20 Hz. |
| `DCDC TRACE OFF` | Disable Teleplot trace. |
| `DCDC TRACE STATUS` | Show Teleplot trace state and rate. |
| `DCDC MODE OPEN\|CC\|CC_CV` | Change mode while DCDC is idle. |
| `DCDC DUTY_PERMILLE <value>` | Set open-loop duty while idle. |
| `DCDC ISET_MA <value>` | Set CC current while idle. |
| `DCDC VSET_MV <value>` | Set voltage target while idle. |
| `DCDC IMAX_MA <value>` | Set maximum CV current reference while idle. |
| `DCDC KP_I <value>` / `DCDC KI_I <value>` | Change current PI gain while idle. |
| `DCDC KP_V <value>` / `DCDC KI_V <value>` | Change voltage PI gain while idle. |
| `DCDC DEFAULT` | Restore compile-time DCDC defaults while idle. |
| `DCDC HELP` | Print DCDC command summary. |
| `BLC SCAN` | Measure Cell 1..8 sequentially. |
| `BLC SCAN AUTO <1000..60000>` | Repeat a complete cell scan at the selected interval in ms. |
| `BLC SCAN STOP` | Stop automatic scanning and safely clear the active route. |
| `BLC STATUS` | Print BLC, cell, route, and DCDC balance status. |
| `BLC DELTA_MV <1..65535>` | Set the cell-voltage delta threshold in mV while idle. |
| `BLC IR CONFIG <GAIN_X10> <MIN_CURRENT_MA>` | Set VRC gain and minimum valid DCDC current for internal-resistance capture while idle. |
| `BLC NTC CONFIG <R25_OHM> <BETA>` | Set the cell NTC profile while BLC is idle. |
| `BLC NTC SCAN` | Immediately sample all eight cell NTC channels for commissioning. |
| `BLC BALANCE RELAX_MS <10..60000>` | Set the post-balance relax time in ms while idle. |
| `BLC BALANCE CONFIG <10..60000> <1..65535> <10..60000>` | Set balance time, delta threshold, and relax time together. |
| `BLC BALANCE START <10..5000>` | Start a timed PACK â†’ CELL balance balance session in ms. |
| `BLC BALANCE STOP` | Stop the current balance balance session safely. |
| `BLC MEASURE <1..8>` | Measure and hold one selected cell route. |
| `BLC MEASURE AUTO <1..8> <1000..60000>` | Repeat one-cell measurement at the selected interval in ms. |
| `BLC MEASURE STOP` | Clear a manually selected measurement route. |
| `BLC STOP` | Alias for stopping measurement or balance. |
| `BLC HELP` | Print BLC command summary. |
| `EN <0\|1>` | Legacy manual route enable; not allowed during auto-balance. |
| `PWM <0\|1>` | Legacy manual PWM control; not allowed during auto-balance. |
| `1`..`8` | Legacy shorthand for `BLC MEASURE 1`..`8`. |
| `0` | Legacy shorthand for `BLC MEASURE STOP`. |

Commands are case-insensitive. Terminate every command with `CRLF`.

## BLC operation recipes

### Measure one cell manually

```text
BLC MEASURE 3
BLC STATUS
BLC MEASURE STOP
```

Equivalent shorthand:

```text
3
0
```

The selected route is passive during measurement: `EN` is not asserted. The
ADC selects PB0, takes eight samples, averages them, converts raw ADC to mV
using calibrated VDDA and the cell sense gain, then holds the route until the
stop command.

### Scan all cells

```text
BLC SCAN
BLC STATUS
```

The scan invalidates the old `cell_valid_mask`, measures Cell 1 through Cell
8, and only then calculates min/max/delta. A complete result is valid when:

```text
cell_valid_mask = 0xFF
```

For continuous monitoring while DCDC is idle:

```text
BLC SCAN AUTO 1000
BLC STATUS
BLC SCAN STOP
```

`BLC SCAN AUTO 1000` starts one complete scan immediately, then schedules the
next scan 1000 ms after the previous scan has completed. Automatic scanning is
not allowed during balancing or manual cell measurement. `BLC SCAN STOP`
stops future scans and, if a scan is in progress, lets the control state
machine clear the route safely before returning idle.

To monitor one cell continuously:

```text
BLC MEASURE AUTO 3 1000
BLC STATUS
BLC MEASURE STOP
```

Each cycle selects only the requested cell, waits for ADC settling, takes the
configured ADC samples, clears the route completely, then waits for the
interval. The route is never held between cycles. This mode is mutually
exclusive with scan auto, manual measurement, and balance.

### Start and stop automatic balance

```text
BLC SCAN
BLC BALANCE START 1000
BLC STATUS
BLC BALANCE STOP
```

The balance threshold can be changed before scanning/balancing:

```text
BLC DELTA_MV 50
```

The value is stored in RAM and resets to the firmware default after reboot.
Balancing stops when the measured cell delta is less than or equal to this
threshold.

### Internal-resistance capture during relax

The selected cell's internal resistance is captured once during the middle of
its post-balance relax interval. Balance PWM is already off before the capture
starts. PB2/`ANSW_IO` is high for 5 ms, low for 5 ms, then a guarded DCDC
CV-CC pulse starts using the active DCDC configuration. The CV loop generates
Iref, `IMAX_MA` limits it, and the CC loop controls the actual current. The
existing 100 ms soft-start is retained; VRC on PB1/ADC1_IN9 and the actual DCDC
current are sampled eight times 150 ms after the pulse starts:

```text
R_mOhm = VRC_loaded_mV * 10000 /
         (gain_x10 * I_DCDC_mA)
```

The reported resistance uses the actual current measured on PA7. The active
`IMAX_MA` must be high enough to produce a measurable pulse and remains subject
to OCP/OVP. Default gain is 8.6 (`GAIN_X10=86`) and the default minimum valid
current is 100 mA. Change the gain and validity threshold only while BLC is
idle:

```text
BLC IR CONFIG 86 100
BLC STATUS
```

An ADC/current capture error marks that IR record invalid and safely stops only
the test pulse; the balance cycle remains stopped during relax. `BLC STATUS`
prints the current IR configuration and one RAM record for every cell.

### Cell NTC temperature telemetry

The SN74LV4051 reads one cell NTC per second through PA4/ADC1_IN4; a complete
eight-cell refresh therefore takes at most eight seconds. It uses injected ADC
reads and leaves the DCDC regular ADC/DMA control loop running. The fixed board
pull-up is 150 kOhm. Until the exact sensor is known, the default profile is
10 kOhm/B4050 and each record is marked provisional. Temperature errors are
telemetry only and do not stop balancing in this firmware version.

```text
BLC NTC CONFIG 10000 4050
BLC NTC SCAN
BLC STATUS
```

The post-balance relax time can be changed before starting a balance session:

```text
BLC BALANCE RELAX_MS 2000
```

The value is stored in RAM and resets to `BLC_BALANCE_RELAX_TIME_MS` after reboot.

For quick setup of all balance parameters, use:

```text
BLC BALANCE CONFIG 5000 50 2000
BLC BALANCE START
```

The arguments are `balance_time_ms`, `delta_threshold_mv`, and
`relax_time_ms`. The configured balance time is used when `START` has no
argument.

The balance command does not accept a current parameter. Current is produced
by DCDC CC/CV: the voltage PI creates `Iref`, the active `IMAX_MA` limits it,
and the current PI controls the actual current.

The automatic sequence is:

```text
HC595 route â†’ EN ON â†’ DCDC PWM start â†’ CC/CV soft-start
â†’ balance session timeout â†’ DCDC PWM OFF â†’ EN OFF â†’ route clear â†’ rescan
```

After PWM and route teardown, the controller waits the configured 1000 ms
balance relaxation period before starting the next full cell scan. The next
session always selects the lowest cell from that new scan.

If the new scan still has `delta > DELTA_THRESHOLD`, the lowest cell is
selected again for the next balance session. If the delta is within the threshold, the
balance session completes.

## V4.0 pulse observer

V4.0 is observation only. It does not change the V3 balance decision, pulse
time, current limit, route selection, or stop conditions. During each timed
PACK -> CELL pulse it records signed charge using `mA*us`:

```text
PACK -> CELL = positive current
CELL -> PACK = negative current
Qpulse = sum(current_mA * 100 us)
```

Capture starts immediately before DCDC start and continues after PWM is off
until three consecutive samples are below 50 mA, or for a maximum decay
window of 10 ms. A decay timeout is recorded as a learning flag; it does not
by itself fault the power stage.

After the 1000 ms V3 relaxation period, the next full scan completes the
record. The target is locked before the pulse and the reference is the median
of the other seven cells:

```text
Vtarget_locked = median(other_cells) - 10 mV
improvement    = error_before - error_after
```

No EMA, confidence score, Q estimator, adaptive gain, or nonvolatile model is
implemented in V4.0. Use the normal Teleplot trace command while commissioning:

```text
DCDC TRACE ON 20
DCDC TRACE OFF
```

The trace adds `v4_*` variables including `v4_q_mA_us`, current min/average/max,
before/after cell voltage, improvement, reference shift, response validity,
learning flags, and scan generation. A complete pulse is also written as one
`[I] [BLCV4]` log record after the post-relax scan. A nonzero learning flag or
`v4_response_valid=0` means the record must not be used for later model tuning.

V4.1 observes valid V4.0 records with fixed-point EMA only. It reports
`v41_q_ema_mA_us`, `v41_improvement_ema_mv`, and
`v41_response_ema_x1e9`, plus valid/rejected counters and response min/max.
Rejected records do not change the EMA. The state is RAM-only and resets on
firmware boot. V4.1 never changes DCDC current, PWM duty, route selection, or
the V3 balance time.

## Grouped DCDC setup commands

The recommended commissioning command for current control is:

```text
DCDC SETUP CC <VSET_MV> <IMAX_MA> <ISET_MA> <OVP_MV> <OCP_MA> <KP_I> <KI_I>
```

Example:

```text
DCDC SETUP CC 12000 1000 500 14000 1200 100 20
```

For cascaded voltage/current control:

```text
DCDC SETUP CC_CV <VSET_MV> <IMAX_MA> <OVP_MV> <OCP_MA> <KP_I> <KI_I> <KP_V> <KI_V>
```

Example:

```text
DCDC SETUP CC_CV 12000 1000 14000 1200 500 200 350 80000
```

The setup command is applied atomically through configuration validation.
It is accepted only while DCDC is idle.

### Setup parameter meanings

The `SETUP CC` parameters are positional:

| Position | Name | Unit | Meaning |
| --- | --- | --- | --- |
| 1 | `VSET_MV` | mV | DCDC output-voltage setpoint compared with Vout measured at PA6. |
| 2 | `IMAX_MA` | mA | Maximum current that the CV loop may request. |
| 3 | `ISET_MA` | mA | Current setpoint for CC mode and its soft-start target. |
| 4 | `OVP_MV` | mV | Software overvoltage trip threshold from PA6. |
| 5 | `OCP_MA` | mA | Software overcurrent trip threshold from PA7. |
| 6 | `KP_I` | scaled | Inner current PI proportional gain. |
| 7 | `KI_I` | scaled | Inner current PI integral gain. |

The `SETUP CC_CV` command does not contain `ISET_MA`. The outer voltage PI
generates the current reference from zero and limits it by `IMAX_MA`:

```text
VSET - Vout(PA6) â†’ Voltage PI â†’ Iref (0..IMAX_MA)
```

Its parameters are:

| Position | Name | Unit | Meaning |
| --- | --- | --- | --- |
| 7 | `KP_V` | scaled | Outer voltage PI proportional gain. |
| 8 | `KI_V` | scaled | Outer voltage PI integral gain. |

The gain scale is `DCDC_PI_GAIN_SCALE = 1000`. The original PLECS starting
values were:

```text
Kp_i = 300   (PLECS Kp_i = 0.3)
Ki_i = 200   (PLECS Ki_i = 200)
Kp_v = 500   (PLECS Kp_v = 0.5)
Ki_v = 200   (PLECS Ki_v = 200)
```

The current hardware-tuned commissioning defaults are:

```text
Kp_i = 500
Ki_i = 200
Kp_v = 350
Ki_v = 80000
```

These values are validated on the real hardware for the configured 10 kHz CC
and 5 kHz CV loop rates, but should still be rechecked after hardware, load,
or protection-limit changes.

Rules:

- In `CC`, `ISET_MA <= IMAX_MA`.
- In `CC_CV`, `IREF_MA` is generated by the voltage PI and is limited by
  `IMAX_MA`.
- In `CC_CV`, the active Iref limit ramps from zero to `IMAX_MA` during the
  configured 100 ms soft-start; the voltage PI uses that dynamic limit for
  anti-windup.
- `ISET_MA <= IMAX_MA <= OCP_MA` and `VSET_MV < OVP_MV`.
- `OVP_MV` and `OCP_MA` must be non-zero before start.
- `VSET_MV` must be non-zero before start.
- Duty is always limited to `0..450 permille` (`0..45%`).
- Gains are integer values scaled by `DCDC_PI_GAIN_SCALE`.
- `SETUP CC` selects current-control mode after acceptance.
- `SETUP CC_CV` selects cascaded voltage/current-control mode after acceptance.
- Default PI gains are named `DCDC_DEFAULT_*` defines and are translated from
  the PLECS C-script. They remain commissioning starting values and must be
  validated again because the firmware loop rates differ from PLECS.
- No setup command bypasses ADC validity or protection checks.
- OVP uses two consecutive unfiltered PA6 samples; CV and telemetry use the
  filtered PA6 value. OCP uses the first calibrated PA7 sample over limit.

## Current calibration

PA7 uses the common VREFINT-to-VDDA conversion chain. The default current
conversion is valid without entering calibration values:

```text
offset_raw = 0
correction = 1.0
```

Physical conversion:

```text
VDDA = 1.2 V * 4095 / VREFINT_RAW
VPA7 = VDDA * (PA7_RAW - offset_raw) / 4095
Iout = VPA7 / (10 mOhm * 31.36)
```

Optional PA7 correction can be applied later with:

```text
DCDC CAL CURRENT <OFFSET_RAW> <GAIN_NUM> <GAIN_DEN>
```

Example:

```text
DCDC CAL CURRENT 2048 1000 1
```

The values are optional correction values. The default hardware conversion is
already active; use this command only after comparing against a trusted current
measurement.

## Start and stop

```text
DCDC START
DCDC STOP
DCDC STATUS
DCDC TRACE ON [HZ]
DCDC TRACE OFF
DCDC TRACE STATUS
DCDC HELP
DCDC DEFAULT
```

## Teleplot trace

The commissioning trace is disabled after reset and is independent of the
periodic `DCDC STATUS` log. Enable it at 20 Hz with:

```text
DCDC TRACE ON 20
```

The accepted range is `1..50 Hz`; `DCDC TRACE ON` uses the default `20 Hz`.
Disable it with `DCDC TRACE OFF` or inspect its state with:

```text
DCDC TRACE STATUS
```

When enabled, the firmware sends raw Teleplot lines without logger prefixes.
The prefixes group related signals in the Teleplot variable list:

```text
>cc_iref:<mA>
>cc_iout:<mA>
>cc_error:<mA>
>cv_vset:<mV>
>cv_vout:<mV>
>cv_error:<mV>
>ctrl_ilim:<mA>
>ctrl_iref:<mA>
>ctrl_duty:<permille>
>ctrl_mode:<number>
>ctrl_state:<number>
>ctrl_fault:<number>
>cell_1_mv:<mV>
>cell_2_mv:<mV>
>cell_3_mv:<mV>
>cell_4_mv:<mV>
>cell_5_mv:<mV>
>cell_6_mv:<mV>
>cell_7_mv:<mV>
>cell_8_mv:<mV>
>cell_valid_mask:<number>
>cell_min_mv:<mV>
>cell_max_mv:<mV>
>cell_delta_mv:<mV>
>cell_target:<1..8>
>blc_state:<number>
>blc_route_owner:<number>
>blc_en:<0|1>
>blc_elapsed_ms:<ms>
>blc_scan_count:<number>
>dcdc_state:<number>
>dcdc_fault:<number>
```

`cc_error` is `cc_iref - cc_iout` and `cv_error` is `cv_vset - cv_vout`.
Invalid voltage/current samples are exported as zero for that sample; the
trace never runs from the ADC or control-loop interrupt.

`DCDC START` is accepted only when all of the following are true:

- DCDC state is `IDLE`.
- Configuration is valid.
- `VSET_MV`, `IMAX_MA`, `OVP_MV` and `OCP_MA` are non-zero.
- PA7 current conversion is valid by default; optional offset/correction may
  be applied later.
- ADC feedback samples are available and fresh.
- PWM driver is configured successfully.

Start sequence:

```text
validate config/calibration
â†’ reset PI
â†’ start ADC feedback
â†’ PWM duty = 0
â†’ start PWM
â†’ soft-start Iref
â†’ CC or CC-CV control
```

### Control modes

`OPEN` mode is commissioning-only:

```text
DCDC MODE OPEN
DCDC DUTY_PERMILLE 30
DCDC START
```

For a quick open-loop bring-up, the equivalent grouped command is:

```text
DCDC OPEN_START <DUTY_PERMILLE> <OVP_MV> <OCP_MA>
```

Example:

```text
DCDC OPEN_START 80 14000 8000
```

This command sets `OPEN_LOOP`, duty, OVP and OCP, then starts the DCDC. It
still validates VDDA, current calibration, duty limit, OVP and OCP; it does
not bypass protection. `DUTY_PERMILLE` uses permille units: `80` means 8.0%
and `450` is the maximum 45.0% duty. Stop the output with `DCDC STOP`.

The PWM duty is taken directly from `DUTY_PERMILLE`. For example, `30` means
`3%`, and `300` means `30%`. The maximum remains `450` (`45%`).

`CC` mode closes only the current loop:

```text
ISET/IREF - Iout(PA7) â†’ current PI â†’ duty
```

`CC_CV` mode closes the cascade:

```text
VSET - Vout(PA6) â†’ voltage PI â†’ Iref
Iref - Iout(PA7) â†’ current PI â†’ duty
```

In `CC` and `CC_CV`, `DUTY_PERMILLE` is not the active duty command. The
current PI calculates duty automatically. Duty changes are rejected while the
DCDC is running; stop the DCDC first before changing configuration.

When no power stage is connected, PA6 and PA7 are expected to read zero. The
ADC sample is still valid if its sequence is advancing. Do not run `CC_CV`
with a high voltage/current target in this condition because the voltage loop
will continuously increase its current request while `Vout` remains zero.

Stop sequence:

```text
DCDC STOP
â†’ Iref = 0
â†’ duty = 0
â†’ PWM OFF
â†’ stop DCDC ADC acquisition
â†’ IDLE / SAFE_TO_MEASURE
```

Faults force duty to zero, stop PWM and latch the power manager in `FAULT`.
The MCU must be reset before restarting after a latched fault.

## Individual tuning commands

These commands remain available for controlled tuning while DCDC is idle:

```text
DCDC MODE OPEN|CC|CC_CV
DCDC DUTY_PERMILLE <value>
DCDC ISET_MA <value>
DCDC VSET_MV <value>
DCDC IMAX_MA <value>
DCDC KP_I <value>
DCDC KI_I <value>
DCDC KP_V <value>
DCDC KI_V <value>
```

Changing PI gains resets the corresponding controller history through the
configuration update. Open-loop mode is commissioning-only and must use a
current-limited source and a low duty.

## PLECS-to-firmware mapping

The current PLECS controller script specifies:

```text
Kp_v = 0.5, Ki_v = 200
Kp_i = 0.3, Ki_i = 200
Ts_PI = 20 us
```

Firmware stores the proportional gains after unit conversion and uses an
integer scale of `DCDC_PI_GAIN_SCALE=1000`:

```text
DCDC_DEFAULT_VOLTAGE_KP = 350
DCDC_DEFAULT_VOLTAGE_KI = 80000
DCDC_DEFAULT_CURRENT_KP = 250
DCDC_DEFAULT_CURRENT_KI = 200
```

The values are starting points. They are not proof of stability at the
firmware loop rates (`10 kHz` current loop and `5 kHz` voltage loop); board
step-response testing is required before increasing current or duty.

## ADC and control timing

The DCDC feedback path is synchronized as follows:

```text
TIM1 center PWM:       160 kHz
TIM1 divided TRGO:     10 kHz
TIM3 phase OC1REF:     ADC trigger about 1.56 us after TIM1 TRGO
ADC1 PA6 + ADC2 PA7:   regular-simultaneous sample pair
ADC1 DMA:              publishes the packed voltage/current pair
CC control tick:       one update per synchronized pair, 10 kHz
CV control tick:       one update per 2 pairs, 5 kHz
PWM carrier:           160 kHz
```

The ADC may be sampled faster in a future hardware variant, but the control
calculation and duty preload update remain scheduled at the configured control
rate. BLC measurement takes exclusive ADC1 ownership only after DCDC PWM and
the synchronized feedback path have been stopped.

```text
PA6 / Vout
    Vset - Vout -> Voltage PI -> Iref

PA7 / Iout
    Iref - Iout -> Current PI -> duty

TIM1
    duty -> 160 kHz Push-Pull PWM

PB0 / selected cell
    BLC route -> ADC -> supervisor
    (not connected directly to either fast PI loop)
```

Hardware feedback gains:

```text
PA6: (150 kÎ© + 10 kÎ©) / 10 kÎ© = 16
PA7: 10 mÎ© shunt Ã— 31.36 amplifier gain = 0.3136 V/A
```

At nominal VDDA = 3.3 V, the PA7 path is approximately `2.57 mA/count`.
The PA7 hardware gain is defined in `dcdc_config.h`. `offset_raw` defaults to
zero and may be corrected later using the optional calibration command.


DCDC SETUP CC 12000 1100 1000 15000 3000 50 800

DCDC SETUP CC_CV 13000 1000 15000 3000 500 200 350 80000

## OVP/OCP recovery

OVP/OCP cuts PWM immediately and resets the PI state. The first protection
events enter `PROTECTION_RECOVERY`; firmware waits for the configured delay and
checks that voltage/current have fallen below the recovery thresholds before
returning to `IDLE`. A new `START` command is required; firmware does not
automatically restart PWM.

The default protection policy is configured in `dcdc_config.h`:

```text
recovery delay:       1000 ms
maximum trips:        3 consecutive events
stable reset time:    5000 ms
recovery threshold:   95% of OVP/OCP limit
```

After the maximum consecutive trips, the DCDC remains latched in `FAULT` and
requires a firmware reset. `DCDC STATUS` and Teleplot expose the trip count,
last protection fault, lockout flag, and remaining recovery time.
