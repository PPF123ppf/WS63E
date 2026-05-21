# WS63E 星闪智能跌倒检测系统

基于 HiSilicon WS63E 的智能跌倒检测原型系统，利用 **60GHz 毫米波雷达** 进行人体存在感知，通过 **SLE（星闪低功耗）** 无线协议实现报警通知。

## 功能

| 模式 | 功能 | 状态 |
|------|------|:----:|
| **Server** (跌倒检测) | 雷达人体感知 + WiFi + SLE 广播报警 | ⚠️ ROM 异常未解决 |
| **Client** (跌倒报警) | SLE 扫描 + 发现报警后 SK6805 LED 红蓝爆闪 + 蜂鸣器 | ✅ 正常 |

## 项目结构

```
WS63E/
├── smart_lighting/              # 应用程序源码
│   ├── smart_lighting_main.c    # 主入口
│   ├── sk6805.c / sk6805.h      # SK6805 LED 驱动 (GPIO5, GRB 协议)
│   ├── fall_detect/             # Server: 雷达检测 + SLE Server
│   │   ├── fall_detect_main.c
│   │   └── sle_fall_server.c/h
│   └── fall_alarm/              # Client: SLE 扫描 + LED 报警
│       ├── fall_alarm_main.c
│       └── sle_fall_client.c/h
├── docs/                        # 硬件文档 (原理图、规格书)
├── BUILD.md                     # 编译烧录详细指南
├── 赛题要求.md                   # 竞赛题目说明
└── .gitignore
```

## 编译

编译依赖 WSL Ubuntu SDK 环境。详见 [BUILD.md](BUILD.md) 的一键编译步骤。

简要流程：

```bash
# 将 smart_lighting/ 复制到 WSL SDK 对应目录
# 在 WSL 中执行
python3 build.py -c ws63-liteos-app
# 输出文件: ws63-liteos-app_all.fwpkg
```

## 烧录

```bash
BurnToolCmd.exe --burn -n ws63 -m serial COM3 921600 0 0 \
  -f firmware/ws63-liteos-app_all.fwpkg \
  -p firmware/flashboot_sign.bin
```

BOOT 模式：按住 BOOT → 按 RESET → 松开 BOOT。

## 硬件

- 主控: HiSilicon WS63E (RISC-V, LiteOS)
- 雷达: 60GHz 毫米波人体存在传感器
- LED: SK6805 可寻址 RGB LED
- 通信: SLE (星闪低功耗) + WiFi
