"""Отдельный процесс: поиск вшитых субтитров на видеокарте (onnxruntime для CUDA или DirectML первым в пути поиска).

Аргумент — "cuda" или "dml". На входе (stdin) JSON {"jobs", "region"}, на выходе строки «P процент текст»,
в конце «R json» или «E ошибка».
"""
import json
import sys


def main() -> int:
    out = sys.stdout
    try:
        out.reconfigure(encoding="utf-8")
        kind = sys.argv[1]
        task = json.loads(sys.stdin.buffer.read().decode("utf-8"))
        if kind == "cuda":
            from lassubbik.lama_worker import cuda_libraries
            cuda_libraries()
            # размер строк текста каждый раз другой: подбирать лучший способ свёртки под каждый — дольше самой работы
            providers = [("CUDAExecutionProvider", {"cudnn_conv_algo_search": "HEURISTIC"}), "CPUExecutionProvider"]
            first = "CUDAExecutionProvider"
        elif kind == "cpu":                       # для проверок
            providers, first = ["CPUExecutionProvider"], "CPUExecutionProvider"
        else:
            providers = ["DmlExecutionProvider", "CPUExecutionProvider"]
            first = "DmlExecutionProvider"
        from lassubbik import ocr
        ocr.PROVIDERS[:] = providers
        ocr.FIRST = first

        def report(percent: int, text: str = "") -> None:
            out.write(f"P {int(percent)} {text}\n")
            out.flush()

        report.check = lambda: None
        items = ocr.find_all(report, [tuple(j) for j in task["jobs"]], task["region"])
        out.write("R " + json.dumps(items, ensure_ascii=False) + "\n")
        out.flush()
        return 0
    except Exception as exc:  # noqa: BLE001
        out.write("E " + f"{type(exc).__name__}: {exc}".replace("\n", " ")[:900] + "\n")
        out.flush()
        return 3


if __name__ == "__main__":
    sys.exit(main())
