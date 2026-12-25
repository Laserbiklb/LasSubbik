#pragma once
// Сеть Windows для загрузчика: куски файла, переадресация, посредник из настроек Windows.
#include "download.h"

class WinHttp : public core::Http {
public:
    explicit WinHttp(int answerMs = 30000);   // сколько ждать ответа
    ~WinHttp() override;
    Reply get(const std::string &url, std::uint64_t from, std::uint64_t to, const std::function<bool(const Reply &)> &head, const Sink &sink, std::stop_token stop) override;

private:
    void *m_session;
};

bool meteredConnection();                     // подключение отмечено в Windows как лимитное; звать в стороне
