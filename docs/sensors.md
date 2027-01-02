# Phone sensors in Windows

In **System → Sensors**, turn on **Share phone sensors with Windows** and restart Windows. The default is off. The choice applies to the whole Windows session, so any Windows app able to open a sensor can read it while WinDroid is in front. First setup does not enable sharing. Turning sharing off stops Android listeners immediately. An app can keep readings it has already received.

## From a Windows handle to the phone

- `PhoneSensors.kt` advertises available hardware with `M have`. The order in `nt/motion.cpp` is accelerometer, gyroscope, magnetometer, rotation vector, light, pressure, proximity, linear acceleration and gravity. Each entry carries the range, resolution and minimum delay. A negative delay marks an absent device.
- The kernel announces a device interface for each reported type. Each open handle has its own interval, thresholds and last report. Start and stop, closing a handle and process exit update the fastest interval for each sensor. The display host sends these as an `M` line in milliseconds. Zero means idle. Requested intervals are bounded to 20–10,000 ms. The Android driver can deliver more slowly.
- Samples carry the sensor index, age in microseconds, accuracy and four float bit patterns. Android coalesces pending samples by type. The kernel retains the latest sample and completes pending reads when the interval and change thresholds allow it. Light and proximity can be on-change sensors, for which a steady reading may legitimately be older than a second.
- Losing window focus, pausing or losing the surface stops listeners and sends `M clear`. A replacement connection starts with no sample history. The host resends demand. `M off` revokes access for the rest of the Windows session. Device interfaces that were already enumerated may still be listed. This protocol carries no location, hardware serial number or Wi-Fi name.

## Evidence and limits

**Observed on Mobile.** SensorService and apps queried interfaces by sensor type GUID. The orientation client waited for an asynchronous completion before start. Reads used overlapped I/O. The collection layout was checked with the public Windows serialization helper and synthetic fields. Only the queries exercised here are implemented. Unknown control codes fail.

**Units.** The mappings use the [Android sensor definitions](https://source.android.com/docs/core/interaction/sensors/sensor-types) and [Windows sensor model](https://learn.microsoft.com/en-us/windows-hardware/drivers/sensors/). A face-up stationary phone reports approximately −1 g on the Windows Z axis. Gyroscope values are degrees per second. Pressure is converted from hPa to [bars](https://learn.microsoft.com/en-us/windows-hardware/drivers/sensors/barometer-sensor-data-fields). Proximity is reported in millimetres with a near flag. The rotation vector supplies the [W, X, Y and Z components](https://learn.microsoft.com/en-us/windows-hardware/drivers/sensors/device-orientation-sensor-data-fields). While rotation is requested, the magnetometer can also run to supply [accuracy](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/sensorsdef/ne-sensorsdef-magnetometer_accuracy).

**Compass.** On the tested image Compass did not return a magnetic reading without the declination field. No location is requested. A zero declination follows the [Windows fallback](https://learn.microsoft.com/en-us/uwp/api/windows.devices.sensors.compassreading.headingtruenorth), so an app asking for true north can get magnetic north.

## Reproduce the guest checks

Use an idle, separate test drive prepared with `kernel/scripts/vm.sh` and `kernel/tests/build.sh`. Use the same `SERIAL`, `DIR` and `WINROOT` as those scripts. Never run two Windows sessions on one drive.

```sh
python3 kernel/tests/motion.py | adb -s "$SERIAL" shell -T sh
```

The fixture feeds synthetic input through `POCKETNT_INPUT`. Expect `motion sensor ok` and `motion I/O ok`. It checks independent handles and thresholds, sample units, stale data, equivalent quaternion signs, cancellation and revocation. It does not require an Android sensor or a running Windows desktop.
