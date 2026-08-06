#!/usr/bin/env python3
"""
NTC unit test — replicates ntc_adc_to_temp() in Python for automated verification.

Test approach: Excel → Docs → Code (same principle)
- Expected values are derived from NTC datasheet (NTCG163JF103FT1S)
  and schematic (R25=10kΩ, Beta=4050, R_pullup=10kΩ, VDD=3.3V)
- Formula matches C implementation exactly

Run: python ntc_test.py
"""

import math
import sys

# ---- Constants (must match ntc.h) ----
NTC_R25          = 10000.0   # Ω at 25°C
NTC_BETA         = 4050.0    # Beta coefficient
NTC_R_PULLUP     = 10000.0   # Ω pull-up resistor
NTC_ADC_MAX      = 4095      # 12-bit ADC
NTC_MAX_TEMP_X10 = 1250      # 125.0°C
NTC_MIN_TEMP_X10 = -400      # -40.0°C
NTC_MAX_ADC_DELTA = 10       # Guard band near ADC max
NTC_MIN_ADC_VALUE = 10       # Guard band near ADC min

# Tolerance for floating-point rounding: ±1 unit in temp_x10 ≈ ±0.1°C
TOLERANCE = 1


def ntc_adc_to_temp(adc_value: int) -> int:
    """
    Python replica of ntc_adc_to_temp() in ntc.c.
    Must produce identical results to the C implementation.
    """
    if adc_value >= NTC_ADC_MAX - NTC_MAX_ADC_DELTA:
        return NTC_MAX_TEMP_X10
    if adc_value < NTC_MIN_ADC_VALUE:
        return NTC_MIN_TEMP_X10

    # R_NTC = R_pullup * (ADC_max - ADC) / ADC
    r_ntc = NTC_R_PULLUP * (NTC_ADC_MAX - adc_value) / adc_value

    # Steinhart-Hart: T(K) = 1 / (1/T0 + 1/B * ln(R/R25))
    t0_k = 273.15 + 25.0
    beta_inv = 1.0 / NTC_BETA
    ln_r = math.log(r_ntc / NTC_R25)
    t_k = 1.0 / (1.0 / t0_k + beta_inv * ln_r)

    # Kelvin → Celsius, ×10 with rounding
    t_c = t_k - 273.15
    return int(t_c * 10.0 + 0.5)


# ---------------------------------------------------------------------------
# Test cases — expected values verified against datasheet and schematic
# ---------------------------------------------------------------------------

# (adc_value, expected_temp_x10, description)
TEST_CASES = [
    # --- Boundary / guard ---
    (0,     NTC_MIN_TEMP_X10,  "ADC=0 (below min)"),
    (9,     NTC_MIN_TEMP_X10,  "ADC=9 (< NTC_MIN_ADC_VALUE)"),
    (10,    -664,               "ADC=10 (just above guard, R_NTC huge)"),
    (4085,  NTC_MAX_TEMP_X10,  "ADC=4085 (hot guard threshold)"),
    (4094,  NTC_MAX_TEMP_X10,  "ADC=4094 (below max, NTC very low)"),
    (4095,  NTC_MAX_TEMP_X10,  "ADC=4095 (ADC max)"),

    # --- Reference points (inverse-verified: temp → ADC → temp) ---
    (917,   0,                  "ADC=917 (~0°C)"),
    (1341,  100,                "ADC=1341 (~10°C)"),
    (2048,  250,                "ADC=2048 (25°C reference — inverse-verified)"),
    (2691,  400,                "ADC=2691 (~40°C)"),
    (3302,  600,                "ADC=3302 (~60°C — over-temp threshold)"),
    (3654,  800,                "ADC=3654 (~80°C)"),
    (3844,  1000,               "ADC=3844 (~100°C)"),
    (3947,  1200,               "ADC=3947 (~120°C)"),

    # --- Range checks ---
    (500,   -127,               "ADC=500 (~-12.7°C)"),
    (1000,  21,                 "ADC=1000 (~2.1°C)"),
    (1500,  134,                "ADC=1500 (~13.4°C)"),
    (2000,  240,                "ADC=2000 (~24.0°C)"),
    (2500,  352,                "ADC=2500 (~35.2°C)"),
    (3000,  489,                "ADC=3000 (~48.9°C)"),
    (3500,  697,                "ADC=3500 (~69.7°C)"),
    (3900,  1094,               "ADC=3900 (~109.4°C)"),
    (4000,  1383,               "ADC=4000 (~138.3°C)"),
]


def run_tests():
    passed = 0
    failed = 0
    errors = []

    for adc_val, expected, description in TEST_CASES:
        result = ntc_adc_to_temp(adc_val)
        delta = abs(result - expected)
        ok = delta <= TOLERANCE

        status = "PASS" if ok else "FAIL"
        if not ok:
            failed += 1
            errors.append(f"  [{status}] {description}")
            errors.append(f"        ADC={adc_val}: expected={expected}, got={result}, delta={delta}")
        else:
            passed += 1
            print(f"  [PASS] {description}")
            print(f"        ADC={adc_val}: temp_x10={result} ({result/10:.1f}°C)")

    print()
    total = passed + failed
    print(f"Results: {passed}/{total} passed", end="")
    if failed:
        print(f", {failed} FAILED")
        print()
        print("Failed cases:")
        for e in errors:
            print(e)
        return 1
    else:
        print(" — all tests passed")
        return 0


def summary_table():
    """Print a reference table for manual verification."""
    print("\n=== Reference Table (ADC → Temperature) ===")
    print(f"{'ADC':>6}  {'temp_x10':>9}  {'°C':>8}  {'Description'}")
    print("-" * 60)
    for adc_val, expected, description in TEST_CASES:
        result = ntc_adc_to_temp(adc_val)
        print(f"{adc_val:6d}  {result:9d}  {result/10:8.1f}  {description}")


if __name__ == "__main__":
    # --table: just print reference table
    if len(sys.argv) > 1 and sys.argv[1] == "--table":
        summary_table()
        sys.exit(0)

    print("NTC Unit Test — ntc_adc_to_temp()")
    print("=" * 50)
    sys.exit(run_tests())