# WS63E 星闪跌倒检测系统

基于两块 HiSilicon WS63E 开发板，通过 **SLE（星闪低功耗）** 实现跌倒检测与报警的端到端原型系统。

## 系统架构

```
┌─ Board A (检测端) ──────────────────────┐
│  60GHz 雷达 → 跌倒检测算法 → SLE Server  │
│  广播名 "fall_detect"                    │
└──────────────┬──────────────────────────┘
               │ SLE (星闪)
               ▼
┌─ Board B (报警端) ───────────────────────┐
│  SLE Client → 收到报警 → LED 红蓝爆闪     │
│                         + 蜂鸣器 PWM 响铃 │
└──────────────────────────────────────────┘
```

## 源码结构

```
smart_lighting/
├── smart_lighting_main.c          # 入口（当前为 Server 固件）
├── CMakeLists.txt                 # 当前编译 Server 目标
├── sk6805.c / sk6805.h            # SK6805 RGB LED 驱动 (GPIO5, GRB协议)
│
├── fall_detect/                   # Server — 检测端 (Board A)
│   ├── fall_detect_main.c         #  主任务: 雷达配置 + 跌倒检测算法
│   └── sle_fall_server.c/h        #  SLE Server: ssaps 服务 + 广播 + 通知
│
└── fall_alarm/                    # Client — 报警端 (Board B)
    ├── fall_alarm_main.c          #  主任务: LED 爆闪 + PWM 蜂鸣器 (GPIO9)
    └── sle_fall_client.c/h        #  SLE Client: 扫描 → 连接 → 接收通知
```

## 跌倒检测算法

基于 Sub-6G 雷达原始 I/Q 数据的时域分析：

1. **雷达原始数据** — 20 个距离门 × (I + Q) = 40 个 int16 值，通过 ISR 回调获取
2. **能量质心** — 每帧计算各距离门能量和人体位置质心
3. **帧间运动量** — 当前帧与上一帧的 I/Q 差值和，检测突发运动
4. **跌倒判定** — 高运动量 + 质心骤降（快速下坠）+ 坠后静止 → 触发报警
5. **双缓冲设计** — ISR 写 `g_frame_data`，主循环读取，无锁竞争

检出后通过 SLE 推送 `"FALL_DETECTED"` 通知到报警端。

## SLE 通信

| 角色 | 协议 | UUID | 广播名 |
|------|------|------|--------|
| Server (检测端) | SSAPS (Server) | Service 0x2222 / Property 0x2323 | `fall_detect` |
| Client (报警端) | SSAPC (Client) | 扫描发现 → 连接 → 订阅通知 | — |

## 报警执行 (Board B)

- **SK6805 LED**：警式红蓝爆闪（8 组快速交替 → 4 次慢速红闪）
- **蜂鸣器**：PWM 驱动 (GPIO9, 20kHz, 50% 占空比)
- 自动循环等待下一次报警

## 当前状态

| 组件 | 状态 |
|------|:----:|
| Server 固件 (fall_detect) | 正在编译调试 |
| Client 固件 (fall_alarm) | 代码完成，CMakeLists 未包含 |
| 雷达 I/Q 数据采集 | ✅ |
| 跌倒检测算法 | 阈值需实际数据调参 |
| SLE 通知推送 | ✅ |

## 编译烧录

详见 [BUILD.md](BUILD.md)。
