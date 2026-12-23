#pragma once
// Подпись списка обновления: ECDSA P-256, SHA-256. Ключи и подпись — строками из шестнадцатеричных цифр.
#include <string>
#include <string_view>

namespace core {

struct SignKeys { std::string open, secret; };
SignKeys makeSignKeys();                                             // только для выпуска и проверок
std::string signText(std::string_view text, const std::string &secret);  // пусто — не вышло
bool checkSign(std::string_view text, const std::string &sign, const std::string &open);

}  // namespace core
