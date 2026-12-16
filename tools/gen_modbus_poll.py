#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Генератор файлов конфигурации Modbus Poll (.mbp) из карты регистров
src/modbus_registers.h: два отдельных файла —

  modbuspoll_ireg.mbp   — input-регистры  (enum IREG_*, функция 04)
  modbuspoll_hreg.mbp   — holding-регистры (enum HREG_*, функция 03)

Формат .mbp (реверс рабочих файлов):
  [0..571]   заголовок; int32 @ +8 = код функции, @ +16 = число строк,
             @ +28 = адрес подчинённого (наследуем из шаблона)
  [572..]    строки: FF FE FF <len> <имя UTF-16LE, len символов>
             <паддинг 4 Б> <тело N Б>
             ДВА варианта строки, Modbus Poll читает оба (и сам так
             сохраняет вперемешку):
               паддинг AA AA AA AA → тело 140 Б (новые версии: шрифт,
                                      высота, цвета строки)
               паддинг 55 55 55 55 → тело 48 Б  (старые версии)
             Генератор повторяет формат ПЕРВОЙ строки шаблона.
  [хвост]    блоки масштабов — копируются из шаблона без изменений
             (размер хвоста от числа строк не зависит — проверено на
             шаблонах с 36 и 55 строками)

Логика строк повторяет поведение прошивки: значение записывается хелпером
по индексу enum и занимает 2 регистра для FLOAT/UL/TIME/U32 (вторая строка
без имени), 1 регистр для U16/ENUM/BOOL. Dummy-слоты PREV_LONG_MEMBER
поглощаются вторым словом предыдущего значения.

Шаблоны:
  tools/modbuspoll_template.mbp      — input, функция 04 (старый формат)
  tools/modbuspoll_template_hreg.mbp — holding, функция 03 (сохранён
                                       рабочим Modbus Poll; если версия
                                       формата сменится — пересохранить)

Запуск: вручную `python tools/gen_modbus_poll.py`
        или автоматически после сборки (extra_scripts = post:...).
