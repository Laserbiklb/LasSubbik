"""Перевод субтитров без интернета: нейросеть работает прямо на компьютере.

Нейросеть запускается программой llama.cpp (llama-server): она одна понимает все три модели, работает
на любой видеокарте через Vulkan (NVIDIA, AMD, Intel, встроенная) и на процессоре, если видеокарты нет.
Скачивается один раз (~40 МБ) в .runtime/tools/llama; модели — с Hugging Face, как остальные.

Модели (английский → русский):
  • Hy-MT2 1.8B (Tencent, 2026) — быстрая, идёт даже на ноутбуке; учитывает соседние реплики;
  • Hy-MT2 7B — та же, но заметно лучше; нужна видеокарта с памятью от ~6 ГБ;
  • TranslateGemma 4B (Google, 2026) — середина между ними; переводит каждую реплику отдельно.
"""
from __future__ import annotations

import json
import os
import shutil
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request
import zipfile

from .models import ModelSpec, _fetch_single
from .paths import APP_DIR, TOOLS_DIR

LLAMA_TAG = "b12939"
LLAMA_ZIP = f"llama-{LLAMA_TAG}-bin-win-vulkan-x64.zip"
LLAMA_URL = f"https://github.com/ggml-org/llama.cpp/releases/download/{LLAMA_TAG}/{LLAMA_ZIP}"
LLAMA_SIZE = 38_115_951
LLAMA_DIR = os.path.join(TOOLS_DIR, "llama")
LLAMA_MARK = os.path.join(LLAMA_DIR, "installed.txt")
LOG = os.path.join(APP_DIR, "lassubbik-translate.log")

HY_SMALL = ModelSpec("Перевод без интернета — Hy-MT2 1.8B", "hy-mt2-1.8b", "tencent/Hy-MT2-1.8B-GGUF",
                     (("Hy-MT2-1.8B-Q4_K_M.gguf", 1_133_080_448),))
HY_BIG = ModelSpec("Перевод без интернета — Hy-MT2 7B", "hy-mt2-7b", "tencent/Hy-MT2-7B-GGUF",
                   (("Hy-MT2-7B-Q4_K_M.gguf", 4_624_648_896),))
GEMMA = ModelSpec("Перевод без интернета — TranslateGemma 4B", "translategemma-4b", "mradermacher/translategemma-4b-it-GGUF",
                  (("translategemma-4b-it.Q4_K_M.gguf", 2_489_909_760),))

# ключ → (модель, название в списке, пояснение)
ENGINES = {
    "hy-small": (HY_SMALL, "Hy-MT2 1.8B", "быстрая, идёт даже на ноутбуке, учитывает соседние реплики"),
    "hy-big": (HY_BIG, "Hy-MT2 7B", "лучше всех, нужна видеокарта (память от 6 ГБ)"),
    "gemma": (GEMMA, "TranslateGemma 4B", "Google; середина по качеству и скорости"),
}
CONTEXT_BEFORE, CONTEXT_AFTER = 3, 1       # сколько соседних реплик видит Hy-MT2


def supported() -> bool:
    return sys.platform == "win32"


def runtime_ready() -> bool:
    return os.path.exists(LLAMA_MARK) and os.path.exists(server_exe())


def server_exe() -> str:
    return os.path.join(LLAMA_DIR, "llama-server.exe" if sys.platform == "win32" else "llama-server")


def recommended() -> str:
    """Какую модель советовать этому компьютеру: 7B — если есть видеокарта NVIDIA с памятью от 7 ГБ."""
    from . import hardware
    card = hardware.gpu_known()
    if card and card.get("total", 0) >= 7000:
        return "hy-big"
    return "hy-small"


def _log(text: str) -> None:
    try:
        with open(LOG, "a", encoding="utf-8") as f:
            f.write(f"{time.strftime('%Y-%m-%d %H:%M:%S')} {text}\n")
    except OSError:
        pass


