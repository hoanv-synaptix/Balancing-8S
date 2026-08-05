# DCDC UART commissioning

## Line format

Commands are ASCII and should be terminated with `CRLF` (`\r\n`).
Commands are case-insensitive. Extra spaces and tabs are accepted.

Invalid commands are rejected and do not modify the active configuration.
Runtime configuration is stored in RAM only and returns to defaults after MCU
reset.

## BLC cell measurement

```text
1 ... 8
```

Requests one measurement channel:

```text
1 -> Cell0-Cell1
2 -> Cell1-Cell2
...
8 -> Cell7-Cell8
```

Only one channel may own the route at a time. The route remains held after the
ADC sample until the stop command is received:

```text
0
```

The stop command clears the HC595 route and returns BLC to idle. If DCDC is
running, BLC first requests a measurement gap; PWM must be off before ADC1 is
assigned to PB0.

## Grouped DCDC setup commands

The recommended commissioning command for current control is:

```text
DCDC SETUP CC <VREF_MV> <ILIMIT_MA> <IREF_MA> <OVP_MV> <OCP_MA> <KP_I> <KI_I>
```

Example:

```text
DCDC SETUP CC 12000 1000 500 14000 1200 100 20
```

For cascaded voltage/current control:

```text
DCDC SETUP CC_CV <VREF_MV> <ILIMIT_MA> <IREF_MA> <OVP_MV> <OCP_MA> <KP_I> <KI_I> <KP_V> <KI_V>
```

Example:

```text
DCDC SETUP CC_CV 12000 1000 500 14000 1200 100 20 50 5
```

The setup command is applied atomically through configuration validation.
It is accepted only while DCDC is idle.

Rules:

- `IREF_MA <= ILIMIT_MA`.
- `OVP_MV` and `OCP_MA` must be non-zero before start.
- `VREF_MV` must be non-zero before start.
- Duty is always limited to `0..450 permille` (`0..45%`).
- Gains are integer values scaled by `DCDC_PI_GAIN_SCALE`.
- Default PI gains are named `DCDC_DEFAULT_*` defines and are translated from
  the PLECS C-script. They remain commissioning starting values and must be
  validated again because the firmware loop rates differ from PLECS.
- No setup command bypasses ADC validity or protection checks.

## Current calibration

PA7 current calibration is required before `DCDC START`:

```text
DCDC CAL CURRENT <OFFSET_RAW> <GAIN_NUM> <GAIN_DEN>
```

Example:

```text
DCDC CAL CURRENT 2048 1000 1
```

The values must come from the board current-sensor calibration procedure; the
example is syntax only and must not be used as a hardware calibration value.

## Start and stop

```text
DCDC START
DCDC STOP
DCDC STATUS
DCDC HELP
DCDC DEFAULT
```

`DCDC START` is accepted only when all of the following are true:

- DCDC state is `IDLE`.
- Configuration is valid.
- `VREF_MV`, `ILIMIT_MA`, `OVP_MV` and `OCP_MA` are non-zero.
- PA7 current calibration is valid.
- ADC feedback samples are available and fresh.
- PWM driver is configured successfully.

Start sequence:

```text
validate config/calibration
→ reset PI
→ start ADC feedback
→ PWM duty = 0
→ start PWM
→ soft-start Iref
→ CC or CC-CV control
```

Stop sequence:

```text
DCDC STOP
→ Iref = 0
→ duty = 0
→ PWM OFF
→ stop DCDC ADC acquisition
→ IDLE / SAFE_TO_MEASURE
```

Faults force duty to zero, stop PWM and latch the power manager in `FAULT`.
The MCU must be reset before restarting after a latched fault.

## Individual tuning commands

These commands remain available for controlled tuning while DCDC is idle:

```text
DCDC MODE OPEN|CC|CC_CV
DCDC DUTY_PERMILLE <value>
DCDC IREF_MA <value>
DCDC VREF_MV <value>
DCDC ILIMIT_MA <value>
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
DCDC_DEFAULT_VOLTAGE_KP = 500
DCDC_DEFAULT_VOLTAGE_KI = 200
DCDC_DEFAULT_CURRENT_KP = 300
DCDC_DEFAULT_CURRENT_KI = 200
```

The values are starting points. They are not proof of stability at the
firmware loop rates (`1 kHz` current loop and `100 Hz` voltage loop); board
step-response testing is required before increasing current or duty.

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
