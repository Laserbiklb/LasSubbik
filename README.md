# Модели LasSubbik

Файлы нейросетей, которые программа LasSubbik скачивает сама при первом использовании.

## bandit-v2-speech/voice_sep.onnx — «Убрать голос»

Отделение речи от музыки и звуков. Это модель **BandIt v2** (вариант «multi», обучена на наборе DnR v3 —
звук фильмов на 30+ языках), переведённая в ONNX: только часть, которая находит речь; спектр (STFT) считает
сама программа. Результат совпадает с исходной моделью.

- Авторы: Karn N. Watcharasupat, Chih-Wei Wu, Iroro Orife (Netflix, Georgia Institute of Technology).
- Статья: «A Stem-Agnostic Single-Decoder System for Music Source Separation Beyond Four Stems» и
  «Remastering Divide and Remaster: A Cinematic Audio Source Separation Dataset with Multilingual Support» (2024).
- Исходный код и веса: https://github.com/kwatcharasupat/bandit-v2
- Лицензия весов: Creative Commons Attribution-ShareAlike 4.0 (CC BY-SA 4.0),
  https://creativecommons.org/licenses/by-sa/4.0/ — этот ONNX-файл распространяется на тех же условиях.
- Изменения: перевод в ONNX (opset 17), оставлена только маска речи.
