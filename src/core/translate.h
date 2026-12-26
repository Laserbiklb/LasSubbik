#pragma once
// Перевод субтитров: какие реплики переводятся, разметка слов для переводчика и обратно, части для чата, вставка. Глава «Автосубтитры и перевод».
#include "project.h"
#include "richtext.h"

namespace core {

struct CueToTranslate {
    Id id;
    int number = 0;                                // место в списке реплик, с 1
    RichText from;                                 // оригинал, если он есть, иначе текст
    std::string was;                               // какой была реплика: изменилась — перевод не вставляется
};
struct ToTranslate {
    std::vector<CueToTranslate> cues;              // без запертых и пустых
    std::vector<std::string> all;                  // весь список по порядку, без разметки: соседние реплики — подсказка переводчику
};
ToTranslate toTranslate(const Project &view);
std::string printOf(const Cue &c);                 // текст с оформлением слов: для сравнения
// До count мест перед репликой number; пустые выброшены
std::string before(const ToTranslate &t, int number, int count);

// Разметка: b, i, u, s, font color, span id="k1" — остальное оформление; буквы < > & — кодами.
// breaks — перенос строки тегом br, иначе реплика уходит одной строкой
std::string markupOf(const RichText &t, bool breaks);
RichText fromMarkup(std::string_view s, const RichText &from);     // from — что отправляли: по нему узнаётся span

// Чат: части до 100 реплик и 7000 знаков; места в списке cues
std::vector<std::vector<std::size_t>> chatParts(const std::vector<CueToTranslate> &cues);
struct ChatRules { std::string how, format, tags, part; };         // part — «Это часть {k} из {n}…»
std::string chatText(const std::vector<CueToTranslate> &part, int k, int n, const ChatRules &rules);
struct ChatAnswer { std::vector<std::pair<std::size_t, RichText>> found; std::vector<int> missing; };      // место в части; номера без ответа
ChatAnswer readChat(std::string_view answer, const std::vector<CueToTranslate> &part);

// Нейросеть на этом компьютере (Hy-MT3): по реплике за раз, around — с тремя прежними для смысла
std::string questionFor(const ToTranslate &t, const CueToTranslate &c, bool around = true);
RichText readAnswer(std::string_view answer, const RichText &from);        // без пояснений, кавычек вокруг и пустых строк; строк — как в оригинале
bool strayed(std::string_view answer, const RichText &from);           // в ответе чужое: пересказ соседей, служебная пометка, слово из двух алфавитов

struct Translated { Id id; std::string was; RichText text; };
struct PlacedTranslation { Project project; int done = 0, skipped = 0; };
PlacedTranslation placeTranslated(const Project &view, const std::vector<Translated> &all);

}  // namespace core
