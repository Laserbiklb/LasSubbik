# Нейросети: скачать, перевести в ONNX, сверить с оригиналом

Распознавание речи (Qwen3-ASR) не переводится: берётся готовый GGUF из `ggml-org/Qwen3-ASR-1.7B-GGUF` (Q8_0, обе части), считает llama.cpp. Проверка — `spoken_tests --text`.

Нужны только при подготовке моделей, в программу не входят. Папка с моделями — `D:\ByLaserbik\klod_braucht\LasSubbik2-tools\neuro` или переменная `LASSUBBIK_NEURO`; Python — `py` в ней же (PyTorch, transformers, onnx, onnxruntime), запускать с `-I -X utf8`.

- `get.py хранилище папка файлы…` — скачать одну ревизию и сверить sha256.
- `fa_export.py audio | text | head` — Qwen3-ForcedAligner-Ultra в ONNX (`aligner/onnx`): звук окнами по 8 секунд, текст кусками с памятью, уточнение границ.
- `fa.py` — пересказ этой нейросети; `fa_check.py секунд` — сверка пересказа с transformers.
- `fa_words.py ответ` — сверка ответа `spoken_tests --times` с полным образцом.
- `plain.py файлы…` — после `fa_export.py`: снять у Reshape пометку, с которой DirectML не считает.
- `sam3.py vision_encoder_fp16.onnx куда` — кодировщик SAM 3 на гигабайт легче для видеопамяти: большие слои считаются частями.
- `tapnext.py export веса.pt куда` — TAPNext++ в ONNX: полная точность (для сверки) и половинная (для программы); `tapnext.py check веса.pt куда папка_tapnet [кадров]` — сверка с оригиналом.
- `card.sh куда команда…` — запустить с замером видеопамяти.

Проверочная речь (`rech/*.wav`, `tekst.txt`) — голос Windows, читающий придуманный рассказ.
