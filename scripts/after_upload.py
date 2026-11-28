"""USB 烧录后清掉 otadata 分区。

背景：IDF 的 otadata 分区是**追加写**的日志。PlatformIO 烧录时会在 0xe000 写一份
boot_app0.bin，但 Web OTA 写过的条目排在它**后面**（0xf000、0x1000…），bootloader
取最后一条有效记录 —— 于是"USB 刚烧进去的 app0（出厂固件）"不生效，设备还在跑上次
OTA 写进去的旧固件。

清空 otadata 后，bootloader 没有启动分区记录，会按 IDF 的约定启动 **factory 应用**
（本项目的 app0），也就是刚用 USB 烧进去的那份 —— 行为确定、可预期。

只擦 otadata 这 8KB 分区，NVS（WiFi 凭据、设置项）在 0x9000，不受影响。
"""

Import("env")

mcu = env.BoardConfig().get("build.mcu", "esp32c3")

# 注意：这里用 env["UPLOADCMD"] 取原始模板（不要 env.subst 展开），
# 否则 $UPLOAD_PORT 会在选择端口之前就被冻住。
erase_otadata = (
    '"$PYTHONEXE" "$OBJCOPY" --chip %s --port "$UPLOAD_PORT" '
    "--before default_reset --after hard_reset erase_region 0xe000 0x2000" % mcu
)

env.Replace(UPLOADCMD=env["UPLOADCMD"] + " && " + erase_otadata)
