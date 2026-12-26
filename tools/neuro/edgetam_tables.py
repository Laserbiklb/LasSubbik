"""Две таблицы EdgeTAM, которых нет в готовой сборке ONNX: src/neuro/formtables.h.

Запуск: python -I edgetam_tables.py <model.safetensors из yonigozlan/EdgeTAM-hf> <куда записать .h>
"""
import sys

from safetensors import safe_open


def rows(a):
    v = ["%.9g" % x for x in a.ravel()]
    v = [x if "." in x or "e" in x else x + "." for x in v]
    return ",\n".join("    " + ", ".join(x + "f" for x in v[i:i + 12]) for i in range(0, len(v), 12))


f = safe_open(sys.argv[1], "np")
first, when = f.get_tensor("no_memory_embedding"), f.get_tensor("memory_temporal_positional_encoding")
with open(sys.argv[2], "w", encoding="utf-8", newline="\n") as o:
    o.write("""#pragma once
// Две маленькие таблицы EdgeTAM (Apache 2.0, facebook/EdgeTAM), которых нет в готовой сборке ONNX. Вынуты tools/neuro/edgetam_tables.py.
namespace neuro {
// Прибавляется к первому кадру: помнить ещё нечего
inline constexpr float kNoMemory[256]{
""" + rows(first) + """};
// Насколько давно был кадр памяти: строка 0 — прошлый, 5 — шесть кадров назад, 6 — тот, с которого начали
inline constexpr float kWhen[7][64]{
""" + ",\n".join("    {\n" + rows(when[i]) + "}" for i in range(7)) + """};
}  // namespace neuro
""")
