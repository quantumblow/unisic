#include "TranslationModels.h"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QVariantMap>

#include <array>

namespace {

// ---------------------------------------------------------------- pins

// Helsinki-NLP Opus-MT, converted with `ct2-transformers-converter
// --quantization int8`. The upstream revisions, conversion command and the
// measured output are in dev/docs/models-manifest.json. Every file is pinned
// here as well: the model is data, and a byte that differs from the pin is not
// the model the smoke test measured.
struct FilePin {
    const char *name;
    qint64 bytes;
    const char *sha256;
};

struct PackPin {
    const char *id;
    const char *name;
    const char *license;
    std::array<FilePin, 5> files;
};

// The five files are the CTranslate2 model plus the SentencePiece pieces. The
// pins are repeated per pack because model.bin and the vocabularies differ even
// where the byte count is identical.
const PackPin kPacks[] = {
    {"en-zh", QT_TRANSLATE_NOOP("TranslationModels", "English to Chinese"), "Apache-2.0",
     {{{"config.json", 223,
        "8f6496adfc930cbfecbe8281112197705c488fab47d34b4829b06d7f478909af"},
       {"model.bin", 79567635,
        "327584c20bb83c7e89d595bcfa30b6ef3771c10816f707e892c4bbb1f808a8fb"},
       {"shared_vocabulary.json", 1303887,
        "37314a6abb25ed8f8497498aeeb31fcea98de892bf00ff7c2e8c966b26fe0b82"},
       {"source.spm", 806435,
        "5775ddc9e3ff2fae91554da56468ad35ff56edaba870fea74447bc7234bfdaa8"},
       {"target.spm", 804600,
        "81dc94efa84e4025ef38d25d5d07429fe41e3eb29d44003f1db6fe98487b0052"}}}},
    {"zh-en", QT_TRANSLATE_NOOP("TranslationModels", "Chinese to English"), "CC-BY-4.0",
     {{{"config.json", 223,
        "8f6496adfc930cbfecbe8281112197705c488fab47d34b4829b06d7f478909af"},
       {"model.bin", 79567635,
        "e4955858cae9542bef37424a9b79720e3db2f32501fe62264c0cd3eac6319777"},
       {"shared_vocabulary.json", 1303998,
        "acbf13516c56af2bb78ebdb770c2e4648fd8232ddd17af75298119cbfa7ee33d"},
       {"source.spm", 804677,
        "e27a3a1b539f4959ec72ea60e453f49156289f95d4e6000b29332efc45616203"},
       {"target.spm", 806530,
        "6a881f4717cd7265f53fea54fd3dc689c767c05338fac7a4590f3088cb2d7855"}}}},
};

const PackPin *packPin(const QString &id)
{
    for (const PackPin &p : kPacks)
        if (id == QLatin1String(p.id))
            return &p;
    return nullptr;
}

QString appDataDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}

// A page containing a single Chinese word is not a Chinese page. The pack is
// chosen from the source text alone, so require Han to be at least 30% of the
// letters; a Chinese page full of English product names still counts, an
// English page quoting one Chinese term stays on the remote engine.
bool looksChinese(const QString &text)
{
    int han = 0;
    int letters = 0;
    for (const QChar c : text) {
        if (!c.isLetter())
            continue;
        ++letters;
        if (c.script() == QChar::Script_Han)
            ++han;
    }
    return letters > 0 && han * 10 >= letters * 3;
}

bool targetIsEnglish(const QString &target)
{
    return target.contains(QLatin1String("english"), Qt::CaseInsensitive)
           || target.contains(QStringLiteral("英文")) || target.contains(QStringLiteral("英语"))
           || target.contains(QStringLiteral("英語"));
}

bool targetIsChinese(const QString &target)
{
    return target.contains(QLatin1String("chinese"), Qt::CaseInsensitive)
           || target.contains(QStringLiteral("中文")) || target.contains(QStringLiteral("汉语"))
           || target.contains(QStringLiteral("漢語")) || target.contains(QStringLiteral("简体"))
           || target.contains(QStringLiteral("簡體"));
}

// The packs output Simplified Chinese; promising Traditional would be a lie.
bool targetIsTraditionalChinese(const QString &target)
{
    return target.contains(QLatin1String("traditional"), Qt::CaseInsensitive)
           || target.contains(QStringLiteral("繁體")) || target.contains(QStringLiteral("繁体"))
           || target.contains(QStringLiteral("正體")) || target.contains(QStringLiteral("正体"));
}

} // namespace

TranslationModels::TranslationModels(QObject *parent) : QObject(parent) {}

QStringList TranslationModels::packIds()
{
    QStringList ids;
    for (const PackPin &p : kPacks)
        ids << QString::fromLatin1(p.id);
    return ids;
}

QString TranslationModels::packName(const QString &id)
{
    const PackPin *pin = packPin(id);
    return pin ? tr(pin->name) : id;
}

qint64 TranslationModels::packBytes(const QString &id)
{
    const PackPin *pin = packPin(id);
    if (!pin)
        return -1;
    qint64 total = 0;
    for (const FilePin &file : pin->files)
        total += file.bytes;
    return total;
}

