cmake_minimum_required(VERSION 3.25)
set(LAS_VERSION 2.0.6 CACHE STRING "Версия; пробные сборки задают свою")
project(LasSubbik2 VERSION ${LAS_VERSION} LANGUAGES C CXX)
set_source_files_properties(src/app/app.rc src/start/start.rc src/setup/setup.rc PROPERTIES COMPILE_DEFINITIONS "LAS_VERSION_RC=${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Имя для Windows, папки и адрес обновлений. Пробная копия задаёт свои и настоящую не трогает
set(LAS_ID "LasSubbik2" CACHE STRING "Имя пакета и папки установки")
set(LAS_NAME "LasSubbik 2" CACHE STRING "Имя папок настроек и данных")
set(LAS_UPDATE_BASE "https://github.com/Laserbiklb/LasSubbik/releases/" CACHE STRING "Где лежат выпуски")
# Открытый ключ подписи обновлений; секретного в репозитории нет
file(STRINGS res/update-key.txt LAS_UPDATE_KEY LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS res/update-key.txt)
configure_file(src/start/identity.h.in ${CMAKE_BINARY_DIR}/gen/identity.h @ONLY)
enable_testing()

function(las_options target)
    if(MSVC)
        target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_compile_options(${target} PRIVATE /W4 /WX /utf-8 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endfunction()

# Общая часть: без окна, Qt и Windows. Собирается и в облаке.
# SQLite 3.55.0 с sqlite.org, без правок: на нём держится файл проекта
add_library(las_sqlite STATIC third_party/sqlite/sqlite3.c)
target_include_directories(las_sqlite PUBLIC third_party/sqlite)
target_compile_definitions(las_sqlite PRIVATE SQLITE_OMIT_LOAD_EXTENSION SQLITE_DQS=0 SQLITE_DEFAULT_MEMSTATUS=0)
find_package(Threads REQUIRED)

add_library(las_core STATIC src/core/timecode.cpp src/core/layout.cpp src/core/messages.cpp src/core/keys.cpp src/core/hotkeys.cpp src/core/secret.cpp
    src/core/json.cpp src/core/anim.cpp src/core/project.cpp src/core/history.cpp src/core/files.cpp src/core/lsub.cpp
    src/core/recovery.cpp src/core/session.cpp src/core/log.cpp src/core/crash.cpp
    src/core/tasklist.cpp src/core/sha256.cpp src/core/download.cpp src/core/storage.cpp src/core/setup.cpp src/core/home.cpp
    src/core/sign.cpp src/core/update.cpp src/core/frameindex.cpp src/core/sequence.cpp src/core/speed.cpp src/core/effect.cpp src/core/join.cpp src/core/cross.cpp src/core/level.cpp src/core/soundfx.cpp src/core/soundplace.cpp src/core/better.cpp src/core/plugins.cpp src/core/edits.cpp src/core/duck.cpp src/core/recordplace.cpp src/core/tracks.cpp src/core/arrange.cpp src/core/montage.cpp src/core/tracktools.cpp src/core/filetools.cpp src/core/frames.cpp src/core/levelgrip.cpp src/core/fitmark.cpp src/core/soundpick.cpp src/core/scenefind.cpp src/core/richtext.cpp src/core/cuefile.cpp src/core/cueplace.cpp src/core/autosubs.cpp src/core/voices.cpp src/core/translate.cpp src/core/person.cpp src/core/cuestyle.cpp src/core/cueanim.cpp src/core/cuekeys.cpp src/core/letterlook.cpp src/core/sheet.cpp src/core/drawing.cpp src/core/mask.cpp src/core/formline.cpp src/core/follow.cpp src/core/surface.cpp src/core/settle.cpp src/core/lead.cpp src/core/decor.cpp src/core/presets.cpp src/core/cutout.cpp src/core/trace.cpp src/core/picturelook.cpp src/core/reframe.cpp src/core/render.cpp src/core/beforerender.cpp src/core/untouched.cpp src/core/spell.cpp src/core/placing.cpp src/core/keyrules.cpp src/core/fontshelf.cpp src/core/fontlater.cpp src/core/oldsettings.cpp src/core/compound.cpp src/core/inflate.cpp src/core/psd.cpp src/core/wave.cpp
    src/core/picturecode.cpp src/core/framepack.cpp src/core/bank.cpp src/core/reading.cpp src/core/frametext.cpp src/core/burned.cpp src/core/erasing.cpp src/core/painting.cpp src/core/refining.cpp src/core/splitting.cpp src/core/paintgroups.cpp src/core/paintshelf.cpp)
target_include_directories(las_core PUBLIC src/core)
target_link_libraries(las_core PUBLIC Threads::Threads PRIVATE las_sqlite)
if(WIN32)
    target_link_libraries(las_core PRIVATE bcrypt crypt32)
endif()
las_options(las_core)
add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE las_core)
las_options(core_tests)
add_test(NAME core COMMAND core_tests)
# Файл проекта, отмена и восстановление, в том числе с обрывом программы посередине
add_executable(oldprojects_tests tests/oldprojects_tests.cpp)
target_link_libraries(oldprojects_tests PRIVATE las_core)
target_compile_definitions(oldprojects_tests PRIVATE LAS_SOURCE="${CMAKE_SOURCE_DIR}")
las_options(oldprojects_tests)
add_test(NAME oldprojects COMMAND oldprojects_tests)
add_executable(project_tests tests/project_tests.cpp)
target_link_libraries(project_tests PRIVATE las_core)
las_options(project_tests)
add_test(NAME project COMMAND project_tests)
# Ключи, скорость клипа и пересчёт таймлайна
add_executable(speed_tests tests/speed_tests.cpp)
target_link_libraries(speed_tests PRIVATE las_core)
las_options(speed_tests)
add_test(NAME speed COMMAND speed_tests)
# Громкость клипа: линия, вход и выход, баланс, хранение
add_executable(level_tests tests/level_tests.cpp)
target_link_libraries(level_tests PRIVATE las_core)
las_options(level_tests)
add_test(NAME level COMMAND level_tests)
# Эффекты видео и переходы
add_executable(effect_tests tests/effect_tests.cpp)
target_link_libraries(effect_tests PRIVATE las_core)
las_options(effect_tests)
add_test(NAME effect COMMAND effect_tests)
# Разовые эффекты: каждый — с формулами плана, счёт с любого места
add_executable(edit_tests tests/edit_tests.cpp)
target_link_libraries(edit_tests PRIVATE las_core)
las_options(edit_tests)
add_test(NAME edit COMMAND edit_tests)
# «Тише под речь»: где говорят и насколько тише
add_executable(duck_tests tests/duck_tests.cpp)
target_link_libraries(duck_tests PRIVATE las_core)
las_options(duck_tests)
add_test(NAME duck COMMAND duck_tests)
# Запись озвучки в проекте: дорожка, клип, файлы записей
add_executable(voice_tests tests/voice_tests.cpp)
target_link_libraries(voice_tests PRIVATE las_core)
las_options(voice_tests)
add_test(NAME voice COMMAND voice_tests)
# Таймлайн: дорожки, высота, масштаб, слежение
add_executable(tracks_tests tests/tracks_tests.cpp)
target_link_libraries(tracks_tests PRIVATE las_core)
las_options(tracks_tests)
add_test(NAME tracks COMMAND tracks_tests)
# Перенос, копия и подрезка мышью, магнит
add_executable(arrange_tests tests/arrange_tests.cpp)
target_link_libraries(arrange_tests PRIVATE las_core)
las_options(arrange_tests)
add_test(NAME arrange COMMAND arrange_tests)
# Разрез, удаление, сдвиг, буфер обмена, «Соединить»
add_executable(montage_tests tests/montage_tests.cpp)
target_link_libraries(montage_tests PRIVATE las_core)
las_options(montage_tests)
add_test(NAME montage COMMAND montage_tests)
# Дорожки, маркеры, отрезок для рендера
add_executable(tools_tests tests/tools_tests.cpp)
target_link_libraries(tools_tests PRIVATE las_core)
las_options(tools_tests)
add_test(NAME tools COMMAND tools_tests)
# Файлы: бросок на место, папка кадров, переехавшие файлы, «Собрать проект»
add_executable(files_tests tests/files_tests.cpp)
target_link_libraries(files_tests PRIVATE las_core)
las_options(files_tests)
add_test(NAME files COMMAND files_tests)
# Файлы Photoshop: слои, маски, папки, испорченные данные
add_executable(oldsettings_tests tests/oldsettings_tests.cpp)
target_link_libraries(oldsettings_tests PRIVATE las_core)
las_options(oldsettings_tests)
add_test(NAME oldsettings COMMAND oldsettings_tests)
add_executable(psd_tests tests/psd_tests.cpp)
target_link_libraries(psd_tests PRIVATE las_core)
las_options(psd_tests)
add_test(NAME psd COMMAND psd_tests)
# Громкость мышью на клипе: линия, точки, уголки
add_executable(grip_tests tests/grip_tests.cpp)
target_link_libraries(grip_tests PRIVATE las_core)
las_options(grip_tests)
add_test(NAME grip COMMAND grip_tests)
# Вкладка «Звук»: что выбрано и правки многим сразу
add_executable(soundpick_tests tests/soundpick_tests.cpp)
target_link_libraries(soundpick_tests PRIVATE las_core)
las_options(soundpick_tests)
add_test(NAME soundpick COMMAND soundpick_tests)
add_executable(cuefile_tests tests/cuefile_tests.cpp)
target_link_libraries(cuefile_tests PRIVATE las_core)
las_options(cuefile_tests)
add_test(NAME cuefile COMMAND cuefile_tests)
add_executable(autosubs_tests tests/autosubs_tests.cpp)
target_link_libraries(autosubs_tests PRIVATE las_core)
las_options(autosubs_tests)
add_test(NAME autosubs COMMAND autosubs_tests)
add_executable(frametext_tests tests/frametext_tests.cpp)
target_link_libraries(frametext_tests PRIVATE las_core)
las_options(frametext_tests)
add_test(NAME frametext COMMAND frametext_tests)
add_executable(burned_tests tests/burned_tests.cpp)
target_link_libraries(burned_tests PRIVATE las_core)
las_options(burned_tests)
add_test(NAME burned COMMAND burned_tests)
add_executable(erasing_tests tests/erasing_tests.cpp)
target_link_libraries(erasing_tests PRIVATE las_core)
las_options(erasing_tests)
add_test(NAME erasing COMMAND erasing_tests)
add_executable(painting_tests tests/painting_tests.cpp)
target_link_libraries(painting_tests PRIVATE las_core)
las_options(painting_tests)
add_test(NAME painting COMMAND painting_tests)
add_executable(refining_tests tests/refining_tests.cpp)
target_link_libraries(refining_tests PRIVATE las_core)
las_options(refining_tests)
add_test(NAME refining COMMAND refining_tests)
add_executable(splitting_tests tests/splitting_tests.cpp)
target_link_libraries(splitting_tests PRIVATE las_core)
las_options(splitting_tests)
add_test(NAME splitting COMMAND splitting_tests)
add_executable(paintgroups_tests tests/paintgroups_tests.cpp)
target_link_libraries(paintgroups_tests PRIVATE las_core)
las_options(paintgroups_tests)
add_test(NAME paintgroups COMMAND paintgroups_tests)

add_executable(voices_tests tests/voices_tests.cpp)
target_link_libraries(voices_tests PRIVATE las_core)
las_options(voices_tests)
add_test(NAME voices COMMAND voices_tests)
add_executable(translate_tests tests/translate_tests.cpp)
target_link_libraries(translate_tests PRIVATE las_core)
las_options(translate_tests)
add_test(NAME translate COMMAND translate_tests)
add_executable(person_tests tests/person_tests.cpp)
target_link_libraries(person_tests PRIVATE las_core las_sqlite)
las_options(person_tests)
add_test(NAME person COMMAND person_tests)
# Проверка слов без интернета. Hunspell 1.7.6 без правок (лицензия MPL), словари LibreOffice — рядом с программой
set(hun third_party/hunspell/src)
add_library(las_hunspell STATIC ${hun}/affentry.cxx ${hun}/affixmgr.cxx ${hun}/csutil.cxx ${hun}/filemgr.cxx ${hun}/hashmgr.cxx ${hun}/hunspell.cxx ${hun}/hunspelltrace.cxx ${hun}/hunzip.cxx ${hun}/phonet.cxx ${hun}/replist.cxx ${hun}/suggestmgr.cxx)
target_include_directories(las_hunspell SYSTEM PUBLIC ${hun})
target_compile_definitions(las_hunspell PUBLIC HUNSPELL_STATIC PRIVATE _CRT_SECURE_NO_WARNINGS)
if(MSVC)
    target_compile_options(las_hunspell PRIVATE /utf-8 /W0 /EHsc)
endif()
add_library(las_spell STATIC src/spell/dictionary.cpp)
target_include_directories(las_spell PUBLIC src/spell)
target_link_libraries(las_spell PUBLIC las_core PRIVATE las_hunspell)
las_options(las_spell)
foreach(f ru_RU.aff ru_RU.dic en_US.aff en_US.dic)
    configure_file(third_party/hunspell/dictionaries/${f} ${CMAKE_BINARY_DIR}/dictionaries/${f} COPYONLY)
endforeach()
add_executable(spell_tests tests/spell_tests.cpp)
target_link_libraries(spell_tests PRIVATE las_spell)
target_compile_definitions(spell_tests PRIVATE LAS_DICT="${CMAKE_SOURCE_DIR}/third_party/hunspell/dictionaries")
las_options(spell_tests)
add_test(NAME spell COMMAND spell_tests)

# Шрифты и раскладка надписей. FreeType 2.15.0 читает контуры, HarfBuzz 15.2.0 расставляет буквы; оба без правок
set(ft third_party/freetype/src)
add_library(las_freetype STATIC ${ft}/base/ftsystem.c ${ft}/base/ftinit.c ${ft}/base/ftdebug.c ${ft}/base/ftbase.c ${ft}/base/ftbbox.c ${ft}/base/ftmm.c ${ft}/base/ftwinfnt.c ${ft}/base/ftbitmap.c
    ${ft}/cff/cff.c ${ft}/psaux/psaux.c ${ft}/psnames/psmodule.c ${ft}/pshinter/pshinter.c ${ft}/sfnt/sfnt.c ${ft}/smooth/smooth.c ${ft}/truetype/truetype.c ${ft}/winfonts/winfnt.c ${ft}/gzip/ftgzip.c)
target_include_directories(las_freetype PUBLIC third_party/freetype/include PRIVATE third_party/freetype/las)
target_compile_definitions(las_freetype PRIVATE FT2_BUILD_LIBRARY FT_CONFIG_MODULES_H=<ftmodule.h> _CRT_SECURE_NO_WARNINGS)
add_library(las_harfbuzz STATIC third_party/harfbuzz/src/harfbuzz.cc)
target_include_directories(las_harfbuzz PUBLIC third_party/harfbuzz/src)
target_compile_definitions(las_harfbuzz PRIVATE HB_NO_PRAGMA_GCC_DIAGNOSTIC_ERROR)
if(MSVC)
    target_compile_options(las_harfbuzz PRIVATE /bigobj /utf-8 /W0)
    target_compile_options(las_freetype PRIVATE /W0)
endif()
add_library(las_text STATIC src/text/unicode.cpp src/text/face.cpp src/text/lay.cpp src/text/stack.cpp src/text/caret.cpp src/text/markplace.cpp src/text/captionform.cpp src/text/pictureform.cpp src/text/captiondrag.cpp)
if(WIN32)
    target_sources(las_text PRIVATE src/text/winfonts.cpp)
    target_link_libraries(las_text PRIVATE dwrite)
endif()
target_include_directories(las_text PUBLIC src/text)
target_link_libraries(las_text PUBLIC las_core PRIVATE las_freetype las_harfbuzz)
las_options(las_text)
add_executable(text_tests tests/text_tests.cpp)
target_link_libraries(text_tests PRIVATE las_text)
target_compile_definitions(text_tests PRIVATE LAS_ETALON="${CMAKE_SOURCE_DIR}/tests/etalon" LAS_FONTS="${CMAKE_SOURCE_DIR}/res/fonts")
las_options(text_tests)
add_test(NAME text COMMAND text_tests)
# Звук и текст для нейросетей распознавания: полосы, метки, время слов
add_library(las_hear STATIC src/hear/excerpts.cpp src/hear/fourier.cpp src/hear/cleanvoice.cpp src/hear/mel.cpp src/hear/fbank.cpp src/hear/voicegroup.cpp src/hear/voicesplit.cpp src/hear/tokens.cpp src/hear/wordtimes.cpp src/hear/services.cpp)
target_include_directories(las_hear PUBLIC src/hear)
target_link_libraries(las_hear PUBLIC las_core PRIVATE las_harfbuzz)
las_options(las_hear)
add_executable(hear_tests tests/hear_tests.cpp)
target_link_libraries(hear_tests PRIVATE las_hear)
target_compile_definitions(hear_tests PRIVATE ETALON="${CMAKE_SOURCE_DIR}/tests/etalon")
las_options(hear_tests)
add_test(NAME hear COMMAND hear_tests)
add_executable(voicegroup_tests tests/voicegroup_tests.cpp)
target_link_libraries(voicegroup_tests PRIVATE las_hear)
target_compile_definitions(voicegroup_tests PRIVATE ETALON="${CMAKE_SOURCE_DIR}/tests/etalon")
las_options(voicegroup_tests)
add_test(NAME voicegroup COMMAND voicegroup_tests)
add_executable(voicesplit_tests tests/voicesplit_tests.cpp)
target_link_libraries(voicesplit_tests PRIVATE las_hear)
las_options(voicesplit_tests)
add_test(NAME voicesplit COMMAND voicesplit_tests)
add_executable(cleanvoice_tests tests/cleanvoice_tests.cpp)
target_link_libraries(cleanvoice_tests PRIVATE las_hear)
las_options(cleanvoice_tests)
add_test(NAME cleanvoice COMMAND cleanvoice_tests)
add_executable(services_tests tests/services_tests.cpp)
target_link_libraries(services_tests PRIVATE las_hear)
las_options(services_tests)
add_test(NAME services COMMAND services_tests)
# Какие шрифты есть у Windows и в папке программы
if(WIN32)
    add_executable(fonts_tests tests/fonts_tests.cpp)
    target_link_libraries(fonts_tests PRIVATE las_text)
    target_compile_definitions(fonts_tests PRIVATE LAS_FONTS="${CMAKE_SOURCE_DIR}/res/fonts")
    las_options(fonts_tests)
    add_test(NAME fonts COMMAND fonts_tests)
endif()
add_executable(sheet_tests tests/sheet_tests.cpp)
target_link_libraries(sheet_tests PRIVATE las_core)
target_compile_definitions(sheet_tests PRIVATE LAS_ETALON="${CMAKE_SOURCE_DIR}/tests/etalon")
las_options(sheet_tests)
add_test(NAME sheet COMMAND sheet_tests)
add_executable(cuestyle_tests tests/cuestyle_tests.cpp)
target_link_libraries(cuestyle_tests PRIVATE las_core)
las_options(cuestyle_tests)
add_test(NAME cuestyle COMMAND cuestyle_tests)
add_executable(cueanim_tests tests/cueanim_tests.cpp)
target_link_libraries(cueanim_tests PRIVATE las_core)
las_options(cueanim_tests)
add_test(NAME cueanim COMMAND cueanim_tests)
# Место клипа в кадре: рамка, ручки, магнит, «Заменить»
add_executable(placing_tests tests/placing_tests.cpp)
target_link_libraries(placing_tests PRIVATE las_core)
las_options(placing_tests)
add_test(NAME placing COMMAND placing_tests)
# Ключи клипа: ромб у числа, ромбики на таймлайне, плавность
add_executable(drawing_tests tests/drawing_tests.cpp)
target_link_libraries(drawing_tests PRIVATE las_core las_sqlite)
las_options(drawing_tests)
add_test(NAME drawing COMMAND drawing_tests)
add_executable(follow_tests tests/follow_tests.cpp)
target_link_libraries(follow_tests PRIVATE las_core las_sqlite)
las_options(follow_tests)
add_test(NAME follow COMMAND follow_tests)
add_executable(surface_tests tests/surface_tests.cpp)
target_link_libraries(surface_tests PRIVATE las_core las_sqlite)
las_options(surface_tests)
add_test(NAME surface COMMAND surface_tests)
add_executable(mask_tests tests/mask_tests.cpp)
target_link_libraries(mask_tests PRIVATE las_core las_sqlite)
las_options(mask_tests)
add_test(NAME mask COMMAND mask_tests)
add_executable(lead_tests tests/lead_tests.cpp)
target_link_libraries(lead_tests PRIVATE las_core las_sqlite)
las_options(lead_tests)
add_test(NAME lead COMMAND lead_tests)

add_executable(cutout_tests tests/cutout_tests.cpp)
target_link_libraries(cutout_tests PRIVATE las_core)
las_options(cutout_tests)
add_test(NAME cutout COMMAND cutout_tests)

add_executable(decor_tests tests/decor_tests.cpp)
target_link_libraries(decor_tests PRIVATE las_text)
target_compile_definitions(decor_tests PRIVATE LAS_FONTS="${CMAKE_SOURCE_DIR}/res/fonts")
las_options(decor_tests)
add_test(NAME decor COMMAND decor_tests)
# Правила рендера: сочетания, размеры, пресеты, имена, прикидки
add_executable(render_tests tests/render_tests.cpp)
target_link_libraries(render_tests PRIVATE las_core)
las_options(render_tests)
add_test(NAME render COMMAND render_tests)
add_executable(keyrules_tests tests/keyrules_tests.cpp)
target_link_libraries(keyrules_tests PRIVATE las_core)
las_options(keyrules_tests)
add_test(NAME keyrules COMMAND keyrules_tests)
# Окно «Шрифты»: разделы, порядок, избранное, свои категории
add_executable(fontshelf_tests tests/fontshelf_tests.cpp)
target_link_libraries(fontshelf_tests PRIVATE las_core)
las_options(fontshelf_tests)
add_test(NAME fontshelf COMMAND fontshelf_tests)
add_executable(fontlater_tests tests/fontlater_tests.cpp)
target_link_libraries(fontlater_tests PRIVATE las_core)
las_options(fontlater_tests)
add_test(NAME fontlater COMMAND fontlater_tests)
# Составной клип: свернуть, распаковать, виды проекта
add_executable(compound_tests tests/compound_tests.cpp)
target_link_libraries(compound_tests PRIVATE las_core)
las_options(compound_tests)
add_test(NAME compound COMMAND compound_tests)
add_executable(bank_tests tests/bank_tests.cpp)
target_link_libraries(bank_tests PRIVATE las_core)
las_options(bank_tests)
add_test(NAME bank COMMAND bank_tests)

# Журнал и отчёты
add_executable(report_tests tests/report_tests.cpp)
target_link_libraries(report_tests PRIVATE las_core)
las_options(report_tests)
add_test(NAME report COMMAND report_tests)

# Задачи, скачивание, папки: обрывы, подмена, нет места, падение посреди переноса
add_executable(storage_tests tests/storage_tests.cpp)
target_link_libraries(storage_tests PRIVATE las_core)
las_options(storage_tests)
add_test(NAME storage COMMAND storage_tests)

# Обновления: номера, подпись, решение «ставить или нет»
add_executable(update_tests tests/update_tests.cpp)
target_link_libraries(update_tests PRIVATE las_core)
las_options(update_tests)
add_test(NAME update COMMAND update_tests)
# Установка: куда можно ставить и что внутри установщика
add_executable(home_tests tests/home_tests.cpp)
target_link_libraries(home_tests PRIVATE las_core)
las_options(home_tests)
add_test(NAME home COMMAND home_tests)

add_executable(setup_tests tests/setup_tests.cpp)
target_link_libraries(setup_tests PRIVATE las_core)
las_options(setup_tests)
add_test(NAME setup COMMAND setup_tests)

if(NOT WIN32)
    return()
endif()

# То немногое из общей части, что нужно маленьким программам без Qt
set(LAS_SMALL_CORE
    src/core/files.cpp src/core/json.cpp src/core/sha256.cpp src/core/download.cpp src/core/sign.cpp src/core/update.cpp src/core/log.cpp src/core/crash.cpp
    src/core/anim.cpp src/core/effect.cpp src/core/soundfx.cpp src/core/soundplace.cpp src/core/better.cpp src/core/edits.cpp src/core/sequence.cpp src/core/join.cpp src/core/cross.cpp src/core/frameindex.cpp src/core/level.cpp src/core/project.cpp src/core/history.cpp src/core/lsub.cpp src/core/recovery.cpp src/core/timecode.cpp third_party/sqlite/sqlite3.c)

# Запускающий файл: библиотеки Visual C++ внутри, чтобы запуститься где угодно и сказать, чего не хватает
add_executable(LasSubbik2Start WIN32 src/start/main.cpp src/start/handoff.cpp src/start/start.rc src/app/app.manifest
    src/core/home.cpp src/core/storage.cpp ${LAS_SMALL_CORE})
set_target_properties(LasSubbik2Start PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
target_include_directories(LasSubbik2Start PRIVATE src/core src/start ${CMAKE_BINARY_DIR}/gen third_party/sqlite)
target_compile_definitions(LasSubbik2Start PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN SQLITE_OMIT_LOAD_EXTENSION SQLITE_DQS=0 SQLITE_DEFAULT_MEMSTATUS=0)
target_compile_options(LasSubbik2Start PRIVATE /utf-8 $<$<COMPILE_LANGUAGE:CXX>:/W4 /WX /permissive->)
target_link_libraries(LasSubbik2Start PRIVATE bcrypt shell32 advapi32 user32)
target_link_options(LasSubbik2Start PRIVATE /INCREMENTAL:NO /OPT:REF /OPT:ICF)

# Окно установки: установщик Velopack дописывает к нему upakovat.ps1
add_executable(LasSubbik2Setup WIN32 src/setup/main.cpp src/setup/setup.rc src/app/app.manifest
    src/core/setup.cpp src/core/home.cpp src/core/storage.cpp ${LAS_SMALL_CORE})
set_target_properties(LasSubbik2Setup PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
target_include_directories(LasSubbik2Setup PRIVATE src/core src/start ${CMAKE_BINARY_DIR}/gen third_party/sqlite)
target_compile_definitions(LasSubbik2Setup PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN SQLITE_OMIT_LOAD_EXTENSION SQLITE_DQS=0 SQLITE_DEFAULT_MEMSTATUS=0)
target_compile_options(LasSubbik2Setup PRIVATE /utf-8 $<$<COMPILE_LANGUAGE:CXX>:/W4 /WX /permissive->)
target_link_libraries(LasSubbik2Setup PRIVATE rstrtmgr bcrypt shell32 advapi32 user32 ole32 d2d1 dwrite dwmapi windowscodecs)
target_link_options(LasSubbik2Setup PRIVATE /INCREMENTAL:NO /OPT:REF /OPT:ICF)

# Подпись выпусков; в программу не входит
add_executable(LasSubbik2Sign tools/vypusk/podpis.cpp)
target_link_libraries(LasSubbik2Sign PRIVATE las_core)
las_options(LasSubbik2Sign)

# Движок на Direct3D 11: без Qt.
# Шейдеры собираются вместе с программой: на компьютере человека компилятор не нужен
find_program(LAS_FXC fxc REQUIRED)
set(shaders)
foreach(s full:vs convert:ps drafted:ps weave:ps resize:ps copied:ps turned:ps luma:ps paired:ps veil:ps)
    string(REPLACE ":" ";" s ${s})
    list(GET s 0 name)
    list(GET s 1 kind)
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/gen/compose_${name}.h
        COMMAND ${LAS_FXC} /nologo /O3 /WX /T ${kind}_5_0 /E ${name} /Vn g_${name} /Fh ${CMAKE_BINARY_DIR}/gen/compose_${name}.h ${CMAKE_SOURCE_DIR}/src/engine/compose.hlsl
        DEPENDS src/engine/compose.hlsl VERBATIM)
    list(APPEND shaders ${CMAKE_BINARY_DIR}/gen/compose_${name}.h)
endforeach()
foreach(s blur:cs effects:ps joined:ps)
    string(REPLACE ":" ";" s ${s})
    list(GET s 0 name)
    list(GET s 1 kind)
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/gen/effects_${name}.h
        COMMAND ${LAS_FXC} /nologo /O3 /WX /T ${kind}_5_0 /E ${name} /Vn g_${name} /Fh ${CMAKE_BINARY_DIR}/gen/effects_${name}.h ${CMAKE_SOURCE_DIR}/src/engine/effects.hlsl
        DEPENDS src/engine/effects.hlsl VERBATIM)
    list(APPEND shaders ${CMAKE_BINARY_DIR}/gen/effects_${name}.h)
endforeach()
foreach(s bars:vs bar:ps tiles:vs tile:ps wave:vs waved:ps)
    string(REPLACE ":" ";" s ${s})
    list(GET s 0 name)
    list(GET s 1 kind)
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/gen/timeline_${name}.h
        COMMAND ${LAS_FXC} /nologo /O3 /WX /T ${kind}_5_0 /E ${name} /Vn g_${name} /Fh ${CMAKE_BINARY_DIR}/gen/timeline_${name}.h ${CMAKE_SOURCE_DIR}/src/engine/timeline.hlsl
        DEPENDS src/engine/timeline.hlsl VERBATIM)
    list(APPEND shaders ${CMAKE_BINARY_DIR}/gen/timeline_${name}.h)
