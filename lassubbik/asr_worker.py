"""Отдельный процесс: автосубтитры на видеокарте (запускается с библиотекой onnxruntime-directml).

На входе (stdin) — JSON со списком клипов, на выходе (stdout) строки: «P процент текст», в конце «R json» или «E ошибка».
"""
import json
import sys


def main() -> int:
    out = sys.stdout
    try:
        out.reconfigure(encoding="utf-8")
        clips = [tuple(c) for c in json.loads(sys.stdin.buffer.read().decode("utf-8"))]
        import onnxruntime as ort
        if "DmlExecutionProvider" not in ort.get_available_providers():
            raise RuntimeError("no DirectML provider in this onnxruntime")
        from lassubbik.asr import transcribe

        def report(percent: int, text: str = "") -> None:
            out.write(f"P {int(percent)} {text}\n")
            out.flush()

        report.check = lambda: None
        cues = transcribe(report, clips, providers=["DmlExecutionProvider", "CPUExecutionProvider"])
        out.write("R " + json.dumps(cues, ensure_ascii=False) + "\n")
        out.flush()
        return 0
    except Exception as exc:  # noqa: BLE001
        out.write("E " + f"{type(exc).__name__}: {exc}".replace("\n", " ")[:900] + "\n")
        out.flush()
        return 3


if __name__ == "__main__":
    sys.exit(main())
