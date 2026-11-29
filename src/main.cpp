#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/utils/web.hpp>
#include <matjson.hpp>

using namespace geode::prelude;

// Функция отправки сообщения в Telegram
void sendToTelegram(const std::string& messageText) {
    auto token = Mod::get()->getSettingValue<std::string>("bot-token");
    auto chatId = Mod::get()->getSettingValue<std::string>("chat-id");

    if (token.empty() || chatId.empty()) {
        return;
    }

    std::string url = fmt::format("https://telegram.org{}/sendMessage", token);

    matjson::Value payload = matjson::makeObject({
        {"chat_id", chatId},
        {"text", messageText},
        {"parse_mode", "HTML"}
    });

    web::WebRequest req;
    req.header("Content-Type", "application/json");
    req.bodyJSON(payload);
    req.timeout(std::chrono::seconds(10));

    // Отправляем запрос асинхронно, чтобы игра не фризила при смерти
    async::spawn(
        req.post(url),
        [](web::WebResponse res) {
            if (!res.ok()) {
                log::warn("Telegram API error: {} - {}", res.code(), res.string().unwrapOr("unknown"));
            }
        }
    );
}

class $modify(TGPlayLayer, PlayLayer) {
    struct Fields {
        int lastBestPercent = 0;
        bool sentThisAttempt = false;
    };

    bool init(GJGameLevel* level, bool useReplay, bool dontCreateObjects) {
        if (!PlayLayer::init(level, useReplay, dontCreateObjects)) {
            return false;
        }
        m_fields->lastBestPercent = level->m_normalPercent;
        m_fields->sentThisAttempt = false;
        return true;
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        m_fields->sentThisAttempt = false;
    }

    void checkAndSendProgress(int percent, bool isComplete) {
        if (m_fields->sentThisAttempt) return;

        // Игнорируем практику, если включено в настройках
        if (m_isPracticeMode && Mod::get()->getSettingValue<bool>("ignore-practice")) {
            return;
        }

        // Игнорируем Safe Mode / Testmode (например, стартпозы), если нужно — раскомментируй:
        // if (m_isTestMode) return;

        int minPercent = Mod::get()->getSettingValue<int64_t>("min-percent");
        bool onlyNewBest = Mod::get()->getSettingValue<bool>("only-new-best");

        if (percent < minPercent) return;
        if (onlyNewBest && percent <= m_fields->lastBestPercent) return;

        if (percent > m_fields->lastBestPercent) {
            m_fields->lastBestPercent = percent;
        }

        m_fields->sentThisAttempt = true;

        std::string levelName = m_level->m_levelName;
        std::string creator = m_level->m_creatorName.empty() ? "RobTop" : m_level->m_creatorName;
        int attempts = m_attempts;

        std::string status = isComplete ? "🏆 <b>УРОВЕНЬ ПРОЙДЕН!</b>" : "💀 <b>Новый прогресс!</b>";
        std::string msg = fmt::format(
            "{}\n\n"
            "🎮 <b>Уровень:</b> {} (by {})\n"
            "📊 <b>Прогресс:</b> {}%\n"
            "🔄 <b>Попытка:</b> {}",
            status, levelName, creator, percent, attempts
        );

        sendToTelegram(msg);
    }

    // Срабатывает при смерти игрока
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        int currentPercent = this->getCurrentPercentInt();
        PlayLayer::destroyPlayer(player, object);

        // Проверяем, что игрок действительно умер (а не сработал античит-объект)
        if (player && player->m_isDead) {
            checkAndSendProgress(currentPercent, false);
        }
    }

    // Срабатывает при полном прохождении (100%)
    void levelComplete() {
        PlayLayer::levelComplete();
        checkAndSendProgress(100, true);
    }
};
