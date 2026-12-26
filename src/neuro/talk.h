#pragma once
// Нейросеть, которая читает и пишет текст (llama.cpp, файлы .gguf); может ещё и слушать. Живёт в помощнике.
// Библиотеки лежат рядом с программой, в папке llama, и загружаются при первой надобности.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <windows.h>

class Talk {
public:
    struct Setup { std::string text, sound, card; int threads = 0, room = 0; };        // sound и card — пусто: не слушает, считает процессор; room — меток всего
    Talk(const Setup &s, HANDLE stop);             // не вышло — std::runtime_error
    ~Talk();
    // Новый вопрос. Там, где в тексте «<|звук|>», встанет звук (моно 16 кГц). Ответ — на сколько кусков разбит вопрос
    std::uint32_t ask(const std::string &text, const std::vector<float> &sound, std::uint32_t most);
    std::uint32_t read();                          // прочитать следующий кусок; ответ — сколько осталось
    // Написать ещё до count меток. false — договорила
    bool write(std::uint32_t count, std::string &text);

private:
    struct Inside;
    std::unique_ptr<Inside> m;
};
