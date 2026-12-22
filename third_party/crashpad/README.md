Crashpad — ловит сбои и пишет дампы. Взят из https://github.com/getsentry/crashpad, коммит b4466c079d6031223049b12f481d9d32c467c235, без правок.
Внутри: mini_chromium b63612540f3567dd1109c08e83105c5dbe46c58d, zlib fef58692c1d7bec94c4ed3d030a45a1832a9615d.
Взята часть файлов: то, что нужно для сборки под Windows, и заголовки. Тестов и частей для других систем нет.
Лицензии: Crashpad — Apache 2.0 (`LICENSE`), mini_chromium — BSD, zlib — zlib, getopt и mpack — свои, файлы `LICENSE` рядом с кодом.
