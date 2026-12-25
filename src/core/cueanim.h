#pragma once
// Анимации надписи: появление, исчезание и всё время. Движение — как в старой программе, без округлений.
// Глава «Субтитры», «Анимации»; названия — глава «Цвет, анимации…».
#include "cuestyle.h"

namespace core {

// Номера лежат в файле проекта: новые — только в конец. Исчезание — то же движение, проигранное назад
enum class Enter { None, Fade, ZoomIn, ZoomOut, Spring, Up, Down, Left, Right, Spin, Blur, Type, Letters, Words, Cursor, Drop, Scatter, Shuffle, Neon, Punch,
                  Wipe, WipeLeft, WipeUp, WipeDown, WipeMiddle, Fall, Lift, Count };
enum class Around { None, Pulse, Shake, Swing, Bounce, Spin, Float, Wave, Jitter, Blink, Glow, Rainbow, Neon, Colors, Count };
enum class AnimPart { In, Out, Loop };
const std::vector<int> &animKinds(AnimPart part);  // по порядку плиток, первая — «Нет»
int &animOf(CueStyle &s, AnimPart part);

// Что делать с каждой буквой
enum class Spell { None, Type, Rise, Words, Cursor, Drop, Fall, Lift, Scatter, Shuffle, Wave, Jitter, Rainbow, Colors };
struct Motion {
    double scale = 1, dx = 0, dy = 0, turn = 0, alpha = 1, blur = 0;       // сдвиг и размытие — в единицах кадра, turn — градусы
    double open = 1;                               // шторка: какая часть открыта
    Enter from = Enter::Wipe;
    Spell spell = Spell::None;
    double value = 0;                              // момент букв
    double glow = -1;                              // «Мерцание»: сила сияния, %; −1 — своя
    bool still() const { return *this == Motion(); }
    bool operator==(const Motion &) const = default;
};
struct Timing { double in = 0, out = 0, length = 0; };         // мс
Timing timingOf(const CueStyle &s, double length);             // каждое — не дольше половины реплики и не короче 40 мс
enum Parts { kIn = 1, kOut = 2, kLoop = 4, kAllParts = 7 };
Motion motionAt(const CueStyle &s, const Timing &t, double at, int parts = kAllParts);       // at — мс от начала
bool animated(const CueStyle &s);

// Буквы одной надписи: i — которая по счёту, без пробелов; word — её слово. Одинаковый миг — одинаковый вид
struct LetterMove { bool seen = true, cursor = false; double dx = 0, dy = 0, turn = 0, size = 1; std::string tint; };       // сдвиг — в долях размера букв
class LetterMoves {
public:
    LetterMoves(Spell spell, double value, int letters, int words);
    LetterMove at(int i, int word) const;

private:
    Spell m_spell;
    double m_value;
    int m_letters, m_words;
    std::vector<int> m_order;                      // «Вразнобой»: которой по счёту появится
};

}  // namespace core
