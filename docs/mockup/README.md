# Макет LasSubbik 2

Копия холста на claude.ai (https://claude.ai/artifact/M3qK6tQWr7fw8YWrjv3UVZ, версия 1798168860-f245, 25.12.2026).

- `png/<Лист>.png` — картинка листа. По ней сверяется программа.
- `<Лист>.dc.html` — исходник листа: точные надписи, размеры, цвета. Сам по себе в браузере не открывается, читать как текст.
- `canvas.json` — оглавление холста.

Имена: `Tab*` — вкладки главного окна, `Win*` — окна, меню и вопросы, `All*` — все настройки раздела сразу, `St*` — состояния, `Sound*` — вкладка «Звук».

Макет правится на холсте в чате claude.ai и переносится сюда заново. В Code он только читается; нужна правка — спросить Дмитрия.

## Главный экран

- [TabSubs](png/TabSubs.png) — Вкладка 1. Субтитры, 1366×768
- [TabSubsEdit](png/TabSubsEdit.png) — Субтитры: правка реплики, 1366×768
- [TabSubsEmpty](png/TabSubsEmpty.png) — Субтитры: начало работы, 1366×768
- [TabSubsMenu](png/TabSubsMenu.png) — Субтитры: открыто меню «Автосубтитры», 1366×768
- [TabClean](png/TabClean.png) — Вкладка 2. Чистка кадра, 1366×768
- [TabDecorMark](png/TabDecorMark.png) — Оформление: водяной знак, 1366×768
- [TabDecorCover](png/TabDecorCover.png) — Оформление: обложка, 1366×768
- [TabDecorDraw](png/TabDecorDraw.png) — Оформление: рисование, 1366×768
- [TabDecorEmpty](png/TabDecorEmpty.png) — Оформление: начало работы, 1366×768
- [TabDecor](png/TabDecor.png) — Вкладка 3. Оформление, 1366×768
- [TabPro](png/TabPro.png) — Вкладка 5. Профи: выбрана реплика, 1366×768
- [TabProPic](png/TabProPic.png) — Профи: выбрана картинка, 1366×768
- [TabProVid](png/TabProVid.png) — Профи: выбрано видео, 1366×768
- [TabProVidFx](png/TabProVidFx.png) — Профи: эффекты видео, 1366×768
- [TabCleanTrack](png/TabCleanTrack.png) — Чистка кадра: маска следит за предметом, 1366×768
- [TabCleanPro](png/TabCleanPro.png) — Чистка кадра: «Профи» включён, 1366×768
- [TabSubsBig](png/TabSubsBig.png) — Субтитры на большом экране, 1920×1080, 1920×1080
- [TabProSpeed](png/TabProSpeed.png) — Профи: скорость видео, 1366×768

## Звук

Вид принят 25.12.2026. Где какая функция — `docs/plan/39-uluchshit-golos.md`, «Вкладка «Звук»: новый вид». Окна эффектов — в «Остальных окнах».

- [SoundVoice](png/SoundVoice.png) — 1. Выбран кусок голоса, 1366×768
- [SoundWhere](png/SoundWhere.png) — 2. «Где звучит», 1366×768
- [SoundWho](png/SoundWho.png) — 3. «Чей голос», 1366×768
- [SoundImprove](png/SoundImprove.png) — 4. «Улучшить голос», 1366×768
- [SoundImproveMany](png/SoundImproveMany.png) — 5. «Улучшить голос»: несколько голосов, 1366×768
- [SoundImproveMore](png/SoundImproveMore.png) — 6. «Подробнее» и другие наборы, 1366×768
- [SoundMusic](png/SoundMusic.png) — 7. Дорожка с музыкой, «Тише под речь», 1366×768
- [SoundMix](png/SoundMix.png) — 8. Звук из видео: голос и музыка вместе, 1366×768
- [SoundPlace](png/SoundPlace.png) — 9. Переход из одного места в другое, 1366×768
- [SoundFit](png/SoundFit.png) — 10. «Подогнать под сцену», 1366×768
- [SoundOut](png/SoundOut.png) — 11. «Общий выход», 1366×768
- [SoundMany](png/SoundMany.png) — 12. Выбрано несколько кусков, 1366×768
- [SoundNone](png/SoundNone.png) — 13. Звука нет, 1366×768
- [SoundRec](png/SoundRec.png) — 14. Идёт запись, 1366×768
- [SoundClean](png/SoundClean.png) — 15. Идёт чистка голоса, 1366×768
- [SoundCtx](png/SoundCtx.png) — 16. Правая кнопка по куску, 1366×768
- [SoundPro](png/SoundPro.png) — 17. «Профи» включён: выбран кусок голоса, 1366×768
- [SoundCtxPro](png/SoundCtxPro.png) — 18. «Профи» включён: правая кнопка по куску, 1366×768
- [SoundAll](png/SoundAll.png) — 19. Все настройки сразу, 2016×1040
- [SoundStates](png/SoundStates.png) — 20. Состояния окон, 1600×1020

## Остальные окна

- [WinStart](png/WinStart.png) — Стартовый экран, 1366×768
- [WinStartFirst](png/WinStartFirst.png) — Стартовый экран: первый запуск, 1366×768
- [WinTranslate](png/WinTranslate.png) — Перевод: выбор способа, 1366×768
- [WinTranslateGPT](png/WinTranslateGPT.png) — Перевод через ChatGPT, 1366×768
- [WinRender](png/WinRender.png) — Рендер, 1366×768
- [WinRenderMore](png/WinRenderMore.png) — Рендер: открыто «Ещё», 1366×768
- [WinRenderGo](png/WinRenderGo.png) — Рендер идёт, 1366×768
- [WinRenderDone](png/WinRenderDone.png) — Рендер готов, 1366×768
- [WinStartRestore](png/WinStartRestore.png) — Стартовый экран: есть что восстановить, 1366×768
- [WinFonts](png/WinFonts.png) — Шрифты, 1366×768
- [WinFontsGet](png/WinFontsGet.png) — Шрифты: скачать бесплатный, 1366×768
- [WinSet](png/WinSet.png) — Настройки: общее, 1366×768
- [WinSetEnd](png/WinSetEnd.png) — Настройки: общее, ниже, 1366×768
- [WinSetProject](png/WinSetProject.png) — Настройки: размер и частота кадров, 1366×768
- [WinSetSound](png/WinSetSound.png) — Настройки: звук, 1366×768
- [WinSetKeys](png/WinSetKeys.png) — Настройки: горячие клавиши, 1366×768
- [WinSetTranslate](png/WinSetTranslate.png) — Настройки: перевод и автосубтитры, 1366×768
- [WinSetPrompts](png/WinSetPrompts.png) — Настройки: промты, 1366×768
- [WinSetWords](png/WinSetWords.png) — Настройки: словарь, 1366×768
- [WinSetModels](png/WinSetModels.png) — Настройки: модели, 1366×768
- [WinSetDisk](png/WinSetDisk.png) — Настройки: место на диске, 1366×768
- [WinSetHelp](png/WinSetHelp.png) — Настройки: помощь, 1366×768
- [WinChars](png/WinChars.png) — Персонажи, 1366×768
- [WinCharsMenu](png/WinCharsMenu.png) — Персонажи: назначить реплике, 1366×768
- [WinBurn](png/WinBurn.png) — Вшитые субтитры: реплик ещё нет, 1366×768
- [WinBurnArea](png/WinBurnArea.png) — Вшитые субтитры: обвести место, размытие, 1366×768
- [WinSpell](png/WinSpell.png) — Проверка текста, 1366×768
- [WinSpellDone](png/WinSpellDone.png) — Проверка текста: ошибок нет, 1366×768
- [WinGuide](png/WinGuide.png) — Гайд, 1366×768
- [WinGuideTry](png/WinGuideTry.png) — Гайд: «Попробовать», 1366×768
- [WinFxAdd](png/WinFxAdd.png) — Звук: добавить эффект, 1366×768
- [WinFxEq](png/WinFxEq.png) — Звук: эквалайзер, 1366×768
- [WinFxComp](png/WinFxComp.png) — Звук: компрессор, 1366×768
- [WinFxNoise](png/WinFxNoise.png) — Звук: шумодав, 1366×768
- [WinFxSmall](png/WinFxSmall.png) — Звук: простые эффекты, 1366×768
- [WinFxVst](png/WinFxVst.png) — Звук: сторонний плагин, 1366×768
- [WinColor](png/WinColor.png) — Выбор цвета, 1366×768
- [WinColorPick](png/WinColorPick.png) — Выбор цвета: пипетка, 1366×768
- [WinGrad](png/WinGrad.png) — Градиент, 1366×768
- [WinAnim](png/WinAnim.png) — Анимации: появление, 1366×768
- [WinAnimLoop](png/WinAnimLoop.png) — Анимации: всё время, 1366×768
- [WinKeyMenu](png/WinKeyMenu.png) — Ключи: меню, 1366×768
- [WinKeyCurve](png/WinKeyCurve.png) — Ключи: своя кривая, 1366×768
- [WinHistory](png/WinHistory.png) — История действий, 1366×768
- [WinMissing](png/WinMissing.png) — Пропавшие файлы, 1366×768
- [WinAskSave](png/WinAskSave.png) — Вопрос: сохранить?, 1366×768
- [WinAskBusy](png/WinAskBusy.png) — Вопрос: идёт задача, 1366×768
- [WinError](png/WinError.png) — Ошибка, 1366×768
- [WinDownload](png/WinDownload.png) — Вопрос: скачать модели, 1366×768
- [WinReport](png/WinReport.png) — Отчёт о неполадке, 1366×768
- [WinToasts](png/WinToasts.png) — Сообщения на экране, 1366×768
- [WinBell](png/WinBell.png) — Прошлые сообщения, 1366×768
- [WinTasks](png/WinTasks.png) — Что сейчас делается, 1366×768
- [WinTaskAsr](png/WinTaskAsr.png) — Идёт распознавание, 1366×768
- [WinTaskMin](png/WinTaskMin.png) — Окно свёрнуто вниз, 1366×768
- [WinTaskDl](png/WinTaskDl.png) — Идёт скачивание, 1366×768
- [WinTaskStop](png/WinTaskStop.png) — Вопрос: остановить?, 1366×768
- [WinMenuFile](png/WinMenuFile.png) — Меню «Файл», 1366×768
- [WinMenuEdit](png/WinMenuEdit.png) — Меню «Правка», 1366×768
- [WinMenuView](png/WinMenuView.png) — Меню «Вид», 1366×768
- [WinMenuHelp](png/WinMenuHelp.png) — Меню «Справка», 1366×768
- [WinCtxVideo](png/WinCtxVideo.png) — Правая кнопка: видео, 1366×768
- [WinCtxText](png/WinCtxText.png) — Правая кнопка: надпись, 1366×768
- [WinCtxMask](png/WinCtxMask.png) — Правая кнопка: маска, 1366×768
- [WinCtxTrans](png/WinCtxTrans.png) — Переход между клипами, 1366×768
- [WinCtxTrack](png/WinCtxTrack.png) — Правая кнопка: дорожка, 1366×768
- [WinDrop](png/WinDrop.png) — Перетаскивание файлов, 1366×768
- [WinSubsIn](png/WinSubsIn.png) — Импорт: субтитры внутри видео, 1366×768
- [WinCollect](png/WinCollect.png) — Собрать проект, 1366×768
- [WinRecMic](png/WinRecMic.png) — Запись: нет доступа к микрофону, 1366×768
- [WinOne](png/WinOne.png) — Разовый эффект: усилить, 1366×768
- [WinOneAll](png/WinOneAll.png) — Разовые эффекты: остальные, 1366×768
- [WinComp](png/WinComp.png) — Составной клип, 1366×768
- [WinCompOpen](png/WinCompOpen.png) — Составной клип открыт, 1366×768
- [WinNews](png/WinNews.png) — Что нового, 1366×768
- [WinAbout](png/WinAbout.png) — О программе, 1366×768

## Все настройки и состояния

- [AllText](png/AllText.png) — Все настройки реплики, 2000×790
- [AllPic](png/AllPic.png) — Все настройки картинки, рисунка и знака, 2324×790
- [AllMask](png/AllMask.png) — Все настройки маски, 2000×950
- [AllVideo](png/AllVideo.png) — Все настройки видео, 2000×640
- [StSmall](png/StSmall.png) — Самое маленькое окно на ноутбуке, 1280×672, 1280×672
- [StFull](png/StFull.png) — Полный экран, 1366×768
- [StMulti](png/StMulti.png) — Выбрано несколько реплик, 1366×768
- [StCorners](png/StCorners.png) — Тянуть углы, 1366×768
- [StGrid](png/StGrid.png) — Тянуть сетку, 1366×768
- [StCleanEmpty](png/StCleanEmpty.png) — Чистка кадра: начало работы, 1366×768
- [StCleanDraw](png/StCleanDraw.png) — Рисую маску по точкам, 1366×768
- [StTrackGo](png/StTrackGo.png) — Слежение идёт, 1366×768
- [StProEmpty](png/StProEmpty.png) — Профи: ничего не выбрано, 1366×768
- [StProOn](png/StProOn.png) — «Все настройки» включили «Профи», 1366×768
- [StAhead](png/StAhead.png) — Рендер заранее: полоска на таймлайне, 1366×768
- [WinSetRender](png/WinSetRender.png) — Рендер заранее: настройка, 1366×768
- [WinCoverGPT](png/WinCoverGPT.png) — Обложка через ChatGPT, 1366×768
- [WinSmall](png/WinSmall.png) — Маленькие окна и вопросы, 1904×860
- [WinKit](png/WinKit.png) — Кнопки и поля: все состояния, 1640×690
- [StClips](png/StClips.png) — Таймлайн: как выглядят куски, 1520×890
- [StVertical](png/StVertical.png) — Вертикальный ролик, 1080×1920, 1366×768
- [WinBefore](png/WinBefore.png) — Перед рендером, 1366×768
- [WinKeyGroq](png/WinKeyGroq.png) — Ключ для онлайн-распознавания, 1366×768
- [WinPort](png/WinPort.png) — Перенос из старого LasSubbik, 1366×768
- [StLists](png/StLists.png) — Открытые списки и меню, 1330×770
- [WinKit2](png/WinKit2.png) — Поля и рамка: состояния, 1020×430
- [StGrip](png/StGrip.png) — Вынести панель: полоска у верхнего края, 1366×768
- [StDrag](png/StDrag.png) — Вынести панель: тянем, 1366×768
- [StPanel](png/StPanel.png) — Таймлайн на втором мониторе, 2872×930
- [WinBurnMask](png/WinBurnMask.png) — Вшитые субтитры: реплики уже есть, 1366×768