"""

import os
import re
import struct
import sys

HEADER_SIZE = 572

# (префикс enum, шаблон, имя файла, код функции Modbus: 04 input / 03 holding)
TARGETS = (
    ("IREG", "modbuspoll_template.mbp", "modbuspoll_ireg.mbp", 4),
    ("HREG", "modbuspoll_template_hreg.mbp", "modbuspoll_hreg.mbp", 3),
)

# формат строки по паддингу, следующему за именем
ROW_VARIANTS = {
    b"\xaa\xaa\xaa\xaa": 140,  # новые версии Modbus Poll
    b"\x55\x55\x55\x55": 48,   # старые версии
}


def _paths_from(project_dir):
    here = os.path.join(project_dir, "tools")
    # карту могли держать в src/ или lib/Modbus/
    regs = next(p for p in (
        os.path.join(project_dir, "src", "modbus_registers.h"),
        os.path.join(project_dir, "lib", "Modbus", "modbus_registers.h"),
    ) if os.path.exists(p))
    return {"TEMPLATE_DIR": here, "REGS_H": regs, "OUT_DIR": project_dir}


def parse_reg_enum(path, prefix):
    """Список (имя, слот) из enum'а <prefix>_* и полное число слотов
    (= <prefix>_LASTREGISTER). Dummy-слоты PREV_LONG_MEMBER — вторые
    слова двухрегистровых значений — имён не получают."""
    src = open(path, encoding="utf-8", errors="replace").read()

    # enum, содержащий <prefix>_LASTREGISTER
    enums = re.findall(r"enum\s*\{(.*?)\};", src, re.S)
    body = next(e for e in enums if prefix + "_LASTREGISTER" in e)

    members = []
    counter = 0
    for raw in body.splitlines():
        line = raw.strip()
        m_prev = re.match(r"PREV_LONG_MEMBER\(\s*(\w+)\s*\)", line)
        m_plain = re.match(r"(%s_\w+)\s*," % prefix, line)
        if not (m_prev or m_plain):
            continue
        if m_prev:
            name = m_prev.group(1)
            if "LASTREGISTER" in name:
                counter += 2
                continue
            counter += 1  # dummy-слот: второе слово предыдущего значения
            value_slot = counter
            counter += 1
        else:
            name = m_plain.group(1)
            if "LASTREGISTER" in name:
                break
            value_slot = counter
            counter += 1
        members.append((name, value_slot))
    return members, counter  # counter == <prefix>_LASTREGISTER


def row_names(members, total_slots, prefix):
    """Слоты 0..total-1 → имя или '' (второе слово/сиротский dummy).
    Имя = идентификатор enum без префикса (IREG_ESTATUS → ESTATUS)."""
    names = {}
    for name, slot in members:
        base = name[len(prefix) + 1:]
        if slot in names:
            print("gen_mbp: ВНИМАНИЕ, коллизия слота %d (%s / %s) — "
                  "карта регистров кривая, см. PREV_LONG_MEMBER"
                  % (slot, names[slot], base), file=sys.stderr)
        names[slot] = base
    return [names.get(slot, "") for slot in range(total_slots)]


def walk_template_rows(tpl):
    """Пройти строки шаблона (формат определяется паддингом каждой строки).
    Возвращает (паддинг+тело первой строки, смещение конца строк)."""
    i = tpl.find(b"\xff\xfe\xff", HEADER_SIZE - 64)
    first = None
    while tpl[i:i + 3] == b"\xff\xfe\xff":
        ln = tpl[i + 3]
        if ln > 100:  # мусорный маркер внутри хвоста
            break
        p0 = i + 4 + ln * 2
        pad = tpl[p0:p0 + 4]
        body_len = ROW_VARIANTS.get(pad)
        if body_len is None:
            break
        if first is None:
            first = (pad, tpl[p0 + 4:p0 + 4 + body_len])
        i = p0 + 4 + body_len
    if first is None:
        raise ValueError("шаблон без строк")
    return first, i


def build_mbp(rows, func_code, template_path):
    tpl = open(template_path, "rb").read()
    (pad, body), rows_end = walk_template_rows(tpl)

    header = bytearray(tpl[:HEADER_SIZE])
    struct.pack_into("<i", header, 8, func_code)   # функция: 03/04
    struct.pack_into("<i", header, 16, len(rows))  # счётчик строк
    # остальное (включая @ +28 — адрес подчинённого) наследуем из шаблона

    out = bytearray(header)
    for name in rows:
        enc = name.encode("utf-16-le")
        assert len(name) < 256
        out += b"\xff\xfe\xff" + bytes([len(name)]) + enc + pad + body
    out += tpl[rows_end:]  # хвост шаблона без изменений
    return bytes(out)


def generate(paths):
    rc = 0
    for prefix, tpl_name, out_name, func_code in TARGETS:
        members, total = parse_reg_enum(paths["REGS_H"], prefix)
        rows = row_names(members, total, prefix)
        out_path = os.path.join(paths["OUT_DIR"], out_name)
        blob = build_mbp(rows, func_code,
                         os.path.join(paths["TEMPLATE_DIR"], tpl_name))
        open(out_path, "wb").write(blob)
        print("gen_mbp: %s — %d строк (%d регистров, функция %02d)"
              % (out_path, len(rows), total, func_code))
    return rc


try:
    _p = _paths_from(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
except NameError:
    _p = None  # под SCons (pio extra_scripts) __file__ не определён

if _p is not None:
    _CLI_PATHS = _p  # ручной запуск из репозитория

if "SCons.Script" in sys.modules:
    # запуск как post-скрипта PlatformIO (extra_scripts = post:...):
    # выполняется после завершения сборки; __file__ здесь не определён,
    # пути берём из окружения сборки
    Import("env")  # noqa: F821 — билтин SCons
    generate(_paths_from(env.subst("$PROJECT_DIR")))
else:
    sys.exit(generate(_CLI_PATHS) if _p is not None else
             sys.exit("запускай из дерева проекта"))
