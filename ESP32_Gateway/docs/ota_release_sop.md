# OTA Release SOP

1. Build `ESP32_Gateway` firmware.
2. Copy the firmware asset you want to publish.
3. Run `tools/make_ota_manifest.ps1` to generate `ota-manifest.json`.
4. Upload both files to a GitHub Release:
   - `firmware.bin`
   - `ota-manifest.json`
5. Confirm the release asset URL in the ESP32 Web UI or stored OTA config.

Example:

```powershell
.\tools\make_ota_manifest.ps1 \
  -Firmware .\build\ESP32_Gateway.bin \
  -VersionCode 1002003 \
  -VersionLabel 1.2.3 \
  -FirmwareUrl https://github.com/<org>/<repo>/releases/download/v1.2.3/ESP32_Gateway.bin \
  -ReleaseTag v1.2.3 \
  -OutFile .\build\ota-manifest.json
```
