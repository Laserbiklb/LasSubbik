<p align="center"><img src="docs/stranica/shapka.png" alt="LasSubbik 2 — субтитры, перевод и чистка видео"></p>

<p align="center"><a href="https://github.com/Laserbiklb/LasSubbik/releases"><img src="docs/stranica/skachat.png" width="360" alt="Скачать LasSubbik 2 для Windows"></a></p>

## Что умеет

<table>
<tr>
<td width="33%" valign="top"><img src="docs/stranica/subtitry.png" alt="Субтитры сами"><br><b>Субтитры сами</b><br>Распознает речь, расставит по времени и подпишет, кто говорит.</td>
<td width="33%" valign="top"><img src="docs/stranica/perevod.png" alt="Перевод на русский"><br><b>Перевод на русский</b><br>Через ChatGPT, Gemini, DeepL или без интернета, прямо на вашем ПК.</td>
<td width="33%" valign="top"><img src="docs/stranica/chistka.png" alt="Чистка кадра"><br><b>Чистка кадра</b><br>Размоет, закроет или сотрёт лишнее. Найдёт и уберёт вшитые субтитры.</td>
</tr>
<tr>
<td width="33%" valign="top"><img src="docs/stranica/oformlenie.png" alt="Оформление"><br><b>Оформление</b><br>Рисунки, картинки, водяной знак и обложка — мышью прямо на видео.</td>
<td width="33%" valign="top"><img src="docs/stranica/zvuk.png" alt="Звук"><br><b>Звук</b><br>Улучшит голос, отделит его от музыки, запишет озвучку.</td>
<td width="33%" valign="top"><img src="docs/stranica/montazh.png" alt="Монтаж"><br><b>Монтаж</b><br>Клипы, переходы, эффекты и скорость на одном таймлайне.</td>
</tr>
</table>

## Как установить

<img src="docs/stranica/ustanovka.png" alt="1. Скачайте и откройте LasSubbik2-Setup.exe. 2. Windows спросит: нажмите «Подробнее», потом «Выполнить в любом случае». 3. Выберите папку и нажмите «Установить»">

Windows спрашивает потому, что у программы нет платной подписи. Права администратора не нужны, обновления ставятся сами. Нейросети скачиваются отдельно, когда понадобятся.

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

## Для разработчиков

C++20, Qt 6 и свой движок на Direct3D 11. Сборка — `sobrat.ps1`, установщик — `upakovat.ps1`. [План](docs/plan/README.md) · [Макет](docs/mockup/README.md) · [Лицензии](res/licenses)
