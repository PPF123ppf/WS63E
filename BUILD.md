# WS63E 固件编译指南

## 环境

- **SDK**: WSL Ubuntu, 在 `/home/ppf/ws63_workspace/near_link_sdk/`
- **工具链**: `device/soc/hisilicon/ws63v100/sdk/tools/bin/compiler/riscv/cc_riscv32_musl_100/cc_riscv32_musl_fp/bin/`
- **烧录工具**: Windows `C:\Program Files\HiSpark Studio\tools\BurnToolCmd\BurnToolCmd.exe`

## SDK 位置

- **Windows 压缩包**: `WS63E/sdk/oh_sdk_20241022.tar.gz`（不解压，只备份）
- **WSL 解压位置**: `/home/ppf/ws63_workspace/near_link_sdk/`（编译环境）

## 源码位置

所有源代码在 **Windows** `WS63E/smart_lighting/` 目录。`build.py` 前复制到 WSL SDK。

### 源文件

| 文件 | 功能 |
|------|------|
| `smart_lighting_main.c` | 主程序（换文件切换 Server/Client） |
| `sk6805.c` / `sk6805.h` | SK6805 LED 驱动（GPIO5, GRB协议） |
| `fall_detect/sle_fall_server.c/h` | SLE Server 端（ssaps_* API） |
| `fall_alarm/sle_fall_client.c/h` | SLE Client 端（ssapc_* API） |
| `fall_alarm/fall_alarm_main.c` | Client 主逻辑（LED 红蓝爆闪+蜂鸣器） |

## 编译步骤

### 1. 选择目标固件

修改 `smart_lighting/CMakeLists.txt`，取消对应注释：

**Client（SLE 扫描 + 红蓝爆闪）**：
```cmake
if(DEFINED CONFIG_SAMPLE_SUPPORT_SMART_LIGHTING)
    set(SOURCES "${SOURCES}"
        "${CMAKE_CURRENT_SOURCE_DIR}/sk6805.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/fall_alarm/sle_fall_client.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/fall_alarm/fall_alarm_main.c"
        PARENT_SCOPE)
endif()
```

**Server（雷达+WiFi+SLE广播）** — ⚠️ 当前 ssaps_* 导致 ROM 异常未解决：
```cmake
if(DEFINED CONFIG_SAMPLE_SUPPORT_SMART_LIGHTING)
    set(SOURCES "${SOURCES}"
        "${CMAKE_CURRENT_SOURCE_DIR}/sk6805.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/fall_detect/sle_fall_server.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/fall_detect/fall_detect_main.c"
        PARENT_SCOPE)
endif()
```

### 2. 复制到 WSL 并编译

```bash
wsl.exe -e bash -c '
SDK=/home/ppf/ws63_workspace/near_link_sdk/device/soc/hisilicon/ws63v100/sdk
cp /mnt/c/Users/ppf/Desktop/WS63E/smart_lighting/*.c $SDK/application/samples/peripheral/smart_lighting/
cp /mnt/c/Users/ppf/Desktop/WS63E/smart_lighting/*.h $SDK/application/samples/peripheral/smart_lighting/
cp -r /mnt/c/Users/ppf/Desktop/WS63E/smart_lighting/fall_detect $SDK/application/samples/peripheral/smart_lighting/
cp -r /mnt/c/Users/ppf/Desktop/WS63E/smart_lighting/fall_alarm $SDK/application/samples/peripheral/smart_lighting/
cp /mnt/c/Users/ppf/Desktop/WS63E/smart_lighting/CMakeLists.txt $SDK/application/samples/peripheral/smart_lighting/
cd $SDK && python3 build.py -c ws63-liteos-app 2>&1 | grep -v SyntaxWarning | tail -3
'
```

### 3. 生成烧录文件

`build.py -c` 成功后会输出 `packet success!`，fwkg 在：
```
$SDK/output/ws63/fwpkg/ws63-liteos-app/ws63-liteos-app_all.fwpkg
```