bool TranslationModels::known(const QString &id)
{
    return packPin(id) != nullptr;
}

QString TranslationModels::rootDir()
{
    const QByteArray override = qgetenv("UNISIC_TRANSLATION_MODEL_DIR");
    const QString dir = QString::fromLocal8Bit(override).trimmed();
    if (!dir.isEmpty())
        return dir;
    return appDataDir() + QStringLiteral("/translation");
}

QString TranslationModels::packDir(const QString &id)
{
    if (!known(id))
        return {};
    return rootDir() + QLatin1Char('/') + id;
}

QStringList TranslationModels::fileNames()
{
    QStringList names;
    for (const FilePin &file : kPacks[0].files)
        names << QString::fromLatin1(file.name);
    return names;
}

bool TranslationModels::installed(const QString &id)
{
    const PackPin *pin = packPin(id);
    if (!pin)
        return false;
    const QString dir = packDir(id);
    for (const FilePin &file : pin->files) {
        const QFileInfo info(dir + QLatin1Char('/') + QLatin1String(file.name));
        if (!info.isFile() || info.size() != file.bytes)
            return false;
    }
    return true;
}

bool TranslationModels::anyInstalled()
{
    for (const PackPin &p : kPacks)
        if (installed(QString::fromLatin1(p.id)))
            return true;
    return false;
}

bool TranslationModels::ready() const
{
    return anyInstalled();
}

QString TranslationModels::folder() const
{
    return rootDir();
}

QVariantList TranslationModels::packStates() const
{
    QVariantList out;
    const QLocale loc;
    for (const PackPin &p : kPacks) {
        const QString id = QString::fromLatin1(p.id);
        const bool present = installed(id);
        QVariantMap entry;
        entry.insert(QStringLiteral("id"), id);
        entry.insert(QStringLiteral("name"), tr(p.name));
        entry.insert(QStringLiteral("bytes"), packBytes(id));
        entry.insert(QStringLiteral("sizeText"),
                     loc.formattedDataSize(packBytes(id), 0, QLocale::DataSizeTraditionalFormat));
        entry.insert(QStringLiteral("installed"), present);
        // Stable untranslated tokens; the wording lives in QML.
        entry.insert(QStringLiteral("state"), present ? QStringLiteral("downloaded")
                                                      : QStringLiteral("missing"));
        out.append(entry);
    }
    return out;
}

QString TranslationModels::unsupportedReason(const QString &text, const QString &target)
{
    if (targetIsTraditionalChinese(target))
        return QStringLiteral("target-unsupported");
    const bool chinese = targetIsChinese(target);
    const bool english = targetIsEnglish(target);
    if (!chinese && !english)
        return QStringLiteral("target-unsupported");
    const bool sourceIsChinese = looksChinese(text);
    if (chinese && sourceIsChinese)
        return QStringLiteral("same-language");
    if (english && !sourceIsChinese)
        return QStringLiteral("source-unsupported");
    return {};
}

QString TranslationModels::packForText(const QString &text, const QString &target)
{
    if (!unsupportedReason(text, target).isEmpty())
        return {};
    return targetIsChinese(target) ? QStringLiteral("en-zh") : QStringLiteral("zh-en");
}

bool TranslationModels::installedForTarget(const QString &target) const
{
    if (targetIsTraditionalChinese(target))
        return false;
    if (targetIsChinese(target))
        return installed(QStringLiteral("en-zh"));
    if (targetIsEnglish(target))
        return installed(QStringLiteral("zh-en"));
    return false;
}

bool TranslationModels::verify(const QString &id, QString *error)
{
    const PackPin *pin = packPin(id);
    if (!pin) {
        if (error)
            *error = QStringLiteral("unknown translation model %1").arg(id);
        return false;
    }
    const QString dir = packDir(id);
    for (const FilePin &file : pin->files) {
        const QString path = dir + QLatin1Char('/') + QLatin1String(file.name);
        QFile handle(path);
        if (!handle.open(QIODevice::ReadOnly)) {
            if (error)
                *error = QStringLiteral("the translation model is missing %1").arg(path);
            return false;
        }
        if (handle.size() != file.bytes) {
            if (error)
                *error = QStringLiteral("%1 has %2 bytes, expected %3")
                             .arg(path)
                             .arg(handle.size())
                             .arg(file.bytes);
            return false;
        }
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!hash.addData(&handle)) {
            if (error)
                *error = QStringLiteral("could not read %1").arg(path);
            return false;
        }
        const QByteArray digest = hash.result().toHex();
        if (digest != QByteArray(file.sha256)) {
            if (error)
                *error = QStringLiteral("%1 does not match its SHA-256 pin").arg(path);
            return false;
        }
    }
    return true;
}

void TranslationModels::openFolder()
{
    const QString dir = rootDir();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void TranslationModels::remove(const QString &id)
{
    if (!known(id))
        return;
    QDir(packDir(id)).removeRecursively();
    emit stateChanged();
}
