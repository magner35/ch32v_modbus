# Сохранение настроек во flash (закрытие задачи 1 из WORKLOG)

## Context

`settingsSaveFlash()/settingsLoadFlash()` — заглушки (src/settings.c:208-218): всё, что записано по Modbus, живёт до ресета. Каркас уже есть в самом репо: `settings_flash_t` (magic "MSET"/version/seq/crc32, src/settings.h:281-288), путь загрузки подключён (`meterInit()` → `settingsLoadFlash()`, иначе заводские — src/settings.c:48), точка сохранения размечена TODO в диспетчере (src/modbus_control.c:135). WORKLOG предписывает «ping-pong двух страниц по образцу журнала». В образ включаем и таблицы линеаризации LPF/LPV — комментарий в meterInit прямо говорит, что они «заменяются данными из flash, когда таблицы войдут в сохраняемый образ» (src/settings.c:53-54).

## Раскладка flash (единая для обоих чипов)

На обоих чипах отдаём настройкам **один 1К-сектор непосредственно под сектором журнала**; внутри — две 256-байтные страницы A/B (ping-pong), 512 Б запаса:

| | V006 (62К) | V005D6 (32К) |
|---|---|---|
| журнал (не трогаем) | 0x0800F000 | 0x08007C00 |
| **сектор настроек (новый)** | **0x0800EC00** | **0x08007800** |
| страницы A / B | 0xEC00 / 0xED00 | 0x7800 / 0x7900 |
| лимит прошивки (`maximum_size`) | 61440 → **59392** (0xE800) | 31744 → **29696** (0x7400) |

Прошивка сейчас ~19К — запас остаётся большим. Адреса по `#if defined(CH32V005D6)` — как CRIT_PAGE в src/eeprom.c:14-18.

Размер образа: заголовок 12 + `settings_t` ~60 + LPF/LPV 80 + count 1 ≈ 156 Б < 256 — static assert.

## Изменения по файлам

1. **src/eeprom.h / eeprom.c** — обобщить примитивы без смены поведения журнала:
   - `flash_erase_page()` → `flash_page_erase(uint32_t addr)` (стирание ОДНОЙ 256-байтной страницы: Unlock/Unlock_Fast + FLASH_ErasePage_Fast + Lock), журнальное стирание сектора — 4 вызова в цикле, как сейчас;
   - `flash_program_record()` → `flash_page_program(uint32_t addr, const void *data, uint32_t len)` (BufReset + BufLoad словами, добивка 0xFFFFFFFF, ProgramPage_Fast; len ≤ 256 — assert);
   - экспортировать `crc32()` (сейчас static, src/eeprom.c:53) через eeprom.h.
   Управление IRQ остаётся на вызывающих (стиль critical_save).

2. **src/settings.h** — `SETTINGS_VERSION` → 2; payload расширить: `settings_t settings; float lpf[LPOINTS]; float lpv[LPOINTS]; uint8_t lpoints_count;` + добивка; `extern volatile uint8_t settings_debug;` (биты: 0=валидный образ найден при старте, 1=образ загружен, 2=сохранение легло, 3=сохранение НЕ легло, 4=страница стёрта перед записью).

3. **src/settings.c** — реализация:
   - адреса страниц A/B по дефайну чипа; `static uint16_t settings_seq; static uint8_t settings_page;` (страница свежей записи);
   - `settingsLoadFlash()`: обе страницы → валид (magic/version=2/crc) → выбор с максимальным seq → копия payload в `g_settings`, lpoint-массивы, `lpoints_count` (без повторного вызова settingsLpoints — он перегонит таблицы; вызвать, как сейчас, единообразно); false если ни одной валидной;
   - `settingsSaveFlash()`: target = страница, НЕ содержащая свежую запись; если target не пуста (первое слово ≠ 0xFFFFFFFF) — стереть; сборка записи (seq+1), `__disable_irq()` → program → read-back проверка (magic/crc по flash) → `__enable_irq()`; ~4-5 мс блокировки — допустимо: вызов из диспетчера между транзакциями Modbus, мастер ждёт ответ;
   - `meterInit()`: переносить фабричные lpoints только если `settingsLoadFlash()` вернула false (сейчас фабричные копируются безусловно и затирали бы загруженные).

4. **src/modbus_control.c** — три hook'а (паттерн уже есть: мгновенный `critical_save` в reset-командах):
   - `HCTRL_SYSTEM_WRITE` (вместо TODO :135) — `settingsSaveFlash();`;
   - `HCTRL_METER_WRITE` (после `settingsLpoints()`) — `settingsSaveFlash();` (LPF/LPV + группа METER);
   - `HCTRL_DEFAULT` — `settingsSaveFlash();` после загрузки заводских (иначе «возврат заводских» не переживает ресет).
   Комментарий про «RS-485 применяется после перезагрузки» сохраняется.

5. **src/meter.c** — `inputRegisters[IREG_DEBUG4] = settings_debug;` (рядом с :232-235). Регистр уже существует в карте — **число строк .mbp не меняется, шаблоны не трогаем**.

6. **platformio.ini** — `maximum_size`: 61440→59392 в `[ch32v006_common]`, 31744→29696 в `[env:ch32v005d6u6]`; в V005 env добавить `custom_settings_addr = 0x08007800`.

7. **tools/keep_upload.py** — `SETTINGS_ADDR = custom_settings_addr` (default 0x0800EC00) + цель `settings_dump` (дамп 1К сектора) + уточнить docstring.

8. **WORKLOG.md / README.md** — задача 1 закрыта (список перенумеровать), в README раздел про flash-раскладку и `settings_dump`.

## Не делаем

- Новых IREG/HREG нет — карта регистров и .mbp-шаблоны не меняются.
- Регистровый «командный save» не нужен: сохранение мгновенное по каждой команде записи (без debounce).
- П параметров RS-485 в текущей сессии не применяем (как и сейчас) — только после ресета.

## Verification

1. Сборка обоих env: `pio run -e ch32v006f8u6` и `-e ch32v005d6u6`; проверить, что размер прошивки < 59392/29696 и static asserts прошли.
2. На железе (пользователь, плата V006): `pio run -e ch32v006f8u6 -t upload_keep` → записать настройки через Modbus Poll (SYSTEM_WRITE) → `wlink dump 0x0800EC00 64` — магия "MSET", seq; `pio run -e <env> -t settings_dump`.
3. Цикл питания: записать настройки → отключить питание → включить → чтение holding-регистров показывает записанные значения; IREG_DEBUG4 бит0/1 установлены.
4. HCTRL_DEFAULT → ресет → заводские значения в регистрах.
5. Аварийное сохранение не деградировало: критический журнал по прежнему на 0x0800F000, `upload_keep` печатает "CRIT".