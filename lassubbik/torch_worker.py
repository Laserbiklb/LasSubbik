"""Отдельный процесс с torch для CUDA первым в пути поиска: выполняет одну задачу и отдаёт результат.

Аргументы: модуль и функция (например lassubbik.sam_video track_video). На входе (stdin) — JSON-список аргументов,
на выходе строки «P процент текст», в конце «R json» или «E ошибка».
"""
import importlib
import json
import sys


def main() -> int:
    out = sys.stdout
    try:
        out.reconfigure(encoding="utf-8")
        module, name = sys.argv[1], sys.argv[2]
        if not module.startswith("lassubbik."):
            raise ValueError("unknown task")
        args = json.loads(sys.stdin.buffer.read().decode("utf-8"))
        import torch
        if not torch.cuda.is_available():
            raise RuntimeError(f"torch {torch.__version__} не видит видеокарту (CUDA {torch.version.cuda})")
        fn = getattr(importlib.import_module(module), name)

        def report(percent: int, text: str = "") -> None:
            out.write(f"P {int(percent)} {text}\n")
            out.flush()

        report.check = lambda: None
        result = fn(report, *args)
        out.write("R " + json.dumps(result, ensure_ascii=False) + "\n")
        out.flush()
        return 0
    except Exception as exc:  # noqa: BLE001
        out.write("E " + f"{type(exc).__name__}: {exc}".replace("\n", " ")[:900] + "\n")
        out.flush()
        return 3


if __name__ == "__main__":
    sys.exit(main())