endforeach()
foreach(s cover:vs covered:ps near_:vs nearest:ps whole:vs paint:ps silhouette:ps blurred:ps stamp:ps smaller:ps hazed:ps larger:ps melted:ps risen:ps laid:vs sheet:ps blended:ps worn:ps)
    string(REPLACE ":" ";" s ${s})
    list(GET s 0 name)
    list(GET s 1 kind)
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/gen/caption_${name}.h
        COMMAND ${LAS_FXC} /nologo /O3 /WX /T ${kind}_5_0 /E ${name} /Vn g_${name} /Fh ${CMAKE_BINARY_DIR}/gen/caption_${name}.h ${CMAKE_SOURCE_DIR}/src/engine/caption.hlsl
        DEPENDS src/engine/caption.hlsl VERBATIM)
    list(APPEND shaders ${CMAKE_BINARY_DIR}/gen/caption_${name}.h)
endforeach()
foreach(s line_:vs lined:ps whole:vs tinted:ps stamp:ps)
    string(REPLACE ":" ";" s ${s})
    list(GET s 0 name)
    list(GET s 1 kind)
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/gen/ink_${name}.h
        COMMAND ${LAS_FXC} /nologo /O3 /WX /T ${kind}_5_0 /E ${name} /Vn g_${name} /Fh ${CMAKE_BINARY_DIR}/gen/ink_${name}.h ${CMAKE_SOURCE_DIR}/src/engine/ink.hlsl
        DEPENDS src/engine/ink.hlsl VERBATIM)
    list(APPEND shaders ${CMAKE_BINARY_DIR}/gen/ink_${name}.h)
