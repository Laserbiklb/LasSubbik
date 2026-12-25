#pragma once
// Чего не хватит готовому ролику: какие файлы, плагины и шрифты ему нужны. Лист WinBefore, глава «Рендер».
// Диск, плагины и шрифты Windows здесь не трогаются: есть ли всё это на месте, смотрит окно.
#include "project.h"
#include <set>

namespace core {

struct RenderNeeds {
    std::vector<Media> files;                      // видео, звук, картинки и .cube, без повторов
    struct Plugin {
        std::string cid, path, name;
        Id owner;                                  // клип, дорожка; у общего выхода — номер настроек
        int id = 0;                                // который в цепочке
        bool inner = false;                        // внутри составного клипа
        std::string track;                         // чей звук; пусто — весь ролик
    };
    std::vector<Plugin> plugins;                   // включённые; один и тот же на разных дорожках — несколько раз
    std::set<std::string> fonts;
    // Ответа не ждут
    bool solo = false;                             // где-то включена «только эта»
    std::vector<std::string> deaf;                 // дорожки, где шумодав без образца шума
    bool cover = false;                            // обложка включена и войдёт в ролик
    std::string coverPath;                         // пусто — картинка не выбрана
};
// Только то, что видно и слышно от from до to. subs — субтитры в картинке; cover — ролик целиком
RenderNeeds renderNeeds(const Project &p, std::int64_t from, std::int64_t to, bool subs, bool cover);

}  // namespace core
