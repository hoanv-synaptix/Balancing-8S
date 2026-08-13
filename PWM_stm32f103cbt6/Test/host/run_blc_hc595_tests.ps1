$ErrorActionPreference = 'Stop'

$root = Resolve-Path (Join-Path $PSScriptRoot '../..')
$out = Join-Path $PSScriptRoot 'blc_hc595_tests.exe'
$dcdc_out = Join-Path $PSScriptRoot 'dcdc_foundation_tests.exe'
$v41_out = Join-Path $PSScriptRoot 'blc_v41_tests.exe'
$ir_out = Join-Path $PSScriptRoot 'blc_ir_tests.exe'
$ntc_out = Join-Path $PSScriptRoot 'blc_ntc_tests.exe'
$gcc = (Get-Command gcc).Source

& $gcc `
    '-std=c11' '-Wall' '-Wextra' '-Werror' `
    "-I${PSScriptRoot}/host_hal" `
    "-I${root}/drivers/hc595" `
    "-I${root}/services/measurement" `
    "-I${root}/services/energy_transfer" `
    "-I${root}/services/logging" `
    "${PSScriptRoot}/test_blc_hc595.c" `
    "${root}/services/measurement/blc_hc595_adapter.c" `
    "${root}/services/measurement/blc_route.c" `
    "${root}/services/measurement/blc_control_eval.c" `
    '-o' $out

& $out
if ($LASTEXITCODE -ne 0) {
    throw "BLC/HC595 host tests failed with exit code $LASTEXITCODE"
}

& $gcc `
    '-std=c11' '-Wall' '-Wextra' '-Werror' `
    "-I${PSScriptRoot}/host_hal" `
    "-I${root}/services/energy_transfer" `
    "${PSScriptRoot}/test_dcdc_foundation.c" `
    "${root}/services/energy_transfer/dcdc_config.c" `
    "${root}/services/energy_transfer/dcdc_controller.c" `
    "${root}/services/energy_transfer/pi_controller.c" `
    "${root}/services/energy_transfer/phase_pwm_calc.c" `
    '-o' $dcdc_out

& $dcdc_out
if ($LASTEXITCODE -ne 0) {
    throw "DCDC foundation tests failed with exit code $LASTEXITCODE"
}

& $gcc `
    '-std=c11' '-Wall' '-Wextra' '-Werror' `
    "-I${PSScriptRoot}/host_hal" `
    "-I${root}/services/measurement" `
    "-I${root}/services/energy_transfer" `
    "${PSScriptRoot}/test_blc_v41.c" `
    "${root}/services/measurement/blc_v41_observer.c" `
    '-o' $v41_out

& $v41_out
if ($LASTEXITCODE -ne 0) {
    throw "BLC V4.1 host tests failed with exit code $LASTEXITCODE"
}

& $gcc `
    '-std=c11' '-Wall' '-Wextra' '-Werror' `
    "-I${root}/services/measurement" `
    "${PSScriptRoot}/test_blc_ir.c" `
    "${root}/services/measurement/blc_ir.c" `
    '-o' $ir_out

& $ir_out
if ($LASTEXITCODE -ne 0) {
    throw "BLC IR host tests failed with exit code $LASTEXITCODE"
}

& $gcc `
    '-std=c11' '-Wall' '-Wextra' '-Werror' `
    "-I${PSScriptRoot}/host_hal" `
    "-I${root}/services/measurement" `
    "-I${root}/platform/board" `
    "-I${root}/services/logging" `
    "${PSScriptRoot}/test_blc_ntc.c" `
    "${root}/services/measurement/blc_ntc.c" `
    '-lm' '-o' $ntc_out

& $ntc_out
if ($LASTEXITCODE -ne 0) {
    throw "BLC NTC host tests failed with exit code $LASTEXITCODE"
}
Write-Host "DCDC foundation host tests: PASS"