endforeach()
foreach(s whole:vs tinted:ps hazed:ps bared:ps cleaned:ps patched:ps)
    string(REPLACE ":" ";" s ${s})
    list(GET s 0 name)
    list(GET s 1 kind)
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/gen/mask_${name}.h
        COMMAND ${LAS_FXC} /nologo /O3 /WX /T ${kind}_5_0 /E ${name} /Vn g_${name} /Fh ${CMAKE_BINARY_DIR}/gen/mask_${name}.h ${CMAKE_SOURCE_DIR}/src/engine/mask.hlsl
        DEPENDS src/engine/mask.hlsl VERBATIM)
    list(APPEND shaders ${CMAKE_BINARY_DIR}/gen/mask_${name}.h)
endforeach()
add_library(las_engine STATIC src/engine/timelineart.cpp src/engine/masks.cpp src/engine/ink.cpp src/engine/engine.cpp src/engine/compose.cpp src/engine/effects.cpp src/engine/caption.cpp ${shaders})
target_include_directories(las_engine PRIVATE ${CMAKE_BINARY_DIR}/gen)
target_include_directories(las_engine PUBLIC src/engine)
target_link_libraries(las_engine PUBLIC las_core las_text d3d11 d2d1 dwrite dxgi dxguid user32 dwmapi)
las_options(las_engine)
add_executable(engine_tests tests/engine_tests.cpp)
target_link_libraries(engine_tests PRIVATE las_engine d3dcompiler dbghelp)
target_compile_definitions(engine_tests PRIVATE LAS_FONT="${CMAKE_SOURCE_DIR}/res/fonts/Inter-")
las_options(engine_tests)
add_test(NAME engine COMMAND engine_tests)
add_executable(ink_tests tests/ink_tests.cpp)
target_link_libraries(ink_tests PRIVATE las_engine windowscodecs ole32)
las_options(ink_tests)
add_test(NAME ink COMMAND ink_tests)
add_executable(caption_tests tests/caption_tests.cpp)
target_link_libraries(caption_tests PRIVATE las_engine windowscodecs ole32)
target_compile_definitions(caption_tests PRIVATE LAS_ETALON="${CMAKE_SOURCE_DIR}/tests/etalon")
las_options(caption_tests)
add_test(NAME caption COMMAND caption_tests)