def install_runtime(report) -> bool:
    """Фоновая задача: скачивает и распаковывает llama.cpp (Vulkan + процессор)."""
    os.makedirs(TOOLS_DIR, exist_ok=True)
    archive = os.path.join(TOOLS_DIR, LLAMA_ZIP)
    done = 0

    def progress(n: int, resumed: bool = False) -> None:
        nonlocal done
        done += n
        report(min(95, done * 95 // LLAMA_SIZE), f"Программа для нейросети · {done // 2**20} из {LLAMA_SIZE // 2**20} МБ")

    _fetch_single([LLAMA_URL], archive, progress, report.check)
    report(96, "Распаковка…")
    shutil.rmtree(LLAMA_DIR, ignore_errors=True)
    with zipfile.ZipFile(archive) as z:
        z.extractall(LLAMA_DIR)
    os.remove(archive)
    with open(LLAMA_MARK, "w", encoding="utf-8") as f:
        f.write(LLAMA_TAG)
    report(100, "Готово")
    return True


# ---------- сервер нейросети ----------
def _free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class Server:
    """llama-server на 127.0.0.1 — только для этой программы, наружу не виден. Закрывается вместе с переводом."""

    def __init__(self, model_path: str, gpu: bool = True) -> None:
        self.port = _free_port()
        self.gpu = gpu
        cmd = [server_exe(), "-m", model_path, "--host", "127.0.0.1", "--port", str(self.port), "-c", "4096",
               "--jinja", "--no-webui", "-ngl", "99" if gpu else "0"]
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        self.log = open(LOG, "a", encoding="utf-8", errors="replace")
        self.log.write(f"\n=== {time.strftime('%Y-%m-%d %H:%M:%S')} {' '.join(cmd)}\n")
        self.log.flush()
        self.proc = subprocess.Popen(cmd, stdout=self.log, stderr=subprocess.STDOUT, cwd=LLAMA_DIR, creationflags=flags)

    def wait(self, check, timeout: float = 300) -> bool:
        """Ждёт, пока модель загрузится. False — сервер упал (например, не завёлся на видеокарте)."""
        start = time.time()
        while time.time() - start < timeout:
            check()
            if self.proc.poll() is not None:
                return False
            try:
                with urllib.request.urlopen(f"http://127.0.0.1:{self.port}/health", timeout=3) as r:
                    if json.load(r).get("status") == "ok":
                        return True
            except (urllib.error.URLError, OSError, ValueError):
                pass
            time.sleep(0.4)
        return False

    def post(self, path: str, body: dict, timeout: float = 180) -> dict:
        req = urllib.request.Request(f"http://127.0.0.1:{self.port}{path}", json.dumps(body).encode("utf-8"),
                                     {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.load(r)

    def close(self) -> None:
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(5)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        self.log.close()


def start_server(report, model_path: str) -> Server:
    """Сначала на видеокарте; не вышло — на процессоре."""
    for gpu in (True, False):
        report(2, "Загружаю нейросеть на видеокарту…" if gpu else "Загружаю нейросеть (на процессоре)…")
        server = Server(model_path, gpu)
        try:
            if server.wait(report.check):
                return server
        except BaseException:
            server.close()
            raise
        server.close()
        _log(f"сервер не запустился (видеокарта: {gpu})")
    raise RuntimeError("Нейросеть не запустилась. Подробности — в файле lassubbik-translate.log рядом с программой.")


# ---------- запросы ----------
def hy_prompt(texts: list[str], i: int) -> str:
    """Hy-MT2: перевод реплики с учётом соседних (так она лучше понимает, кто кому что говорит)."""
    around = [t for t in texts[max(0, i - CONTEXT_BEFORE): i + 1 + CONTEXT_AFTER] if t.strip()]
    if len(around) <= 1:
        return ("Translate the following text into Russian. Note that you should only output the translated result "
                "without any additional explanation:\n\n" + texts[i])
    return ("[Background Information]\n" + "\n".join(around) + "\n\n"
            "Please translate the following text into Russian, taking the provided background information into "
            "consideration. Only output the translated result without any additional explanation.\n\n"
            "[Source Text]\n" + texts[i])


def gemma_prompt(text: str) -> str:
    """TranslateGemma: ровно тот текст, что строит её собственный шаблон (английский → русский)."""
    return ("<start_of_turn>user\nYou are a professional English (en) to Russian (ru) translator. Your goal is to "
            "accurately convey the meaning and nuances of the original English text while adhering to Russian grammar, "
            "vocabulary, and cultural sensitivities.\nProduce only the Russian translation, without any additional "
            "explanations or commentary. Please translate the following English text into Russian:\n\n\n"
            + text.strip() + "<end_of_turn>\n<start_of_turn>model\n")


def clean(answer: str, source: str) -> str:
    """Ответ нейросети: без кавычек вокруг, пояснений и лишних пустых строк. Строк — столько же, сколько в оригинале."""
    text = (answer or "").strip()
    for tag in ("[Source Text]", "[Translation]", "Перевод:", "Translation:"):
        if text.startswith(tag):
            text = text[len(tag):].strip()
    if len(text) >= 2 and text[0] in "\"«“" and text[-1] in "\"»”" and not (source.strip()[:1] in "\"«“"):
        text = text[1:-1].strip()
    lines = [ln.strip() for ln in text.splitlines() if ln.strip()]
    if len(source.splitlines()) == 1:
        return " ".join(lines)
    return "\n".join(lines)


def translate(report, engine: str, texts: list[str]) -> dict:
    """Фоновая задача: переводит реплики. Возвращает {"done": {номер: перевод}, "device": "видеокарта"/"процессор"}."""
    spec = ENGINES[engine][0]
    server = start_server(report, spec.path())
    out: dict[int, str] = {}
    try:
        todo = [i for i, t in enumerate(texts) if t.strip()]
        started = time.time()
        for n, i in enumerate(todo):
            left = ""
            if n >= 3:
                per = (time.time() - started) / n
                secs = int(per * (len(todo) - n))
                left = f" · осталось ~{secs // 60} мин" if secs >= 60 else f" · осталось ~{secs} с"
            report(3 + n * 97 // max(1, len(todo)), f"Перевод {n + 1} из {len(todo)}{left}")
            if engine == "gemma":
                answer = server.post("/completion", {"prompt": gemma_prompt(texts[i]), "n_predict": 300,
                                                     "temperature": 0.1, "top_k": 20, "top_p": 0.6,
                                                     "stop": ["<end_of_turn>"]})["content"]
            else:
                answer = server.post("/v1/chat/completions", {
                    "messages": [{"role": "user", "content": hy_prompt(texts, i)}],
                    "max_tokens": 300, "temperature": 0.2, "top_k": 20, "top_p": 0.6, "repeat_penalty": 1.05,
                })["choices"][0]["message"]["content"]
            text = clean(answer, texts[i])
            if text:
                out[i] = text
        return {"done": out, "device": "видеокарте" if server.gpu else "процессоре"}
    finally:
        server.close()
