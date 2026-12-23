#pragma once
// Скачивание больших файлов: несколько потоков, докачка с того же места, запасные адреса, контрольная сумма.
// Сеть — за интерфейсом Http: в программе её даёт Windows, в проверках — подделка.
#include "files.h"
#include <functional>
#include <stop_token>
#include <vector>

namespace core {

struct RemoteFile {
    std::string name;                         // путь внутри папки модели, «/» между папками
    std::uint64_t size = 0;
    std::string sha256;
    std::vector<std::string> urls;            // по очереди: основной, зеркало, запасной
};

class Http {
public:
    struct Reply {
        int code = 0;                         // 0 — связи нет
        std::uint64_t total = 0;              // размер всего файла по словам сервера, 0 — не сказал
        bool cut = false;                     // начало пришло, а дальше оборвалось
    };
    using Sink = std::function<bool(const char *, std::size_t)>;  // false — больше не нужно
    virtual ~Http() = default;
    // Байты [from, to). Без докачки сервер отвечает 200 и шлёт с начала: head узнаёт это до первого байта
    virtual Reply get(const std::string &url, std::uint64_t from, std::uint64_t to, const std::function<bool(const Reply &)> &head, const Sink &sink, std::stop_token stop) = 0;
};

enum class Fetch { Done, Stopped, Offline, Refused, NoSpace, BadSum, Disk };

struct FetchOptions {
    int threads = 4;
    std::vector<int> waits{2000, 5000, 15000, 30000};  // перед новыми попытками, мс
    std::uint64_t reserve = 1ull << 30;       // столько на диске должно остаться
    std::uint64_t piece = 0;                  // размер куска, 0 — сам
    std::function<std::uint64_t(const fs::path &)> freeSpace;  // для проверок
};

struct FetchResult {
    Fetch what = Fetch::Done;
    int code = 0;                             // ответ сервера у Refused
    std::uint64_t need = 0, free = 0;         // у NoSpace
};

// Скачать file в target. Недокачанное лежит рядом: «имя.part» и «имя.part.json».
// have зовётся с числом уже скачанных байтов (из разных потоков), checking — идёт сверка суммы.
FetchResult fetchFile(Http &http, const RemoteFile &file, const fs::path &target, const FetchOptions &o, std::stop_token stop,
                      const std::function<void(std::uint64_t have, bool checking)> &progress = {});

std::uint64_t partSize(const fs::path &target);          // сколько уже скачано, 0 — ничего
std::uint64_t freeSpace(const fs::path &p);              // у ближайшей существующей папки
void dropPart(const fs::path &target);

}  // namespace core
