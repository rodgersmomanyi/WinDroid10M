# 在 Windows 中使用手机传感器

在「系统 → 传感器」中开启「与 Windows 共享手机传感器」，然后重启 Windows。此选项默认关闭。开启后，WinDroid 在前台时，当前 Windows 会话中能打开传感器的应用都可读取数据。首次设置期间不启用共享。关闭共享会立即停止 Android 端的监听。应用能保留之前读到的数据。

## 从 Windows 句柄到手机

- `PhoneSensors.kt` 通过 `M have` 上报硬件清单。顺序与 `nt/motion.cpp` 一致，依次为加速度计、陀螺仪、磁力计、旋转矢量、光线、气压、距离、线性加速度和重力。每一项包含量程、分辨率和最小延迟。延迟为负表示没有该设备。
- 内核为每种可用传感器公布设备接口。每个打开的句柄独立保存采样间隔、阈值和上次报告。开始、停止、关闭句柄或进程退出时，内核重新计算每种传感器需要的最短间隔。显示主机通过 `M` 消息传回毫秒数。零表示无需采样。请求间隔限制在 20 到 10,000 毫秒之间。Android 实际提供数据的速度可能更慢。
- 样本包含传感器序号、以微秒计的数据年龄、精度等级和四个浮点数的位表示。Android 端合并同类待发样本。内核保留最新读数，在满足间隔和变化阈值后完成等待读取的请求。光线和距离传感器可能只在数值变化时上报，稳定读数可以超过一秒。
- 窗口失去焦点、活动暂停或显示表面销毁时，停止监听并发送 `M clear`。重连后不会重放旧样本，显示主机会重新发送采样需求。`M off` 会撤销当前 Windows 会话后续的访问。已枚举的接口仍可能出现在列表中。此协议不传输位置、硬件序列号或无线网络名称。

## 依据和限制

**在 Mobile 上观察到的行为。** SensorService 和应用通过传感器类型 GUID 查询接口。方向客户端在启动前等待一次异步完成。读取使用重叠 I/O。通过 Windows 公开的序列化辅助函数和合成字段核对了集合布局。仅实现已验证的查询，未知控制码返回失败。

**单位。** 转换参考 [Android 传感器定义](https://source.android.com/docs/core/interaction/sensors/sensor-types)和 [Windows 传感器模型](https://learn.microsoft.com/en-us/windows-hardware/drivers/sensors/)。手机正面朝上静置时，Windows 的 Z 轴读数约为 −1 g。角速度单位为度每秒。气压由百帕换成[巴](https://learn.microsoft.com/en-us/windows-hardware/drivers/sensors/barometer-sensor-data-fields)。距离单位为毫米，另有靠近标记。由旋转矢量得到[四元数的 W、X、Y、Z 分量](https://learn.microsoft.com/en-us/windows-hardware/drivers/sensors/device-orientation-sensor-data-fields)。有旋转请求时，还可能启用磁力计以获取[精度等级](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/sensorsdef/ne-sensorsdef-magnetometer_accuracy)。

**指南针。** 在受测镜像上，缺少磁偏角字段时 Compass 无法返回磁北读数。传感器共享不请求定位。按 [Windows 的回退规则](https://learn.microsoft.com/en-us/uwp/api/windows.devices.sensors.compassreading.headingtruenorth)提供零磁偏角。因此，应用查询真北时可能得到磁北方向。

## 复现 Windows 端测试

通过 `kernel/scripts/vm.sh` 和 `kernel/tests/build.sh` 准备独立且空闲的测试盘。保持与上述脚本相同的 `SERIAL`、`DIR` 和 `WINROOT`。同一块盘上不能同时运行两个 Windows 会话。

```sh
python3 kernel/tests/motion.py | adb -s "$SERIAL" shell -T sh
```

测试通过 `POCKETNT_INPUT` 送入合成数据。预期输出为 `motion sensor ok` 和 `motion I/O ok`。覆盖独立句柄与阈值、样本单位、过期读数、正负等价四元数、取消与撤销共享。运行测试无需 Android 传感器，也无需启动 Windows 桌面。
