# RaspberryDanceCube

自制 6 键音游机：光电传感器按键、大屏显示、Debian 13 主机。

## 组成

| 部分 | 目录 | 状态 |
|---|---|---|
| Pico 按键固件：LG-JT02 → USB 键盘 | [`firmware/`](firmware/) | ✅ v0.1.0 测试版 |
| 游戏本体（Godot 4）：JSON 谱面、MP3 音乐、判定、长按 | `game/` | 计划中 |
| 在线更新程序：GitHub Releases、校验、回滚、固件自动刷写 | `updater/` | 计划中 |
| Debian 13 系统配置：开机直接进游戏、只读系统 | `system/` | 计划中 |
| Windows 10 测试部署：免安装压缩包，前期在普通电脑上测试 | `system/windows/` | 计划中 |
| 文档 | [`docs/`](docs/) | 进行中 |

## 硬件

- 6 × LG-JT02 光电传感器（开集电极输出，挡住光路时输出高电平）
- Raspberry Pi Pico H（RP2040），通过 USB 接主机，同时由 USB 供电
- 主机：x86 迷你主机，正式环境运行 Debian 13；前期测试可以用 Windows 10 电脑
- 显示器、外框和按键结构，用排插供电

## 文档

- [刷写 Pico 固件](docs/flashing.md)
- [接线说明](docs/wiring.md)

## 固件开发

```sh
# 单元测试（在电脑上运行，不需要 Pico）
cc -std=c11 -Wall -Wextra -Ifirmware/src firmware/test/test_keys.c firmware/src/keys.c -o test_keys && ./test_keys

# 编译（需要 arm-none-eabi-gcc、cmake 和 Pico SDK 2.1.1）
cmake -S firmware -B build -DPICO_SDK_PATH=/path/to/pico-sdk
cmake --build build -j
```

发布新固件的步骤：修改 `firmware/VERSION`，添加 `firmware/release-notes/<版本号>.md`，然后推送 `fw-v<版本号>` 标签，再发布 Release。0.x 版本作为预发布版本发布。（GitHub Actions 自动编译暂未启用。）
