"""Сверяет серии EVAC построчно, исключая время работы процессора."""

import csv
import sys
from itertools import zip_longest


def compare(reference, actual):
    expected, observed = csv.DictReader(reference), csv.DictReader(actual)
    fields = expected.fieldnames
    if not fields or observed.fieldnames != fields or len(fields) != len(set(fields)):
        raise SystemExit("Проверьте заголовки таблиц.")
    keys = [field for field in fields if field not in {"cpu_time_ms", "search_cpu_ms"}]
    count = 0
    for count, (a, b) in enumerate(zip_longest(expected, observed), start=1):
        if a is None or b is None:
            raise SystemExit(f"Число прогонов различается, первая разница в записи {count}.")
        if any(None in row or None in row.values() for row in (a, b)):
            raise SystemExit(f"Неверное число полей в записи {count}.")
        for key in keys:
            if a[key] != b[key]:
                raise SystemExit(f"Прогон {count}, поле {key}. Ожидалось {a[key]!r}, получено {b[key]!r}.")
    if not count:
        raise SystemExit("В таблицах нет прогонов.")
    print(f"Проверено прогонов — {count}. Во всех {len(keys)} полях значения совпали.")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("python3 scripts/compare_runs.py reference.csv runs.csv")
    with open(sys.argv[1], newline="", encoding="utf-8") as reference, open(
        sys.argv[2], newline="", encoding="utf-8"
    ) as actual:
        compare(reference, actual)
