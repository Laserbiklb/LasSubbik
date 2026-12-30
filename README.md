<p align="center"><img src="docs/stranica/shapka.png" alt="LasSubbik 2 — субтитры, перевод и чистка видео"></p>

<p align="center"><a href="https://github.com/Laserbiklb/LasSubbik/releases/latest/download/LasSubbik2-Setup.exe"><img src="docs/stranica/skachat.png" width="360" alt="Скачать LasSubbik 2 для Windows"></a></p>

<p align="center">Бесплатно · без регистрации · права администратора не нужны<br><a href="https://github.com/Laserbiklb/LasSubbik/releases/latest">Что нового в последней версии</a></p>

## Что умеет

<table>
<tr>
<td width="50%" valign="top"><img src="docs/stranica/subtitry.png" alt="Субтитры сами"><br><b>Субтитры сами</b><br>Программа распознаёт речь, расставляет текст по времени и подписывает, кто говорит.</td>
<td width="50%" valign="top"><img src="docs/stranica/perevod.png" alt="Перевод на русский"><br><b>Перевод на русский</b><br>Через ChatGPT, Gemini или DeepL. Можно и совсем без интернета, прямо на вашем компьютере.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/stranica/chistka.png" alt="Уберёт лишнее с видео"><br><b>Уберёт лишнее с видео</b><br>Размоет, закроет цветом или сотрёт. Найдёт чужие субтитры, вшитые в картинку.</td>
<td width="50%" valign="top"><img src="docs/stranica/oformlenie.png" alt="Картинки, рисунки и вотермарка"><br><b>Картинки, рисунки и вотермарка</b><br>Ставятся и двигаются мышью прямо на видео. Обложка тоже здесь.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/stranica/zvuk.png" alt="Чистый звук"><br><b>Чистый звук</b><br>Улучшит голос, отделит его от музыки, запишет озвучку с микрофона.</td>
<td width="50%" valign="top"><img src="docs/stranica/montazh.png" alt="Монтаж"><br><b>Монтаж</b><br>Клипы, переходы, эффекты и скорость — всё на одном таймлайне.</td>
</tr>
</table>

## Как установить

<img src="docs/stranica/ustanovka.png" alt="1. Скачайте и откройте LasSubbik2-Setup.exe. 2. Windows спросит: нажмите «Подробнее», потом «Выполнить в любом случае». 3. Выберите папку и нажмите «Установить»">

Windows спрашивает потому, что у программы нет платной подписи. Обновления ставятся сами. Нейросети скачиваются отдельно, когда понадобятся.

## Вопросы

<details>
<summary><b>У меня старый LasSubbik. Что с ним будет?</b></summary>
<br>

Он продолжит работать. LasSubbik 2 ставится рядом, а стили, шрифты и настройки можно перенести из старого. Нужна именно старая программа — [скачайте её здесь](https://github.com/Laserbiklb/LasSubbik/archive/refs/heads/release.zip).
</details>

<details>
<summary><b>Не запускается совсем?</b></summary>
<br>

На Windows 11 откройте «Безопасность Windows → Управление приложениями и браузером → Интеллектуальное управление приложениями».

Пока эта защита включена, программы без платной подписи не работают. Сделать исключение для одной программы нельзя, только выключить защиту целиком. Если включить её снова, LasSubbik перестанет запускаться.
</details>

<details>
<summary><b>Какой нужен компьютер?</b></summary>
<br>

Windows 10 или 11, 64 бита. Обычный монтаж и субтитры идут на любой видеокарте. Нейросетям нужна видеокарта от 4 ГБ, лучше NVIDIA. Без неё они работают медленнее, а самые тяжёлые не запустятся.
</details>

<details>
<summary><b>Что-то сломалось. Куда писать?</b></summary>
<br>

В программе откройте «Справка → Отправить отчёт…» и опишите, что случилось. Отчёт придёт прямо автору.
</details>

## Для разработчиков

C++20, Qt 6 и свой движок на Direct3D 11. Сборка — `sobrat.ps1`, установщик — `upakovat.ps1`. [План](docs/plan/README.md) · [Макет](docs/mockup/README.md) · [Лицензии](res/licenses)
