#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/file.hpp>
#include <matjson.hpp>

using namespace geode::prelude;

std::string buildTelegramUrl(const std::string& token, const std::string& method) {
    std::string base = "https://";
    base += "api.";
    base += "telegram.org";
    base += "/";
    base += "bot";
    base += token;
    base += "/";
    base += method;
    return base;
}

std::vector<uint8_t> captureScreenPNG() {
    auto director = CCDirector::sharedDirector();
    auto winSize = director->getWinSize();
    auto scene = director->getRunningScene();
    if (!scene) return {};

    auto renderTex = CCRenderTexture::create(
        static_cast<int>(winSize.width),
        static_cast<int>(winSize.height),
        kCCTexture2DPixelFormat_RGBA8888
    );
    if (!renderTex) return {};

    renderTex->begin();
    scene->visit();
    renderTex->end();

    auto image = renderTex->newCCImage(true);
    if (!image) return {};

    auto tempPath = Mod::get()->getSaveDir() / "temp_death.png";
    std::vector<uint8_t> pngData;

    if (image->saveToFile(tempPath.string().c_str(), false)) {
        auto res = file::readBinary(tempPath);
        if (res.isOk()) {
            pngData = std::move(res.unwrap());
        }
    }

    image->release();
    return pngData;
}

void sendTextToTelegram(const std::string& token, const std::string& chatId, const std::string& messageText) {
    std::string url = buildTelegramUrl(token, "sendMessage");

    matjson::Value payload = matjson::Value::object();
    payload["chat_id"] = chatId;
    payload["text"] = messageText;
    payload["parse_mode"] = "HTML";

    web::WebRequest req;
    auto proxyUrl = Mod::get()->getSettingValue<std::string>("proxy");
    if (!proxyUrl.empty()) {
        req.proxy(proxyUrl);
    }

    req.header("Content-Type", "application/json");
    req.bodyJSON(payload);
    req.timeout(asp::Duration::fromSecs(15));

    async::spawn(
        req.post(url),
        [](web::WebResponse res) {
            if (!res.ok()) {
                log::warn("Telegram sendMessage error: {} - {}", res.code(), res.string().unwrapOr("unknown"));
            }
        }
    );
}

void sendPhotoToTelegram(const std::string& token, const std::string& chatId, const std::string& caption, std::vector<uint8_t> pngData) {
    if (pngData.empty()) {
        sendTextToTelegram(token, chatId, caption);
        return;
    }

    std::string url = buildTelegramUrl(token, "sendPhoto");
    std::string boundary = "----GeodeTGProgressBoundary987654321";

    std::vector<uint8_t> body;
    auto appendStr = [&body](const std::string& s) {
        body.insert(body.end(), s.begin(), s.end());
    };

    appendStr("--" + boundary + "\r\n");
    appendStr("Content-Disposition: form-data; name=\"chat_id\"\r\n\r\n" + chatId + "\r\n");

    appendStr("--" + boundary + "\r\n");
    appendStr("Content-Disposition: form-data; name=\"caption\"\r\n\r\n" + caption + "\r\n");

    appendStr("--" + boundary + "\r\n");
    appendStr("Content-Disposition: form-data; name=\"parse_mode\"\r\n\r\nHTML\r\n");

    appendStr("--" + boundary + "\r\n");
    appendStr("Content-Disposition: form-data; name=\"photo\"; filename=\"progress.png\"\r\n");
    appendStr("Content-Type: image/png\r\n\r\n");
    body.insert(body.end(), pngData.begin(), pngData.end());
    appendStr("\r\n--" + boundary + "--\r\n");

    web::WebRequest req;
    auto proxyUrl = Mod::get()->getSettingValue<std::string>("proxy");
    if (!proxyUrl.empty()) {
        req.proxy(proxyUrl);
    }

    req.header("Content-Type", "multipart/form-data; boundary=" + boundary);
    req.body(std::move(body));
    req.timeout(asp::Duration::fromSecs(25));

    async::spawn(
        req.post(url),
        [](web::WebResponse res) {
            if (!res.ok()) {
                log::warn("Telegram sendPhoto error: {} - {}", res.code(), res.string().unwrapOr("unknown"));
            }
        }
    );
}

class $modify(TGPlayLayer, PlayLayer) {
    struct Fields {
        int lastBestPercent = 0;
        int startPercent = 0;
        bool sentThisAttempt = false;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) {
            return false;
        }
        m_fields->lastBestPercent = level->m_normalPercent.value();
        m_fields->startPercent = 0;
        m_fields->sentThisAttempt = false;
        return true;
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        m_fields->sentThisAttempt = false;
        m_fields->startPercent = this->getCurrentPercentInt();
    }

    void checkAndSendProgress(int percent, bool isComplete) {
        if (m_fields->sentThisAttempt) return;

        if (m_isPracticeMode && Mod::get()->getSettingValue<bool>("ignore-practice")) {
            return;
        }

        auto token = Mod::get()->getSettingValue<std::string>("bot-token");
        auto chatId = Mod::get()->getSettingValue<std::string>("chat-id");
        if (token.empty() || chatId.empty()) return;

        int minPercent = Mod::get()->getSettingValue<int64_t>("min-percent");
        bool onlyNewBest = Mod::get()->getSettingValue<bool>("only-new-best");

        int startPct = m_fields->startPercent;
        bool isStartPosRun = (startPct > 0);
        int runLength = isStartPosRun ? (percent - startPct) : percent;

        if (runLength < minPercent) return;

        if (!isStartPosRun) {
            if (onlyNewBest && percent <= m_fields->lastBestPercent) return;
            if (percent > m_fields->lastBestPercent) {
                m_fields->lastBestPercent = percent;
            }
        }

        m_fields->sentThisAttempt = true;

        std::string levelName = m_level->m_levelName;
        std::string creator = m_level->m_creatorName.empty() ? "RobTop" : m_level->m_creatorName;
        int attempts = m_attempts;

        std::string status;
        std::string progressText;

        if (isStartPosRun) {
            status = isComplete ? "🎯 <b>РАН ДО КОНЦА (StartPos)!</b>" : "⚡ <b>Новый ран (StartPos)!</b>";
            progressText = fmt::format("{}-{}% (+{}%)", startPct, percent, runLength);
        } else {
            status = isComplete ? "🏆 <b>УРОВЕНЬ ПРОЙДЕН!</b>" : "💀 <b>Новый прогресс!</b>";
            progressText = fmt::format("{}%", percent);
        }

        std::string msg = fmt::format(
            "{}\n\n"
            "🎮 <b>Уровень:</b> {} (by {})\n"
            "📊 <b>Прогресс:</b> {}\n"
            "🔄 <b>Попытка:</b> {}",
            status, levelName, creator, progressText, attempts
        );

        if (Mod::get()->getSettingValue<bool>("send-screenshot")) {
            auto pngData = captureScreenPNG();
            sendPhotoToTelegram(token, chatId, msg, std::move(pngData));
        } else {
            sendTextToTelegram(token, chatId, msg);
        }
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        int currentPercent = this->getCurrentPercentInt();
        PlayLayer::destroyPlayer(player, object);

        if (player && player->m_isDead) {
            checkAndSendProgress(currentPercent, false);
        }
    }

    void levelComplete() {
        PlayLayer::levelComplete();
        checkAndSendProgress(100, true);
    }
};