add_executable(picture_tests tests/picture_tests.cpp)
target_link_libraries(picture_tests PRIVATE las_engine windowscodecs ole32)
las_options(picture_tests)
add_test(NAME picture COMMAND picture_tests)

# Чтение видео: FFmpeg 9.1 (LGPL, отдельные библиотеки рядом с программой). Без Qt.
set(LAS_FFMPEG "$ENV{LASSUBBIK_FFMPEG}" CACHE PATH "Папка FFmpeg: bin, include, lib")
if(NOT LAS_FFMPEG)
    set(LAS_FFMPEG "D:/ByLaserbik/LasSubbik2-tools/ffmpeg" CACHE PATH "" FORCE)
endif()
file(TO_CMAKE_PATH "${LAS_FFMPEG}" LAS_FFMPEG)
if(NOT EXISTS "${LAS_FFMPEG}/include/libavformat/avformat.h")
    message(FATAL_ERROR "Нет FFmpeg в ${LAS_FFMPEG}: укажите папку в переменной LASSUBBIK_FFMPEG")
endif()
add_library(las_media STATIC src/media/flac.cpp src/media/reader.cpp src/media/picture.cpp src/media/sound.cpp src/media/lightcopy.cpp src/media/subs.cpp)
target_include_directories(las_media PUBLIC src/media)
target_include_directories(las_media SYSTEM PRIVATE ${LAS_FFMPEG}/include)
target_link_libraries(las_media PUBLIC las_core las_engine ${LAS_FFMPEG}/lib/avformat.lib ${LAS_FFMPEG}/lib/avcodec.lib ${LAS_FFMPEG}/lib/avutil.lib ${LAS_FFMPEG}/lib/swresample.lib d3d11 dxguid)
las_options(las_media)
foreach(n avformat-63 avcodec-63 avutil-61 swresample-7)
    configure_file(${LAS_FFMPEG}/bin/${n}.dll ${CMAKE_BINARY_DIR}/${n}.dll COPYONLY)
