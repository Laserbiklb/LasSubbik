#pragma once
// Ключи сервисов: шифрует сама Windows для этого пользователя на этом компьютере. На диск идёт только зашифрованное.
#include <string>
#include <string_view>

namespace core {

std::string sealSecret(std::string_view plain);   // base64; пусто — не вышло
bool openSecret(std::string_view sealed, std::string &plain);
inline constexpr const char *kSecretsField = "serviceKeys";  // где они в файле настроек

}  // namespace core
