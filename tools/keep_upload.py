# -*- coding: utf-8 -*-
"""
Дополнительные цели сборки:

  pio run -e <env> -t upload_keep   — прошивка БЕЗ полного стирания flash:
                                      пользовательский регион (журнал критических
                                      данных + сектор настроек) сохраняется.
                                      Границу региона защищает линкер
                                      (board_upload.maximum_size).
  pio run -e <env> -t journal_dump  — показать журнал критических данных
                                      (V006: 0x0800F000).
  pio run -e <env> -t settings_dump — показать сектор настроек с ping-pong
                                      страницами (V006: 0x0800EC00).

Обычная цель `upload` тоже не стирает регион (wlink flash без -e стирает
только записываемые страницы), но upload_keep дополнительно печатает
первую запись журнала ПОСЛЕ прошивки — визуальный контроль, что данные
пережили заливку.
"""

import os

Import("env")

pkg_dir = env.PioPlatform().get_package_dir("tool-wlink") or ""
wlink = os.path.join(pkg_dir, "wlink.exe" if os.name == "nt" else "wlink")

firmware_elf = os.path.join(env.subst("$BUILD_DIR"), "firmware.elf")

# Адреса зависят от кристалла: V006 (62К) — журнал 0x0800F000 / настройки
# 0x0800EC00; V005D6U6 (32К) — 0x08007C00 / 0x08007800. Берутся из секции
# окружения (custom_journal_addr / custom_settings_addr).
USER_REGION_ADDR = int(env.GetProjectOption("custom_journal_addr", "0x0800F000"), 0)
SETTINGS_ADDR = int(env.GetProjectOption("custom_settings_addr", "0x0800EC00"), 0)
USER_REGION_SIZE = 1024

env.AddPlatformTarget(
    "upload_keep",
    firmware_elf,
    [
        env.VerboseAction('"%s" flash "%s"' % (wlink, firmware_elf),
                          "Flashing (user flash region preserved)"),
        env.VerboseAction('"%s" dump 0x%08X %d' % (wlink, USER_REGION_ADDR, 64),
                          "Journal first record after flash (magic must be CRIT)"),
    ],
    "Upload WITHOUT erasing user flash region (settings/counters)",
)

env.AddPlatformTarget(
    "journal_dump",
    None,
    [
        env.VerboseAction('"%s" dump 0x%08X %d' % (wlink, USER_REGION_ADDR, USER_REGION_SIZE),
                          "User region dump (critical data journal)"),
    ],
    "Dump critical-data journal page",
)

env.AddPlatformTarget(
    "settings_dump",
    None,
    [
        env.VerboseAction('"%s" dump 0x%08X %d' % (wlink, SETTINGS_ADDR, USER_REGION_SIZE),
                          "Settings sector dump (ping-pong pages A/B, magic MSET)"),
    ],
    "Dump settings sector (ping-pong pages)",
)

# Примечание: подмена Upload для env *_keep сделана в platformio.ini
# (upload_protocol = custom + upload_command) — надёжнее, чем Replace здесь:
# pre-скрипты выполняются ДО построения цели upload платформой, и её
# env.Replace(UPLOADCMD=...) затирал бы нашу подмену.