endforeach()
add_executable(media_tests tests/media_tests.cpp)
target_include_directories(media_tests SYSTEM PRIVATE ${LAS_FFMPEG}/include)
target_link_libraries(media_tests PRIVATE las_media las_engine)
# Папка кадров как видео: только процессор, без видеокарты
add_executable(frames_tests tests/frames_tests.cpp)
target_link_libraries(frames_tests PRIVATE las_media)
target_compile_definitions(frames_tests PRIVATE LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
target_include_directories(frames_tests SYSTEM PRIVATE ${LAS_FFMPEG}/include)
las_options(frames_tests)
add_test(NAME frames COMMAND frames_tests)
target_compile_definitions(media_tests PRIVATE LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
las_options(media_tests)
add_test(NAME media COMMAND media_tests)
# Вывод звука, сведение и часы просмотра
add_library(las_sound STATIC src/sound/output.cpp src/sound/transport.cpp src/sound/mixer.cpp src/sound/fadefx.cpp src/sound/meter.cpp src/sound/units.cpp src/sound/voicer.cpp src/sound/place.cpp src/sound/scene.cpp src/sound/better.cpp src/sound/chain.cpp src/sound/plug.cpp src/sound/plugs.cpp src/sound/plugscan.cpp src/sound/fit.cpp src/sound/wav.cpp src/sound/edits.cpp src/sound/separate.cpp src/sound/speech.cpp src/sound/helper.cpp src/sound/input.cpp src/sound/recorder.cpp src/sound/stretch.cpp src/sound/clipsound.cpp)
target_include_directories(las_sound SYSTEM PRIVATE third_party/signalsmith third_party/signalsmith/linear/include)
target_include_directories(las_sound PUBLIC src/sound)
target_link_libraries(las_sound PUBLIC las_core las_media ole32 avrt)
las_options(las_sound)
# Просмотр: кадры проекта по часам звука
add_library(las_player STATIC src/player/feed.cpp src/player/stage.cpp src/player/luts.cpp src/player/baker.cpp src/player/still.cpp src/player/reel.cpp src/player/pick.cpp src/player/fills.cpp src/player/shooter.cpp src/player/paints.cpp)
target_include_directories(las_player PUBLIC src/player)
target_link_libraries(las_player PUBLIC las_core las_media las_sound las_engine)
las_options(las_player)
# Миниатюры и волна для таймлайна
add_library(las_strips STATIC src/strips/strips.cpp)
target_include_directories(las_strips PUBLIC src/strips)
target_link_libraries(las_strips PUBLIC las_player windowscodecs ole32)
las_options(las_strips)
add_executable(strips_tests tests/strips_tests.cpp)
target_link_libraries(strips_tests PRIVATE las_strips)
target_compile_definitions(strips_tests PRIVATE LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe" LAS_FONT="${CMAKE_SOURCE_DIR}/res/fonts/Inter-")
las_options(strips_tests)
add_test(NAME strips COMMAND strips_tests)
add_executable(player_tests tests/player_tests.cpp)
target_link_libraries(player_tests PRIVATE las_player)
target_compile_definitions(player_tests PRIVATE LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe" LAS_FONT="${CMAKE_SOURCE_DIR}/res/fonts/Inter-Regular.ttf")
las_options(player_tests)
add_test(NAME player COMMAND player_tests)
add_executable(veil_tests tests/veil_tests.cpp)
target_link_libraries(veil_tests PRIVATE las_player)
las_options(veil_tests)
add_test(NAME veil COMMAND veil_tests)
add_executable(fills_tests tests/fills_tests.cpp)
target_link_libraries(fills_tests PRIVATE las_player)
target_compile_definitions(fills_tests PRIVATE LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
las_options(fills_tests)
add_test(NAME fills COMMAND fills_tests)
add_executable(paints_tests tests/paints_tests.cpp)
target_link_libraries(paints_tests PRIVATE las_player)
target_compile_definitions(paints_tests PRIVATE LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
las_options(paints_tests)
add_test(NAME paints COMMAND paints_tests)
# Рендер: кадры и звук в файл
add_library(las_render STATIC src/render/film.cpp src/render/outside.cpp src/render/outside.h src/render/original.cpp src/render/original.h src/render/tape.h src/render/soundtrack.cpp src/render/take.cpp src/render/cardcheck.cpp)
target_include_directories(las_render PUBLIC src/render)
target_include_directories(las_render SYSTEM PRIVATE ${LAS_FFMPEG}/include)
target_link_libraries(las_render PUBLIC las_player)
las_options(las_render)
add_executable(cardcheck_tests tests/cardcheck_tests.cpp)
target_link_libraries(cardcheck_tests PRIVATE las_render)
las_options(cardcheck_tests)
add_test(NAME cardcheck COMMAND cardcheck_tests)
add_executable(soundtrack_tests tests/soundtrack_tests.cpp)
target_link_libraries(soundtrack_tests PRIVATE las_render)
las_options(soundtrack_tests)
add_test(NAME soundtrack COMMAND soundtrack_tests)
# ffmpeg.exe с x264 и x265 — только для проверок: в сборку и репозиторий не входит. Нет его — эти проверки пропускаются
set(LAS_CODER "$ENV{LASSUBBIK_CODER}" CACHE FILEPATH "ffmpeg.exe с x264 и x265")
if(NOT LAS_CODER)
    set(LAS_CODER "D:/ByLaserbik/LasSubbik2-tools/ffmpeg-gpl/ffmpeg.exe" CACHE FILEPATH "" FORCE)
endif()
file(TO_CMAKE_PATH "${LAS_CODER}" LAS_CODER)
add_executable(film_tests tests/film_tests.cpp)
target_include_directories(film_tests SYSTEM PRIVATE ${LAS_FFMPEG}/include)
target_link_libraries(film_tests PRIVATE las_render)
target_compile_definitions(film_tests PRIVATE LAS_CODER_EXE="${LAS_CODER}" LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
las_options(film_tests)
add_test(NAME film COMMAND film_tests)
add_executable(take_tests tests/take_tests.cpp)
target_include_directories(take_tests SYSTEM PRIVATE ${LAS_FFMPEG}/include)
target_link_libraries(take_tests PRIVATE las_render)
target_compile_definitions(take_tests PRIVATE LAS_CODER_EXE="${LAS_CODER}" LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
las_options(take_tests)
add_test(NAME take COMMAND take_tests)
add_executable(transport_tests tests/transport_tests.cpp)
target_link_libraries(transport_tests PRIVATE las_sound)
las_options(transport_tests)
add_test(NAME transport COMMAND transport_tests)
add_executable(light_tests tests/light_tests.cpp)
target_link_libraries(light_tests PRIVATE las_media)
target_compile_definitions(light_tests PRIVATE LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
las_options(light_tests)
add_test(NAME light COMMAND light_tests)
# Сведение: баланс, «только эта», каналы, уровни, громкость LUFS
add_executable(mix_tests tests/mix_tests.cpp)
target_link_libraries(mix_tests PRIVATE las_sound)
target_compile_definitions(mix_tests PRIVATE LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
las_options(mix_tests)
add_test(NAME mix COMMAND mix_tests)
add_executable(place_tests tests/place_tests.cpp)
target_link_libraries(place_tests PRIVATE las_sound)
target_compile_definitions(place_tests PRIVATE LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
las_options(place_tests)
add_test(NAME place COMMAND place_tests)
add_executable(better_tests tests/better_tests.cpp)
target_link_libraries(better_tests PRIVATE las_sound)
target_compile_definitions(better_tests PRIVATE LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
las_options(better_tests)
add_test(NAME better COMMAND better_tests)
# Запись: место на таймлайне, расхождение часов, потери, сбои
add_executable(record_tests tests/record_tests.cpp)
target_link_libraries(record_tests PRIVATE las_sound winmm)
las_options(record_tests)
add_test(NAME record COMMAND record_tests)
# Эффекты звука: расчёт, цепочки, задержки, «Громкость −14»
add_executable(fx_tests tests/fx_tests.cpp)
target_link_libraries(fx_tests PRIVATE las_sound)
las_options(fx_tests)
add_test(NAME fx COMMAND fx_tests)
# Разовые эффекты в файлах: готовый звук, досчёт в фоне, просмотр и готовое видео
add_executable(bake_tests tests/bake_tests.cpp)
target_link_libraries(bake_tests PRIVATE las_sound)
las_options(bake_tests)
add_test(NAME bake COMMAND bake_tests)
add_executable(separate_tests tests/separate_tests.cpp)
target_link_libraries(separate_tests PRIVATE las_sound)
las_options(separate_tests)
add_test(NAME separate COMMAND separate_tests)
add_executable(sound_tests tests/sound_tests.cpp)
target_link_libraries(sound_tests PRIVATE las_media)
target_compile_definitions(sound_tests PRIVATE LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
las_options(sound_tests)
add_test(NAME sound COMMAND sound_tests)
add_executable(compose_tests tests/compose_tests.cpp)
target_include_directories(compose_tests SYSTEM PRIVATE ${LAS_FFMPEG}/include)
target_link_libraries(compose_tests PRIVATE las_media)
target_compile_definitions(compose_tests PRIVATE LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
las_options(compose_tests)
add_test(NAME compose COMMAND compose_tests)

# Сторож: снимает дамп при падении (Crashpad), замечает зависание
set(CRASHPAD_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(CRASHPAD_ENABLE_INSTALL_DEV OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/crashpad EXCLUDE_FROM_ALL SYSTEM)
add_library(las_guard STATIC src/guard/guard.cpp)
target_include_directories(las_guard PUBLIC src/guard)
target_link_libraries(las_guard PUBLIC las_core PRIVATE crashpad_client wer)
add_executable(LasSubbik2Guard WIN32 src/guard/main.cpp src/app/app.rc src/app/app.manifest)
target_link_libraries(LasSubbik2Guard PRIVATE las_core crashpad_handler_lib crashpad_client crashpad_tools)
target_link_options(LasSubbik2Guard PRIVATE /INCREMENTAL:NO /OPT:REF /OPT:ICF)
foreach(t las_guard LasSubbik2Guard)
    las_options(${t})
    target_include_directories(${t} SYSTEM PRIVATE third_party/crashpad third_party/crashpad/third_party/mini_chromium/mini_chromium)
endforeach()
add_custom_command(TARGET LasSubbik2Guard POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:crashpad_wer> $<TARGET_FILE_DIR:LasSubbik2Guard>)
add_dependencies(LasSubbik2Guard crashpad_wer)

# Плагины VST3: каждый — в своём процессе-помощнике
set(vst3 third_party/vst3)
set(vst3src ${vst3}/public.sdk/source)
add_library(las_vst3 STATIC ${vst3}/pluginterfaces/base/coreiids.cpp ${vst3}/pluginterfaces/base/funknown.cpp ${vst3}/pluginterfaces/base/ustring.cpp ${vst3}/pluginterfaces/base/conststringtable.cpp
    ${vst3}/base/source/baseiids.cpp ${vst3}/base/source/fbuffer.cpp ${vst3}/base/source/fdebug.cpp ${vst3}/base/source/fobject.cpp ${vst3}/base/source/fstreamer.cpp ${vst3}/base/source/fstring.cpp
    ${vst3}/base/source/timer.cpp ${vst3}/base/source/updatehandler.cpp ${vst3}/base/thread/source/flock.cpp ${vst3}/base/thread/source/fcondition.cpp
    ${vst3src}/common/commoniids.cpp ${vst3src}/common/commonstringconvert.cpp ${vst3src}/common/memorystream.cpp ${vst3src}/common/threadchecker_win32.cpp ${vst3src}/vst/vstinitiids.cpp ${vst3src}/vst/utility/stringconvert.cpp
    ${vst3src}/vst/hosting/connectionproxy.cpp ${vst3src}/vst/hosting/eventlist.cpp ${vst3src}/vst/hosting/hostclasses.cpp ${vst3src}/vst/hosting/module.cpp ${vst3src}/vst/hosting/module_win32.cpp
    ${vst3src}/vst/hosting/parameterchanges.cpp ${vst3src}/vst/hosting/pluginterfacesupport.cpp ${vst3src}/vst/hosting/plugprovider.cpp ${vst3src}/vst/hosting/processdata.cpp)
target_include_directories(las_vst3 SYSTEM PUBLIC ${vst3})
target_compile_definitions(las_vst3 PUBLIC RELEASE=1 NOMINMAX PRIVATE UNICODE _UNICODE)
target_compile_options(las_vst3 PRIVATE /utf-8 /W0)
set_target_properties(las_vst3 PROPERTIES CXX_STANDARD 17)      # с C++20 набор сам не собирается
add_executable(LasSubbik2Plug WIN32 src/plug/main.cpp src/plug/host.cpp src/app/app.rc src/app/app.manifest)
target_include_directories(LasSubbik2Plug PRIVATE src/plug)
target_link_libraries(LasSubbik2Plug PRIVATE las_core las_vst3 avrt dwmapi ole32 shell32 user32)
las_options(LasSubbik2Plug)
# Пробные плагины для проверок; в программу не входят
foreach(p Probe:0 ProbeCrash:1 ProbeHang:2)
    string(REPLACE ":" ";" p ${p})
    list(GET p 0 name)
    list(GET p 1 bad)
    add_library(${name} MODULE tests/plugins/probe.cpp ${vst3src}/main/dllmain.cpp ${vst3src}/main/pluginfactory.cpp ${vst3src}/vst/vstcomponentbase.cpp ${vst3src}/common/pluginview.cpp
        ${vst3src}/vst/vstsinglecomponenteffect.cpp ${vst3src}/vst/vstparameters.cpp ${vst3src}/vst/vstbus.cpp)
    target_link_libraries(${name} PRIVATE las_vst3 user32 gdi32)
    target_compile_definitions(${name} PRIVATE LAS_BAD=${bad} UNICODE _UNICODE)
    target_compile_options(${name} PRIVATE /utf-8 /W0)
    set_target_properties(${name} PROPERTIES CXX_STANDARD 17 SUFFIX .vst3 LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/plugins)
endforeach()
add_executable(vst_tests tests/vst_tests.cpp)
target_link_libraries(vst_tests PRIVATE las_sound user32 gdi32)
las_options(vst_tests)
add_dependencies(vst_tests LasSubbik2Plug Probe ProbeCrash ProbeHang)
add_test(NAME vst COMMAND vst_tests)

# Нейросети — в своём помощнике. ONNX Runtime 1.30.1 из пакета Microsoft Windows ML 2.6.93
set(LAS_WINML "$ENV{LASSUBBIK_WINML}" CACHE PATH "Папка Windows ML: bin, include, lib")
if(NOT LAS_WINML)
    set(LAS_WINML "D:/ByLaserbik/LasSubbik2-tools/winml" CACHE PATH "" FORCE)
endif()
file(TO_CMAKE_PATH "${LAS_WINML}" LAS_WINML)
if(NOT EXISTS "${LAS_WINML}/include/onnxruntime_cxx_api.h")
    message(FATAL_ERROR "Нет Windows ML в ${LAS_WINML}: укажите папку в переменной LASSUBBIK_WINML")
endif()
# llama.cpp b13718, готовая сборка с Vulkan: помощник загружает её библиотеки сам, поэтому нужны только заголовки
set(LAS_LLAMA "$ENV{LASSUBBIK_LLAMA}" CACHE PATH "Папка llama.cpp: bin")
if(NOT LAS_LLAMA)
    set(LAS_LLAMA "D:/ByLaserbik/LasSubbik2-tools/llama" CACHE PATH "" FORCE)
endif()
file(TO_CMAKE_PATH "${LAS_LLAMA}" LAS_LLAMA)
if(NOT EXISTS "${LAS_LLAMA}/bin/llama.dll")
    message(FATAL_ERROR "Нет llama.cpp в ${LAS_LLAMA}: укажите папку в переменной LASSUBBIK_LLAMA")
endif()
file(GLOB LAS_LLAMA_CPU RELATIVE ${LAS_LLAMA}/bin ${LAS_LLAMA}/bin/ggml-cpu-*.dll)
foreach(n llama.dll mtmd.dll ggml.dll ggml-base.dll libomp.dll ${LAS_LLAMA_CPU})
    configure_file(${LAS_LLAMA}/bin/${n} ${CMAKE_BINARY_DIR}/llama/${n} COPYONLY)
endforeach()
# Видеокарта — отдельно: на процессоре её библиотека не загружается
configure_file(${LAS_LLAMA}/bin/ggml-vulkan.dll ${CMAKE_BINARY_DIR}/llama/vulkan/ggml-vulkan.dll COPYONLY)
add_executable(LasSubbik2Neuro WIN32 src/neuro/main.cpp src/neuro/net.cpp src/neuro/ownlayers.cpp src/neuro/statescan.cpp src/neuro/fourdims.cpp src/neuro/talk.cpp src/app/app.rc src/app/app.manifest)
target_include_directories(LasSubbik2Neuro SYSTEM PRIVATE ${LAS_WINML}/include third_party/llama/include)
target_link_libraries(LasSubbik2Neuro PRIVATE ${LAS_WINML}/lib/onnxruntime.lib dxgi)
las_options(LasSubbik2Neuro)
configure_file(${LAS_WINML}/bin/onnxruntime.dll ${CMAKE_BINARY_DIR}/onnxruntime.dll COPYONLY)
configure_file(${LAS_WINML}/bin/DirectML.dll ${CMAKE_BINARY_DIR}/DirectML.dll COPYONLY)
configure_file(res/models/silero_vad.onnx ${CMAKE_BINARY_DIR}/silero_vad.onnx COPYONLY)
add_executable(speech_tests tests/speech_tests.cpp)
target_link_libraries(speech_tests PRIVATE las_sound sapi)
las_options(speech_tests)
add_dependencies(speech_tests LasSubbik2Neuro)
add_test(NAME speech COMMAND speech_tests)
# Со стороны программы: очередь, выгрузка, повтор на процессоре
add_library(las_neuro STATIC src/neuro/bench.cpp src/neuro/statescan.cpp src/neuro/cleaner.cpp src/neuro/rows.cpp src/neuro/spoken.cpp src/neuro/dictation.cpp src/neuro/online.cpp src/neuro/tongue.cpp src/neuro/eyes.cpp src/neuro/burnedfind.cpp src/neuro/eraser.cpp src/neuro/painter.cpp src/neuro/refiner.cpp src/neuro/splitter.cpp src/neuro/whospeaks.cpp src/neuro/follower.cpp src/neuro/holder.cpp)
target_include_directories(las_neuro PUBLIC src/neuro)
target_link_libraries(las_neuro PUBLIC las_core las_sound las_hear)
las_options(las_neuro)
add_executable(neuro_tests tests/neuro_tests.cpp)
target_link_libraries(neuro_tests PRIVATE las_neuro shell32)
las_options(neuro_tests)
add_dependencies(neuro_tests LasSubbik2Neuro)
add_test(NAME neuro COMMAND neuro_tests)
add_executable(spoken_tests tests/spoken_tests.cpp)
target_link_libraries(spoken_tests PRIVATE las_neuro)
las_options(spoken_tests)
add_dependencies(spoken_tests LasSubbik2Neuro)
add_test(NAME spoken COMMAND spoken_tests)
add_executable(dictation_tests tests/dictation_tests.cpp)
target_link_libraries(dictation_tests PRIVATE las_neuro sapi)
las_options(dictation_tests)
add_dependencies(dictation_tests LasSubbik2Neuro)
add_test(NAME dictation COMMAND dictation_tests)
add_executable(online_tests tests/online_tests.cpp)
target_link_libraries(online_tests PRIVATE las_neuro)
las_options(online_tests)
add_test(NAME online COMMAND online_tests)
add_executable(tongue_tests tests/tongue_tests.cpp)
target_link_libraries(tongue_tests PRIVATE las_neuro)
las_options(tongue_tests)
add_dependencies(tongue_tests LasSubbik2Neuro)
add_test(NAME tongue COMMAND tongue_tests)
add_executable(eyes_tests tests/eyes_tests.cpp)
target_link_libraries(eyes_tests PRIVATE las_neuro)
las_options(eyes_tests)
add_dependencies(eyes_tests LasSubbik2Neuro)
add_test(NAME eyes COMMAND eyes_tests)
add_executable(burnedfind_tests tests/burnedfind_tests.cpp)
target_link_libraries(burnedfind_tests PRIVATE las_neuro las_player dxgi)
las_options(burnedfind_tests)
add_dependencies(burnedfind_tests LasSubbik2Neuro)
add_test(NAME burnedfind COMMAND burnedfind_tests)
add_executable(who_tests tests/who_tests.cpp)
target_link_libraries(who_tests PRIVATE las_neuro)
las_options(who_tests)
add_dependencies(who_tests LasSubbik2Neuro)
add_test(NAME who COMMAND who_tests)
add_executable(follower_tests tests/follower_tests.cpp)
target_link_libraries(follower_tests PRIVATE las_neuro)
las_options(follower_tests)
add_dependencies(follower_tests LasSubbik2Neuro)
add_test(NAME follower COMMAND follower_tests)
add_executable(holder_tests tests/holder_tests.cpp)
target_link_libraries(holder_tests PRIVATE las_neuro)
las_options(holder_tests)
add_dependencies(holder_tests LasSubbik2Neuro)
add_test(NAME holder COMMAND holder_tests)
# Настоящая LaMa: только вручную, модель 208 МБ
add_executable(eraser_tests tests/eraser_tests.cpp)
target_link_libraries(eraser_tests PRIVATE las_neuro)
las_options(eraser_tests)
add_dependencies(eraser_tests LasSubbik2Neuro)
# Настоящий ProPainter: тоже вручную
add_executable(painter_tests tests/painter_tests.cpp)
target_link_libraries(painter_tests PRIVATE las_neuro)
las_options(painter_tests)
add_dependencies(painter_tests LasSubbik2Neuro)
add_executable(refiner_tests tests/refiner_tests.cpp)
target_link_libraries(refiner_tests PRIVATE las_neuro)
las_options(refiner_tests)
add_dependencies(refiner_tests LasSubbik2Neuro)
# Настоящий BandIt v2: вручную
add_executable(splitter_tests tests/voicesplit_tests.cpp)
target_link_libraries(splitter_tests PRIVATE las_neuro)
target_compile_definitions(splitter_tests PRIVATE LAS_NEURO)
las_options(splitter_tests)
add_dependencies(splitter_tests LasSubbik2Neuro)
add_executable(cleaner_tests tests/cleanvoice_tests.cpp)
target_link_libraries(cleaner_tests PRIVATE las_neuro)
target_compile_definitions(cleaner_tests PRIVATE LAS_NEURO)
las_options(cleaner_tests)
add_dependencies(cleaner_tests LasSubbik2Neuro)

# Окно на Qt. Версия закреплена: 6.12 — последняя, что работает на Windows 10.
find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS Widgets Svg LinguistTools Test)
qt_standard_project_setup()
qt_add_library(las_app STATIC
    src/app/theme.cpp src/app/theme.h src/app/motion.cpp src/app/motion.h
    src/app/controls.cpp src/app/controls.h
    src/app/popup.cpp src/app/popup.h
    src/app/engineview.cpp src/app/engineview.h
    src/app/player.cpp src/app/player.h
    src/app/fileimport.cpp src/app/fileimport.h
    src/app/frame.cpp src/app/frame.h
    src/app/commands.cpp src/app/commands.h
    src/app/settings.cpp src/app/settings.h
    src/app/toasts.cpp src/app/toasts.h
    src/app/tabs.cpp src/app/tabs.h
    src/app/timeline.cpp src/app/timeline.h src/app/timelinepanel.cpp src/app/timelinepanel.h
    src/app/dialog.cpp src/app/dialog.h
    src/app/startscreen.cpp src/app/startscreen.h
    src/app/historywindow.cpp src/app/historywindow.h
    src/app/settingswindow.cpp src/app/settingswindow.h
    src/app/workspace.cpp src/app/workspace.h
    src/app/mainwindow.cpp src/app/mainwindow.h
    src/app/single.cpp src/app/single.h src/start/handoff.cpp src/start/handoff.h
    src/app/updates.cpp src/app/updates.h
    src/app/about.cpp src/app/about.h src/app/guide.cpp src/app/guide.h src/app/guidework.cpp src/app/secondwork.cpp src/app/secondview.h src/app/cardwindow.cpp src/app/cardwindow.h src/app/oldwork.cpp
    src/app/helppage.cpp src/app/helppage.h
    src/app/report.cpp src/app/report.h
    src/app/reportwindow.cpp src/app/reportwindow.h src/app/homemove.cpp src/app/homemove.h
    src/app/computer.cpp src/app/computer.h
    src/app/tasks.cpp src/app/tasks.h
    src/app/http.cpp src/app/http.h
    src/app/unzip.cpp src/app/unzip.h
    src/app/notify.cpp src/app/notify.h
    src/app/library.cpp src/app/library.h
    src/app/lightcopies.cpp src/app/lightcopies.h
    src/app/catalog.cpp src/app/catalog.h
    src/app/collect.cpp src/app/collect.h
    src/app/fileswork.cpp
    src/app/loudfit.cpp src/app/loudfit.h
    src/app/board.cpp src/app/board.h
    src/app/soundtab.cpp src/app/soundtab.h
    src/app/protab.cpp src/app/protab.h
    src/app/soundwork.cpp src/app/placework.cpp src/app/placepopup.cpp src/app/voicewindow.cpp src/app/scenewindow.cpp src/app/scenework.cpp src/app/betterwindow.cpp src/app/betterwork.cpp src/app/splitwork.cpp src/app/followwork.cpp src/app/subswork.cpp src/app/bindmenu.cpp src/app/bindmenu.h src/app/autosubswork.cpp src/app/readwork.cpp src/app/burnwindow.cpp src/app/burnwork.cpp src/app/erasework.cpp src/app/whowork.cpp src/app/keywindow.cpp src/app/translatewindow.cpp src/app/translatework.cpp src/app/servicewire.cpp src/app/captionwork.cpp src/app/checker.cpp src/app/checker.h src/app/spellwindow.cpp src/app/spellwindow.h src/app/spellwork.cpp src/app/subsin.cpp src/app/subsin.h src/app/personwindow.cpp src/app/personwindow.h src/app/colorpopup.cpp src/app/colorpopup.h src/app/animpopup.cpp src/app/placepopup.cpp src/app/voicewindow.cpp src/app/animpopup.h src/app/looktab.cpp src/app/looktab.h src/app/decortab.cpp src/app/decortab.h src/app/decorwork.cpp src/app/cleantab.cpp src/app/cleanwork.cpp src/app/cutwork.cpp src/app/smallpic.cpp src/app/smallpic.h src/app/coverwindow.cpp src/app/coverwindow.h src/app/penbar.cpp src/app/penbar.h src/app/gradientpopup.cpp src/app/gradientpopup.h src/app/fxlist.cpp src/app/procue.cpp src/app/procue.h src/app/propicture.cpp src/app/propicture.h src/app/cueeditor.cpp src/app/cueeditor.h src/app/cuelist.cpp src/app/cuelist.h
    src/app/prowork.cpp src/app/presetwork.cpp src/app/fontshop.cpp src/app/fontshop.h src/app/fontwindow.cpp src/app/fontwindow.h src/app/fontwork.cpp src/app/fontload.cpp
    src/app/keywindows.cpp src/app/keywindows.h
    src/app/timelinekeys.cpp
    src/app/comptabs.cpp src/app/comptabs.h
    src/app/compwork.cpp
    src/app/fxwindow.cpp src/app/fxwindow.h
    src/app/fxwork.cpp
    src/app/onewindow.cpp src/app/onewindow.h
    src/app/onework.cpp
    src/app/renderwindow.cpp src/app/renderwindow.h src/app/renderwork.cpp src/app/beforewindow.cpp src/app/beforewindow.h src/app/offwindow.cpp src/app/offwindow.h src/app/taskbar.cpp src/app/taskbar.h
    src/app/voiceover.cpp src/app/voiceover.h
    src/app/cards.cpp src/app/cards.h
    src/app/diskpages.cpp src/app/diskpages.h
    src/app/options.cpp src/app/options.h
    src/app/audiodevices.cpp src/app/audiodevices.h
    src/app/settingspages.cpp src/app/settingspages.h
    src/app/keyspage.cpp src/app/keyspage.h
    src/app/settingsfile.cpp src/app/settingsfile.h
    src/app/app.cpp src/app/app.h
    src/app/sheets.cpp src/app/sheets.h)
target_include_directories(las_app PUBLIC src/app src/guard src/start ${CMAKE_BINARY_DIR}/gen)
target_link_libraries(las_app PUBLIC las_core las_engine las_player las_render las_strips las_media Qt6::Widgets Qt6::Svg dwmapi shell32 shcore winhttp ole32 las_spell las_neuro PRIVATE crashpad_zlib)
target_include_directories(las_app SYSTEM PRIVATE third_party/crashpad)
target_compile_definitions(las_app PRIVATE LAS_VERSION="${PROJECT_VERSION}")
las_options(las_app)

# Надписи: res/i18n/*.ts, по имени надписи
set(LAS_QM "${CMAKE_BINARY_DIR}/i18n/lassubbik_ru.qm")
add_custom_command(OUTPUT "${LAS_QM}"
    COMMAND Qt6::lrelease -silent "${CMAKE_SOURCE_DIR}/res/i18n/lassubbik_ru.ts" -qm "${LAS_QM}"
    DEPENDS "${CMAKE_SOURCE_DIR}/res/i18n/lassubbik_ru.ts" VERBATIM)
qt_add_resources(las_app las_i18n PREFIX /i18n BASE "${CMAKE_BINARY_DIR}/i18n" FILES "${LAS_QM}")
file(GLOB LAS_RES CONFIGURE_DEPENDS res/icons/*.svg res/fonts/* res/catalog/*)
file(GLOB LAS_GUIDE CONFIGURE_DEPENDS res/guide/*)
qt_add_resources(las_app las_res PREFIX / BASE res FILES ${LAS_RES} res/whatsnew.md res/licenses/list.txt ${LAS_GUIDE})

qt_add_executable(LasSubbik2 WIN32 src/app/main.cpp src/app/app.rc src/app/app.manifest)
target_link_libraries(LasSubbik2 PRIVATE las_app las_guard)
target_compile_definitions(LasSubbik2 PRIVATE LAS_VERSION="${PROJECT_VERSION}")
add_dependencies(LasSubbik2 LasSubbik2Guard LasSubbik2Start LasSubbik2Plug LasSubbik2Neuro)
las_options(LasSubbik2)

# Проверка кнопок и окон. Снимки листов — без показа на экране.
add_executable(app_tests tests/app_tests.cpp)
target_link_libraries(app_tests PRIVATE las_app Qt6::Test)
target_compile_definitions(app_tests PRIVATE LAS_SOURCE="${CMAKE_SOURCE_DIR}")
las_options(app_tests)
add_test(NAME app COMMAND app_tests)
set_tests_properties(app PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")

# Главное окно целиком. Идёт на отдельном невидимом рабочем столе Windows: экран не занимает.
qt_add_executable(window_tests tests/window_tests.cpp tests/split_window_tests.cpp tests/places_window_tests.cpp tests/better_window_tests.cpp tests/guide_window_tests.cpp tests/walk_window_tests.cpp tests/follow_window_tests.cpp tests/report_window_tests.cpp tests/task_window_tests.cpp tests/settings_window_tests.cpp tests/update_window_tests.cpp tests/player_window_tests.cpp tests/decor_window_tests.cpp tests/clean_window_tests.cpp tests/spell_window_tests.cpp tests/autosubs_window_tests.cpp tests/read_window_tests.cpp tests/burned_window_tests.cpp tests/erase_window_tests.cpp tests/render_window_tests.cpp tests/long_window_tests.cpp tests/busy_window_tests.cpp src/app/app.manifest)
# Архивы: свой ZIP64 читается обратно, испорченный не роняет программу
add_executable(unzip_tests tests/unzip_tests.cpp src/app/unzip.cpp)
target_include_directories(unzip_tests PRIVATE src/app)
target_include_directories(unzip_tests SYSTEM PRIVATE third_party/crashpad)
target_link_libraries(unzip_tests PRIVATE las_core crashpad_zlib)
las_options(unzip_tests)
add_test(NAME unzip COMMAND unzip_tests)
target_link_libraries(window_tests PRIVATE las_app Qt6::Test dbghelp ws2_32 d3d11 dxgi)
target_compile_definitions(window_tests PRIVATE LAS_SOURCE="${CMAKE_SOURCE_DIR}" LAS_FFMPEG_EXE="${LAS_FFMPEG}/bin/ffmpeg.exe")
las_options(window_tests)
# Вместо программы и обновлятора: записывает, с чем позвали
add_executable(start_probe WIN32 tests/start_probe.cpp)
set_target_properties(start_probe PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
target_compile_options(start_probe PRIVATE /utf-8 /W4 /WX)
target_compile_definitions(start_probe PRIVATE UNICODE _UNICODE)
add_dependencies(window_tests LasSubbik2 start_probe Probe)
add_test(NAME window COMMAND window_tests)

# Сторож: программа падает и зависает по-настоящему, окон на экране нет
add_executable(guard_tests tests/guard_tests.cpp src/app/app.manifest)
target_link_libraries(guard_tests PRIVATE las_guard)
las_options(guard_tests)
add_dependencies(guard_tests LasSubbik2Guard)
add_test(NAME guard COMMAND guard_tests)