复制到 Windows：
```bash
cp $SDK/output/ws63/fwpkg/ws63-liteos-app/ws63-liteos-app_all.fwpkg /mnt/c/Users/ppf/Desktop/WS63E/firmware/ws63-liteos-app_fall_alarm_client.fwpkg
```

## 烧录

### 命令行

```bash
"C:\Program Files\HiSpark Studio\tools\BurnToolCmd\BurnToolCmd.exe" --burn -n ws63 -m serial COM3 921600 0 0 -f "C:\Users\ppf\Desktop\WS63E\firmware\ws63-liteos-app_fall_alarm_client.fwpkg" -p "C:\Users\ppf\Desktop\WS63E\firmware\flashboot_sign.bin"
```

- **COM3** 或 **COM6**（两板分别插）
- **波特率**：921600（不稳定时用 460800）
- **BOOT 模式**：按住 BOOT → 按 RESET → 松 BOOT

## SDK 初始化流程（首次 / SDK 损坏时）

### 1. 全新解压

```bash
cd /home/ppf/ws63_workspace
rm -rf near_link_sdk
tar -xzf /mnt/c/Users/ppf/Desktop/WS63E/sdk/oh_sdk_20241022.tar.gz
```

### 2. 复制头文件

```bash
SDK=/home/ppf/ws63_workspace/near_link_sdk/device/soc/hisilicon/ws63v100/sdk
mkdir -p $SDK/include/middleware/services/bts/sle
cp /mnt/c/Users/ppf/Desktop/WS63E/sdk_headers/radar/*.h $SDK/include/middleware/services/radar/
cp /mnt/c/Users/ppf/Desktop/WS63E/sdk_headers/sle/*.h $SDK/include/middleware/services/bts/sle/
```

### 3. 配置编译环境

```bash
# CMakeLists 添加 smart_lighting 目录
sed -i "/^set(SOURCES.*PARENT_SCOPE/i if(DEFINED CONFIG_SAMPLE_SUPPORT_SMART_LIGHTING)\\n    add_subdirectory_if_exist(smart_lighting)\\nendif()\\n" $SDK/application/samples/peripheral/CMakeLists.txt

# 修改 config 启用外设 sample
CFG=$SDK/build/config/target_config/ws63/menuconfig/acore/ws63_liteos_app.config
sed -i "s/# CONFIG_ENABLE_PERIPHERAL_SAMPLE is not set/CONFIG_ENABLE_PERIPHERAL_SAMPLE=y/" $CFG
echo "CONFIG_SAMPLE_SUPPORT_SMART_LIGHTING=y" >> $CFG

# 缺失的 hal_iothardware.a 依赖
TOOL=$SDK/tools/bin/compiler/riscv/cc_riscv32_musl_100/cc_riscv32_musl_fp/bin
mkdir -p $SDK/interim_binary/ws63/libs/ohos/ws63-liteos-app
cd /tmp && touch d.c && $TOOL/riscv32-linux-musl-gcc -c d.c -o d.o && $TOOL/riscv32-linux-musl-ar rcs libhal_iothardware.a d.o && cp libhal_iothardware.a $SDK/interim_binary/ws63/libs/ohos/ws63-liteos-app/

# pm_porting.c 雷达调用保护
PM=$SDK/drivers/chips/ws63/porting/pm/pm_porting.c
grep -q "radar_service_sub_6g" $PM || sed -i "/#include.*radar_service/i#ifdef CONFIG_RADAR_SERVICE\n#include \"radar_service_sub_6g.h\"\n#endif" $PM
```

### 4. 编译

```bash
cd $SDK && python3 build.py -c ws63-liteos-app 2>&1 | grep -v SyntaxWarning | tail -3
```

## 已知问题

| 问题 | 原因 | 状态 |
|------|------|------|
| Server 固件 `ROM|exception:1` | `sle_fall_server.c` 使用 `ssaps_*` API，与 SDK 不兼容 | ❌ 未解决 |
| Client 固件正常 | 使用 `ssapc_*`（Client API），兼容 | ✅ |
| 灯控 Demo 正常 | 无 SLE，仅有雷达+WiFi | ✅ |
| 串口 `[SYS INFO]` 刷屏 | 系统心跳日志，正常 | — |
