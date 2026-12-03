#include "BilingualSubtitles.h"

#include "TranscriptDocument.h"
#include "TranscriptWriter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>

#include <algorithm>

namespace Bilingual {

namespace {

constexpr int kFormatVersion = 1;
constexpr const char *kFormatName = "unisic.transcript.translation";

// The alias keys are normalized: lower case, letters and digits only. That
// makes "Simplified Chinese", "simplified-chinese" and "zh_CN" land on the
// same key without a second table. Accented spellings get their own entries
// because normalization keeps the accents.
QString normalizedKey(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar c : text.trimmed().toLower()) {
        if (c.isLetterOrNumber())
            out.append(c);
    }
    return out;
}

const QHash<QString, QString> &aliases()
{
    static const QHash<QString, QString> table = {
        {QStringLiteral("english"), QStringLiteral("en")},
        {QStringLiteral("en"), QStringLiteral("en")},
        {QStringLiteral("eng"), QStringLiteral("en")},
        {QStringLiteral("polish"), QStringLiteral("pl")},
        {QStringLiteral("polski"), QStringLiteral("pl")},
        {QStringLiteral("pl"), QStringLiteral("pl")},
        {QStringLiteral("pol"), QStringLiteral("pl")},
        {QStringLiteral("spanish"), QStringLiteral("es")},
        {QStringLiteral("espanol"), QStringLiteral("es")},
        {QStringLiteral("español"), QStringLiteral("es")},
        {QStringLiteral("es"), QStringLiteral("es")},
        {QStringLiteral("spa"), QStringLiteral("es")},
        {QStringLiteral("italian"), QStringLiteral("it")},
        {QStringLiteral("italiano"), QStringLiteral("it")},
        {QStringLiteral("it"), QStringLiteral("it")},
        {QStringLiteral("ita"), QStringLiteral("it")},
        {QStringLiteral("french"), QStringLiteral("fr")},
        {QStringLiteral("francais"), QStringLiteral("fr")},
        {QStringLiteral("français"), QStringLiteral("fr")},
        {QStringLiteral("fr"), QStringLiteral("fr")},
        {QStringLiteral("fra"), QStringLiteral("fr")},
        {QStringLiteral("russian"), QStringLiteral("ru")},
        {QStringLiteral("русский"), QStringLiteral("ru")},
        {QStringLiteral("ru"), QStringLiteral("ru")},
        {QStringLiteral("rus"), QStringLiteral("ru")},
        {QStringLiteral("german"), QStringLiteral("de")},
        {QStringLiteral("deutsch"), QStringLiteral("de")},
        {QStringLiteral("de"), QStringLiteral("de")},
        {QStringLiteral("deu"), QStringLiteral("de")},
        {QStringLiteral("chinese"), QStringLiteral("zh")},
        {QStringLiteral("simplifiedchinese"), QStringLiteral("zh")},
        {QStringLiteral("chinesesimplified"), QStringLiteral("zh")},
        {QStringLiteral("zh"), QStringLiteral("zh")},
        {QStringLiteral("zhcn"), QStringLiteral("zh")},
        {QStringLiteral("zhhans"), QStringLiteral("zh")},
        {QStringLiteral("zho"), QStringLiteral("zh")},
        {QStringLiteral("中文"), QStringLiteral("zh")},
        {QStringLiteral("简体中文"), QStringLiteral("zh")},
        {QStringLiteral("chinesetraditional"), QStringLiteral("zh_TW")},
        {QStringLiteral("traditionalchinese"), QStringLiteral("zh_TW")},
        {QStringLiteral("zhtw"), QStringLiteral("zh_TW")},
        {QStringLiteral("zhhant"), QStringLiteral("zh_TW")},
        {QStringLiteral("繁體中文"), QStringLiteral("zh_TW")},
        {QStringLiteral("繁体中文"), QStringLiteral("zh_TW")},
        {QStringLiteral("japanese"), QStringLiteral("ja")},
        {QStringLiteral("日本語"), QStringLiteral("ja")},
        {QStringLiteral("ja"), QStringLiteral("ja")},
        {QStringLiteral("jpn"), QStringLiteral("ja")},
        {QStringLiteral("korean"), QStringLiteral("ko")},
        {QStringLiteral("한국어"), QStringLiteral("ko")},
        {QStringLiteral("ko"), QStringLiteral("ko")},
        {QStringLiteral("kor"), QStringLiteral("ko")},
        {QStringLiteral("portuguese"), QStringLiteral("pt")},
        {QStringLiteral("portugues"), QStringLiteral("pt")},
        {QStringLiteral("português"), QStringLiteral("pt")},
        {QStringLiteral("pt"), QStringLiteral("pt")},
        {QStringLiteral("por"), QStringLiteral("pt")},
        {QStringLiteral("brazilianportuguese"), QStringLiteral("pt_BR")},
        {QStringLiteral("ptbr"), QStringLiteral("pt_BR")},
        {QStringLiteral("ukrainian"), QStringLiteral("uk")},
        {QStringLiteral("українська"), QStringLiteral("uk")},
        {QStringLiteral("uk"), QStringLiteral("uk")},
        {QStringLiteral("ukr"), QStringLiteral("uk")},
        {QStringLiteral("arabic"), QStringLiteral("ar")},
        {QStringLiteral("العربية"), QStringLiteral("ar")},
        {QStringLiteral("ar"), QStringLiteral("ar")},
        {QStringLiteral("ara"), QStringLiteral("ar")},
        {QStringLiteral("hindi"), QStringLiteral("hi")},
        {QStringLiteral("हिन्दी"), QStringLiteral("hi")},
        {QStringLiteral("hi"), QStringLiteral("hi")},
        {QStringLiteral("hin"), QStringLiteral("hi")},
        {QStringLiteral("turkish"), QStringLiteral("tr")},
        {QStringLiteral("turkce"), QStringLiteral("tr")},
        {QStringLiteral("türkçe"), QStringLiteral("tr")},
        {QStringLiteral("tr"), QStringLiteral("tr")},
        {QStringLiteral("tur"), QStringLiteral("tr")},
        {QStringLiteral("dutch"), QStringLiteral("nl")},
        {QStringLiteral("nederlands"), QStringLiteral("nl")},
        {QStringLiteral("nl"), QStringLiteral("nl")},
        {QStringLiteral("nld"), QStringLiteral("nl")},
        {QStringLiteral("czech"), QStringLiteral("cs")},
        {QStringLiteral("cestina"), QStringLiteral("cs")},
        {QStringLiteral("čeština"), QStringLiteral("cs")},
        {QStringLiteral("cs"), QStringLiteral("cs")},
        {QStringLiteral("ces"), QStringLiteral("cs")},
        {QStringLiteral("swedish"), QStringLiteral("sv")},
        {QStringLiteral("svenska"), QStringLiteral("sv")},
        {QStringLiteral("sv"), QStringLiteral("sv")},
        {QStringLiteral("swe"), QStringLiteral("sv")},
        {QStringLiteral("vietnamese"), QStringLiteral("vi")},
        {QStringLiteral("tiengviet"), QStringLiteral("vi")},
        {QStringLiteral("tiếngviệt"), QStringLiteral("vi")},
        {QStringLiteral("vi"), QStringLiteral("vi")},
        {QStringLiteral("vie"), QStringLiteral("vi")},
        {QStringLiteral("thai"), QStringLiteral("th")},
        {QStringLiteral("ไทย"), QStringLiteral("th")},
        {QStringLiteral("th"), QStringLiteral("th")},
        {QStringLiteral("tha"), QStringLiteral("th")},
        {QStringLiteral("indonesian"), QStringLiteral("id")},
        {QStringLiteral("bahasaindonesia"), QStringLiteral("id")},
        {QStringLiteral("id"), QStringLiteral("id")},
        {QStringLiteral("ind"), QStringLiteral("id")},
        {QStringLiteral("hebrew"), QStringLiteral("he")},
        {QStringLiteral("עברית"), QStringLiteral("he")},
        {QStringLiteral("he"), QStringLiteral("he")},
        {QStringLiteral("heb"), QStringLiteral("he")},
        {QStringLiteral("greek"), QStringLiteral("el")},
        {QStringLiteral("ελληνικά"), QStringLiteral("el")},
        {QStringLiteral("el"), QStringLiteral("el")},
        {QStringLiteral("ell"), QStringLiteral("el")},
        {QStringLiteral("romanian"), QStringLiteral("ro")},
        {QStringLiteral("romana"), QStringLiteral("ro")},
        {QStringLiteral("română"), QStringLiteral("ro")},
        {QStringLiteral("ro"), QStringLiteral("ro")},
        {QStringLiteral("ron"), QStringLiteral("ro")},
        {QStringLiteral("hungarian"), QStringLiteral("hu")},
        {QStringLiteral("magyar"), QStringLiteral("hu")},
        {QStringLiteral("hu"), QStringLiteral("hu")},
        {QStringLiteral("hun"), QStringLiteral("hu")},
        {QStringLiteral("finnish"), QStringLiteral("fi")},
        {QStringLiteral("suomi"), QStringLiteral("fi")},
        {QStringLiteral("fi"), QStringLiteral("fi")},
        {QStringLiteral("fin"), QStringLiteral("fi")},
        {QStringLiteral("danish"), QStringLiteral("da")},
        {QStringLiteral("dansk"), QStringLiteral("da")},
        {QStringLiteral("da"), QStringLiteral("da")},
        {QStringLiteral("dan"), QStringLiteral("da")},
        {QStringLiteral("norwegian"), QStringLiteral("no")},
        {QStringLiteral("norsk"), QStringLiteral("no")},
        {QStringLiteral("no"), QStringLiteral("no")},
        {QStringLiteral("nor"), QStringLiteral("no")},
        {QStringLiteral("bulgarian"), QStringLiteral("bg")},
        {QStringLiteral("bg"), QStringLiteral("bg")},
        {QStringLiteral("bul"), QStringLiteral("bg")},
        {QStringLiteral("croatian"), QStringLiteral("hr")},
        {QStringLiteral("hrvatski"), QStringLiteral("hr")},
        {QStringLiteral("hr"), QStringLiteral("hr")},
        {QStringLiteral("hrv"), QStringLiteral("hr")},
        {QStringLiteral("serbian"), QStringLiteral("sr")},
        {QStringLiteral("srpski"), QStringLiteral("sr")},
        {QStringLiteral("sr"), QStringLiteral("sr")},
        {QStringLiteral("srp"), QStringLiteral("sr")},
        {QStringLiteral("slovak"), QStringLiteral("sk")},
        {QStringLiteral("sk"), QStringLiteral("sk")},
        {QStringLiteral("slk"), QStringLiteral("sk")},
        {QStringLiteral("slovenian"), QStringLiteral("sl")},
        {QStringLiteral("slovenski"), QStringLiteral("sl")},
        {QStringLiteral("sl"), QStringLiteral("sl")},
        {QStringLiteral("slv"), QStringLiteral("sl")},
        {QStringLiteral("catalan"), QStringLiteral("ca")},
        {QStringLiteral("ca"), QStringLiteral("ca")},
        {QStringLiteral("cat"), QStringLiteral("ca")},
        {QStringLiteral("basque"), QStringLiteral("eu")},
        {QStringLiteral("euskara"), QStringLiteral("eu")},
        {QStringLiteral("eu"), QStringLiteral("eu")},
        {QStringLiteral("eus"), QStringLiteral("eu")},
        {QStringLiteral("galician"), QStringLiteral("gl")},
        {QStringLiteral("galego"), QStringLiteral("gl")},
        {QStringLiteral("gl"), QStringLiteral("gl")},
        {QStringLiteral("glg"), QStringLiteral("gl")},
        {QStringLiteral("persian"), QStringLiteral("fa")},
        {QStringLiteral("farsi"), QStringLiteral("fa")},
        {QStringLiteral("fa"), QStringLiteral("fa")},
        {QStringLiteral("fas"), QStringLiteral("fa")},
        {QStringLiteral("urdu"), QStringLiteral("ur")},
        {QStringLiteral("ur"), QStringLiteral("ur")},
        {QStringLiteral("urd"), QStringLiteral("ur")},
        {QStringLiteral("bengali"), QStringLiteral("bn")},
        {QStringLiteral("bn"), QStringLiteral("bn")},
        {QStringLiteral("ben"), QStringLiteral("bn")},
        {QStringLiteral("tamil"), QStringLiteral("ta")},
        {QStringLiteral("ta"), QStringLiteral("ta")},
        {QStringLiteral("tam"), QStringLiteral("ta")},
        {QStringLiteral("telugu"), QStringLiteral("te")},
        {QStringLiteral("te"), QStringLiteral("te")},
        {QStringLiteral("tel"), QStringLiteral("te")},
        {QStringLiteral("malayalam"), QStringLiteral("ml")},
        {QStringLiteral("ml"), QStringLiteral("ml")},
        {QStringLiteral("mal"), QStringLiteral("ml")},
        {QStringLiteral("kannada"), QStringLiteral("kn")},
        {QStringLiteral("kn"), QStringLiteral("kn")},
        {QStringLiteral("kan"), QStringLiteral("kn")},
        {QStringLiteral("marathi"), QStringLiteral("mr")},
        {QStringLiteral("mr"), QStringLiteral("mr")},
        {QStringLiteral("mar"), QStringLiteral("mr")},
        {QStringLiteral("gujarati"), QStringLiteral("gu")},
        {QStringLiteral("gu"), QStringLiteral("gu")},
        {QStringLiteral("guj"), QStringLiteral("gu")},
        {QStringLiteral("punjabi"), QStringLiteral("pa")},
        {QStringLiteral("pa"), QStringLiteral("pa")},
        {QStringLiteral("pan"), QStringLiteral("pa")},
        {QStringLiteral("nepali"), QStringLiteral("ne")},
        {QStringLiteral("ne"), QStringLiteral("ne")},
        {QStringLiteral("nep"), QStringLiteral("ne")},
        {QStringLiteral("khmer"), QStringLiteral("km")},
        {QStringLiteral("km"), QStringLiteral("km")},
        {QStringLiteral("khm"), QStringLiteral("km")},
        {QStringLiteral("lao"), QStringLiteral("lo")},
        {QStringLiteral("lo"), QStringLiteral("lo")},
        {QStringLiteral("burmese"), QStringLiteral("my")},
        {QStringLiteral("my"), QStringLiteral("my")},
        {QStringLiteral("mya"), QStringLiteral("my")},
        {QStringLiteral("mongolian"), QStringLiteral("mn")},
        {QStringLiteral("mn"), QStringLiteral("mn")},
        {QStringLiteral("mon"), QStringLiteral("mn")},
        {QStringLiteral("amharic"), QStringLiteral("am")},
        {QStringLiteral("am"), QStringLiteral("am")},
        {QStringLiteral("amh"), QStringLiteral("am")},
        {QStringLiteral("swahili"), QStringLiteral("sw")},
        {QStringLiteral("sw"), QStringLiteral("sw")},
        {QStringLiteral("swa"), QStringLiteral("sw")},
        {QStringLiteral("afrikaans"), QStringLiteral("af")},
        {QStringLiteral("af"), QStringLiteral("af")},
        {QStringLiteral("afr"), QStringLiteral("af")},
        {QStringLiteral("filipino"), QStringLiteral("tl")},
        {QStringLiteral("tagalog"), QStringLiteral("tl")},
        {QStringLiteral("tl"), QStringLiteral("tl")},
        {QStringLiteral("fil"), QStringLiteral("tl")},
        {QStringLiteral("malay"), QStringLiteral("ms")},
        {QStringLiteral("ms"), QStringLiteral("ms")},
        {QStringLiteral("msa"), QStringLiteral("ms")},
        {QStringLiteral("hausa"), QStringLiteral("ha")},
        {QStringLiteral("ha"), QStringLiteral("ha")},
        {QStringLiteral("hau"), QStringLiteral("ha")},
        {QStringLiteral("yoruba"), QStringLiteral("yo")},
        {QStringLiteral("yo"), QStringLiteral("yo")},
        {QStringLiteral("yor"), QStringLiteral("yo")},
        {QStringLiteral("igbo"), QStringLiteral("ig")},
        {QStringLiteral("ig"), QStringLiteral("ig")},
        {QStringLiteral("ibo"), QStringLiteral("ig")},
        {QStringLiteral("somali"), QStringLiteral("so")},
        {QStringLiteral("so"), QStringLiteral("so")},
        {QStringLiteral("som"), QStringLiteral("so")},
        {QStringLiteral("pashto"), QStringLiteral("ps")},
        {QStringLiteral("ps"), QStringLiteral("ps")},
        {QStringLiteral("pus"), QStringLiteral("ps")},
        {QStringLiteral("kurdish"), QStringLiteral("ku")},
        {QStringLiteral("ku"), QStringLiteral("ku")},
        {QStringLiteral("kur"), QStringLiteral("ku")},
        {QStringLiteral("esperanto"), QStringLiteral("eo")},
        {QStringLiteral("eo"), QStringLiteral("eo")},
        {QStringLiteral("epo"), QStringLiteral("eo")},
        {QStringLiteral("latin"), QStringLiteral("la")},
        {QStringLiteral("la"), QStringLiteral("la")},
        {QStringLiteral("lat"), QStringLiteral("la")},
    };
    return table;
}

QString slug(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar c : text.trimmed().toLower()) {
        const ushort u = c.unicode();
        if ((u >= 'a' && u <= 'z') || (u >= '0' && u <= '9')) {
            out.append(c);
        } else if (!out.isEmpty() && !out.endsWith(QLatin1Char('-'))) {
            out.append(QLatin1Char('-'));
        }
    }
    while (out.endsWith(QLatin1Char('-')))
        out.chop(1);
    if (out.size() > 32) {
        out = out.left(32);
        while (out.endsWith(QLatin1Char('-')))
            out.chop(1);
    }
    return out;
}

QString oneLine(const QString &text)
{
    QString out = text;
    out.replace(QLatin1Char('\r'), QLatin1Char(' '));
    out.replace(QLatin1Char('\n'), QLatin1Char(' '));
    out.replace(QLatin1Char('\t'), QLatin1Char(' '));
    while (out.contains(QLatin1String("  ")))
        out.replace(QLatin1String("  "), QStringLiteral(" "));
    return out.trimmed();
}

QString trackPrefix(const Segment &segment)
{
    if (segment.track.trimmed().isEmpty())
        return {};
    return QStringLiteral("[%1] ").arg(segment.track.trimmed());
}

QString escapeVtt(QString text)
{
    text.replace(QLatin1Char('&'), QLatin1String("&amp;"));
    text.replace(QLatin1Char('<'), QLatin1String("&lt;"));
    text.replace(QLatin1Char('>'), QLatin1String("&gt;"));
    return text;
}

QString isoTime(const QDateTime &time)
{
    return time.isValid() ? time.toUTC().toString(Qt::ISODateWithMs) : QString();
}

QDateTime parseTime(const QString &text)
{
    const QDateTime utc = QDateTime::fromString(text, Qt::ISODateWithMs);
    return utc.isValid() ? utc : QDateTime::fromString(text, Qt::ISODate);
}

// The pairing keys. A cue is identified by its track and its exact timeline,
// because BL1 writes the source cue's values unchanged.
QString cueKey(qint64 startMs, qint64 endMs, const QString &track)
{
    return QString::number(startMs) + QLatin1Char(':') + QString::number(endMs)
           + QLatin1Char(':') + track;
}

QString timeKey(qint64 startMs, qint64 endMs)
{
    return QString::number(startMs) + QLatin1Char(':') + QString::number(endMs);
}

QStringList translatedFiles(const QString &recordingPath, bool bilingualOnly)
{
    const QFileInfo info(recordingPath);
    const QString stem = info.completeBaseName();
    if (stem.isEmpty())
        return {};
    const QString prefix = stem + QLatin1Char('.');
    QStringList out;
    const QFileInfoList files =
        QDir(info.absolutePath()).entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo &file : files) {
        const QString name = file.fileName();
        if (!name.startsWith(prefix))
            continue;
        const QString rest = name.mid(prefix.size());
        // "<tag>.suffix", exactly one tag segment. The source
        // "<stem>.transcript.json" has one fewer dot and never matches, and a
        // tag is sanitized so it cannot contain a dot of its own.
        if (rest.count(QLatin1Char('.')) != 2)
            continue;
        const bool sidecar = rest.endsWith(QLatin1String(".transcript.json"));
        const bool bilingual = rest.endsWith(QLatin1String(".bilingual.srt"))
                               || rest.endsWith(QLatin1String(".bilingual.vtt"));
        // BL4: the translation-only pair belongs to the recording just like the
        // bilingual one, so History's delete cleanup has to see it. bilingualOnly
        // stays bilingual-only: bilingualPaths() names the "both languages" file.
        const bool translated = rest.endsWith(QLatin1String(".translated.srt"))
                                || rest.endsWith(QLatin1String(".translated.vtt"));
        if ((!bilingualOnly && (sidecar || translated)) || bilingual)
            out.append(file.absoluteFilePath());
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace

QString languageTag(const QString &target)
{
    const QString trimmed = target.trimmed();
    if (trimmed.isEmpty())
        return QStringLiteral("translation");
    const QString key = normalizedKey(trimmed);
    const auto it = aliases().constFind(key);
    if (it != aliases().constEnd())
        return it.value();
    const QString value = slug(trimmed);
    return value.isEmpty() ? QStringLiteral("translation") : value;
}

QString sidecarPath(const QString &recordingPath, const QString &target)
{
    if (recordingPath.trimmed().isEmpty())
        return {};
    return Transcript::artifactPath(recordingPath,
                                    languageTag(target) + QStringLiteral(".transcript.json"));
}

QString bilingualPath(const QString &recordingPath, const QString &target,
                      const QString &format)
{
    if (recordingPath.trimmed().isEmpty())
        return {};
    const QString suffix = format.trimmed().toLower();
    if (suffix != QLatin1String("srt") && suffix != QLatin1String("vtt"))
        return {};
    return Transcript::artifactPath(recordingPath,
                                    languageTag(target) + QStringLiteral(".bilingual.")
                                        + suffix);
}

QString bilingualPathForSidecar(const QString &sidecarPath, const QString &format)
{
    const QString suffix = format.trimmed().toLower();
    if (suffix != QLatin1String("srt") && suffix != QLatin1String("vtt"))
        return {};
    const QString path = sidecarPath.trimmed();
    const QString marker = QStringLiteral(".transcript.json");
    if (!path.endsWith(marker))
        return {};
    return path.left(path.size() - marker.size()) + QStringLiteral(".bilingual.") + suffix;
}

QString translatedPath(const QString &recordingPath, const QString &target,
                       const QString &format)
{
    if (recordingPath.trimmed().isEmpty())
        return {};
    const QString suffix = format.trimmed().toLower();
    if (suffix != QLatin1String("srt") && suffix != QLatin1String("vtt"))
        return {};
    return Transcript::artifactPath(recordingPath,
                                    languageTag(target) + QStringLiteral(".translated.")
                                        + suffix);
}

QString translatedPathForSidecar(const QString &sidecarPath, const QString &format)
{
    const QString suffix = format.trimmed().toLower();
    if (suffix != QLatin1String("srt") && suffix != QLatin1String("vtt"))
        return {};
    const QString path = sidecarPath.trimmed();
    const QString marker = QStringLiteral(".transcript.json");
    if (!path.endsWith(marker))
        return {};
    return path.left(path.size() - marker.size()) + QStringLiteral(".translated.") + suffix;
}

QString toBilingualSrt(const QVector<Segment> &segments, bool translationFirst)
{
    QString out;
    int index = 1;
    for (const Segment &segment : segments) {
        const QString source = oneLine(segment.source);
        const QString translation = segment.translated ? oneLine(segment.translation) : QString();
        if (source.isEmpty() && translation.isEmpty())
            continue;
        QStringList lines;
        if (translationFirst) {
            if (!translation.isEmpty())
                lines.append(translation);
            if (!source.isEmpty())
                lines.append(trackPrefix(segment) + source);
        } else {
            if (!source.isEmpty())
                lines.append(trackPrefix(segment) + source);
            if (!translation.isEmpty())
                lines.append(translation);
        }
        if (lines.isEmpty())
            continue;
        out += QString::number(index++) + QLatin1Char('\n');
        out += Transcript::timestamp(segment.startMs, QLatin1Char(','))
               + QStringLiteral(" --> ")
               + Transcript::timestamp(segment.endMs, QLatin1Char(',')) + QLatin1Char('\n');
        out += lines.join(QLatin1Char('\n')) + QStringLiteral("\n\n");
    }
    return out;
}

QString toBilingualVtt(const QVector<Segment> &segments, bool translationFirst)
{
    QString out = QStringLiteral("WEBVTT\n\n");
    for (const Segment &segment : segments) {
        const QString source = oneLine(segment.source);
        const QString translation = segment.translated ? oneLine(segment.translation) : QString();
        if (source.isEmpty() && translation.isEmpty())
            continue;
        QStringList lines;
        const QString sourceLine = source.isEmpty()
                                       ? QString()
                                       : QStringLiteral("<c.source>%1</c>")
                                             .arg(escapeVtt(trackPrefix(segment) + source));
        const QString translationLine = translation.isEmpty()
                                            ? QString()
                                            : QStringLiteral("<c.translation>%1</c>")
                                                  .arg(escapeVtt(translation));
        if (translationFirst) {
            if (!translationLine.isEmpty())
                lines.append(translationLine);
            if (!sourceLine.isEmpty())
                lines.append(sourceLine);
        } else {
            if (!sourceLine.isEmpty())
                lines.append(sourceLine);
            if (!translationLine.isEmpty())
                lines.append(translationLine);
        }
        if (lines.isEmpty())
            continue;
        out += Transcript::timestamp(segment.startMs, QLatin1Char('.'))
               + QStringLiteral(" --> ")
               + Transcript::timestamp(segment.endMs, QLatin1Char('.')) + QLatin1Char('\n');
        out += lines.join(QLatin1Char('\n')) + QStringLiteral("\n\n");
    }
    return out;
}

namespace {
// One row per sidecar segment, shaped exactly like the viewer's rows, so the
// translation-only writers reuse displayLines() for the fallback rule.
QVector<DisplayRow> rowsFromSegments(const QVector<Segment> &segments)
{
    QVector<DisplayRow> rows;
    rows.reserve(segments.size());
    for (const Segment &segment : segments) {
        DisplayRow row;
        row.startMs = segment.startMs;
        row.endMs = segment.endMs;
        row.track = segment.track;
        row.source = segment.source;
        row.translation = segment.translation;
        row.translated = segment.translated;
        rows.append(row);
    }
    return rows;
}
} // namespace

QString toTranslatedSrt(const QVector<Segment> &segments)
{
    QString out;
    int index = 1;
    for (const DisplayRow &row : rowsFromSegments(segments)) {
        const QVector<DisplayLine> lines =
            displayLines(row, ViewMode::Translation, false);
        QString text;
        for (const DisplayLine &line : lines) {
            text = oneLine(line.text);
            if (!text.isEmpty())
                break;
        }
        if (text.isEmpty())
            continue;
        out += QString::number(index++) + QLatin1Char('\n');
        out += Transcript::timestamp(row.startMs, QLatin1Char(','))
               + QStringLiteral(" --> ")
               + Transcript::timestamp(row.endMs, QLatin1Char(',')) + QLatin1Char('\n');
        out += text + QStringLiteral("\n\n");
    }
    return out;
}

QString toTranslatedVtt(const QVector<Segment> &segments)
{
    QString out = QStringLiteral("WEBVTT\n\n");
    for (const DisplayRow &row : rowsFromSegments(segments)) {
        QStringList lines;
        for (const DisplayLine &line : displayLines(row, ViewMode::Translation, false)) {
            const QString text = oneLine(line.text);
            if (text.isEmpty())
                continue;
            lines.append(QStringLiteral("<c.%1>%2</c>")
                             .arg(line.isTranslation ? QStringLiteral("translation")
                                                     : QStringLiteral("source"),
                                  escapeVtt(text)));
        }
        if (lines.isEmpty())
            continue;
        out += Transcript::timestamp(row.startMs, QLatin1Char('.'))
               + QStringLiteral(" --> ")
               + Transcript::timestamp(row.endMs, QLatin1Char('.')) + QLatin1Char('\n');
        out += lines.join(QLatin1Char('\n')) + QStringLiteral("\n\n");
    }
    return out;
}

QString toJson(const Document &document)
{
    QJsonObject root;
    root.insert(QStringLiteral("format"), QString::fromLatin1(kFormatName));
    root.insert(QStringLiteral("version"), kFormatVersion);
    root.insert(QStringLiteral("recording"), document.recording);
    root.insert(QStringLiteral("sourceTranscript"), document.sourceTranscript);
    root.insert(QStringLiteral("sourceLanguage"), document.sourceLanguage);
    root.insert(QStringLiteral("target"), document.target);
    root.insert(QStringLiteral("targetTag"),
                document.targetTag.isEmpty() ? languageTag(document.target) : document.targetTag);
    root.insert(QStringLiteral("model"), document.model);
    root.insert(QStringLiteral("endpointHost"), document.endpointHost);
    root.insert(QStringLiteral("created"), isoTime(document.created));
    root.insert(QStringLiteral("track"), document.track);

    QJsonArray segments;
    for (const Segment &segment : document.segments) {
        QJsonObject entry;
        entry.insert(QStringLiteral("startMs"), segment.startMs);
        entry.insert(QStringLiteral("endMs"), segment.endMs);
        entry.insert(QStringLiteral("track"), segment.track);
        entry.insert(QStringLiteral("source"), segment.source);
        entry.insert(QStringLiteral("translation"), segment.translation);
        entry.insert(QStringLiteral("translated"), segment.translated);
        segments.append(entry);
    }
    root.insert(QStringLiteral("segments"), segments);
    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented));
}

bool fromJson(const QByteArray &json, Document *document, QString *error)
{
    if (!document) {
        if (error)
            *error = QStringLiteral("no document");
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (!doc.isObject()) {
        if (error)
            *error = parseError.errorString();
        return false;
    }
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("format")).toString()
        != QString::fromLatin1(kFormatName)) {
        if (error)
            *error = QStringLiteral("not a Unisic translation sidecar");
        return false;
    }
    if (root.value(QStringLiteral("version")).toInt() != kFormatVersion) {
        if (error)
            *error = QStringLiteral("unsupported translation sidecar version");
        return false;
    }

    Document out;
    out.recording = root.value(QStringLiteral("recording")).toString();
    out.sourceTranscript = root.value(QStringLiteral("sourceTranscript")).toString();
    out.sourceLanguage = root.value(QStringLiteral("sourceLanguage")).toString();
    out.target = root.value(QStringLiteral("target")).toString();
    out.targetTag = root.value(QStringLiteral("targetTag")).toString();
    out.model = root.value(QStringLiteral("model")).toString();
    out.endpointHost = root.value(QStringLiteral("endpointHost")).toString();
    out.created = parseTime(root.value(QStringLiteral("created")).toString());
    out.track = root.value(QStringLiteral("track")).toString();

    const QJsonArray segments = root.value(QStringLiteral("segments")).toArray();
    for (const QJsonValue &value : segments) {
        if (!value.isObject()) {
            if (error)
                *error = QStringLiteral("a translation segment is not an object");
            return false;
        }
        const QJsonObject entry = value.toObject();
        Segment segment;
        segment.startMs = entry.value(QStringLiteral("startMs")).toInteger(0);
        segment.endMs = entry.value(QStringLiteral("endMs")).toInteger(0);
        if (segment.endMs < segment.startMs)
            segment.endMs = segment.startMs;
        segment.track = entry.value(QStringLiteral("track")).toString();
        segment.source = entry.value(QStringLiteral("source")).toString();
        segment.translation = entry.value(QStringLiteral("translation")).toString();
        segment.translated =
            entry.contains(QStringLiteral("translated"))
                ? entry.value(QStringLiteral("translated")).toBool()
                : !segment.translation.trimmed().isEmpty();
        out.segments.append(segment);
    }
    *document = out;
    return true;
}

QStringList companionPaths(const QString &recordingPath)
{
    return translatedFiles(recordingPath, false);
}

QStringList bilingualPaths(const QString &recordingPath)
{
    return translatedFiles(recordingPath, true);
}

QVector<TranslationInfo> translationsFor(const QString &recordingPath, int *unreadable)
{
    if (unreadable)
        *unreadable = 0;
    const QFileInfo recording(recordingPath);
    const QString prefix = recording.completeBaseName() + QLatin1Char('.');
    QVector<TranslationInfo> out;
    for (const QString &path : translatedFiles(recordingPath, false)) {
        // translatedFiles() also returns the bilingual and translation-only
        // SRT/VTT; only the self-contained sidecar carries the texts.
        if (!path.endsWith(QLatin1String(".transcript.json")))
            continue;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            if (unreadable)
                ++*unreadable;
            continue;
        }
        Document document;
        QString error;
        if (!fromJson(file.readAll(), &document, &error)) {
            if (unreadable)
                ++*unreadable;
            continue;
        }
        TranslationInfo info;
        info.path = path;
        const QString name = QFileInfo(path).fileName();
        const QString fileTag = name.mid(prefix.size()).section(QLatin1Char('.'), 0, 0);
        info.tag = document.targetTag.trimmed().isEmpty() ? fileTag
                                                          : document.targetTag.trimmed();
        info.target = document.target.trimmed().isEmpty() ? info.tag
                                                          : document.target.trimmed();
        info.model = document.model;
        info.track = document.track;
        info.segmentCount = document.segments.size();
        for (const Segment &segment : document.segments) {
            if (segment.translated && !segment.translation.trimmed().isEmpty())
                ++info.translatedCount;
        }
        out.append(info);
    }
    std::sort(out.begin(), out.end(),
              [](const TranslationInfo &a, const TranslationInfo &b) {
                  const int byTarget = QString::localeAwareCompare(a.target, b.target);
                  if (byTarget != 0)
                      return byTarget < 0;
                  const int byTag = QString::localeAwareCompare(a.tag, b.tag);
                  if (byTag != 0)
                      return byTag < 0;
                  return a.path < b.path;
              });
    return out;
}

QVector<DisplayRow> displayRows(const QVector<Transcript::Segment> &source,
                                const Document *translation)
{
    QVector<DisplayRow> rows;
    rows.reserve(source.size());

    QHash<QString, QVector<int>> byTrackAndTime;
    QHash<QString, QVector<int>> byTime;
    QVector<bool> used;
    if (translation) {
        used = QVector<bool>(translation->segments.size(), false);
        for (int i = 0; i < translation->segments.size(); ++i) {
            const Segment &segment = translation->segments.at(i);
            if (segment.track.trimmed().isEmpty())
                byTime[timeKey(segment.startMs, segment.endMs)].append(i);
            else
                byTrackAndTime[cueKey(segment.startMs, segment.endMs, segment.track)].append(i);
        }
    }

    // Consume the first unused candidate. Each sidecar cue is shown at most
    // once, so two source cues cannot both claim one translation.
    const auto take = [&used](QHash<QString, QVector<int>> &map,
                              const QString &key) -> int {
        auto it = map.find(key);
        if (it == map.end())
            return -1;
        QVector<int> &candidates = it.value();
        while (!candidates.isEmpty()) {
            const int index = candidates.takeFirst();
            if (!used.at(index)) {
                used[index] = true;
                return index;
            }
        }
        return -1;
    };

    for (const Transcript::Segment &segment : source) {
        DisplayRow row;
        row.startMs = segment.startMs;
        row.endMs = segment.endMs;
        row.track = segment.track;
        row.source = segment.text;
        if (translation) {
            int index = take(byTrackAndTime,
                             cueKey(segment.startMs, segment.endMs, segment.track));
            if (index < 0) {
                // Only a sidecar written without a track may fall back to the
                // timeline alone; a cue from another track must not be shown
                // under this one.
                index = take(byTime, timeKey(segment.startMs, segment.endMs));
            }
            if (index >= 0) {
                const Segment &translated = translation->segments.at(index);
                if (translated.translated
                    && !translated.translation.trimmed().isEmpty()) {
                    row.translation = translated.translation;
                    row.translated = true;
                }
            }
        }
        rows.append(row);
    }
    return rows;
}

QVector<DisplayLine> displayLines(const DisplayRow &row, ViewMode mode,
                                  bool translationFirst)
{
    const DisplayLine sourceLine{row.source, false};
    if (mode == ViewMode::Source)
        return {sourceLine};
    const bool hasTranslation = row.translated && !row.translation.trimmed().isEmpty();
    if (!hasTranslation)
        return {sourceLine};
    const DisplayLine translationLine{row.translation, true};
    if (mode == ViewMode::Translation)
        return {translationLine};
    if (translationFirst)
        return {translationLine, sourceLine};
    return {sourceLine, translationLine};
}

QVector<AssEvent> assEvents(const QVector<DisplayRow> &rows, ViewMode mode,
                            bool translationFirst, bool includeTrackLabels)
{
    QVector<AssEvent> events;
    events.reserve(rows.size());
    for (const DisplayRow &row : rows) {
        DisplayRow drawn = row;
        if (includeTrackLabels && !row.track.trimmed().isEmpty()
            && !row.source.trimmed().isEmpty()) {
            drawn.source = QStringLiteral("[%1] %2").arg(row.track.trimmed(), row.source);
        }
        const QVector<DisplayLine> lines = displayLines(drawn, mode, translationFirst);
        AssEvent event;
        event.startMs = qMax<qint64>(0, row.startMs);
        event.endMs = qMax(event.startMs + 10, row.endMs);
        for (const DisplayLine &line : lines) {
            const QString text = oneLine(line.text);
            if (text.isEmpty())
                continue;
            event.lines.append(DisplayLine{text, line.isTranslation});
        }
        // A two-track row whose other side is missing produces one empty
        // DisplayLine; dropping the whole event when both sides are empty is
        // what keeps it out of the ASS instead of writing a blank cue.
        if (!event.lines.isEmpty())
            events.append(event);
    }
    return events;
}

QVector<DisplayRow> pairTracks(const QVector<Transcript::Segment> &first,
                               const QVector<Transcript::Segment> &second,
                               qint64 nearestWindowMs)
{
    QVector<Transcript::Segment> a;
    QVector<Transcript::Segment> b;
    for (const Transcript::Segment &segment : first) {
        if (!segment.text.trimmed().isEmpty())
            a.append(segment);
    }
    for (const Transcript::Segment &segment : second) {
        if (!segment.text.trimmed().isEmpty())
            b.append(segment);
    }
    const auto byTime = [](const Transcript::Segment &left,
                           const Transcript::Segment &right) {
        if (left.startMs != right.startMs)
            return left.startMs < right.startMs;
        return left.endMs < right.endMs;
    };
    std::sort(a.begin(), a.end(), byTime);
    std::sort(b.begin(), b.end(), byTime);

    QVector<DisplayRow> rows;
    rows.reserve(a.size() + b.size());
    const qint64 window = qMax<qint64>(0, nearestWindowMs);
    int i = 0;
    int j = 0;
    while (i < a.size() || j < b.size()) {
        if (i >= a.size()) {
            DisplayRow row;
            row.startMs = b.at(j).startMs;
            row.endMs = b.at(j).endMs;
            row.track = b.at(j).track;
            row.translation = b.at(j).text;
            row.translated = true;
            rows.append(row);
            ++j;
            continue;
        }
        if (j >= b.size()) {
            DisplayRow row;
            row.startMs = a.at(i).startMs;
            row.endMs = a.at(i).endMs;
            row.track = a.at(i).track;
            row.source = a.at(i).text;
            rows.append(row);
            ++i;
            continue;
        }
        const Transcript::Segment &left = a.at(i);
        const Transcript::Segment &right = b.at(j);
        const bool overlap = left.startMs < right.endMs && right.startMs < left.endMs;
        bool pair = overlap;
        if (!pair) {
            const qint64 gap = left.endMs <= right.startMs
                                   ? right.startMs - left.endMs
                                   : left.startMs - right.endMs;
            pair = gap >= 0 && gap <= window;
        }
        if (pair) {
            DisplayRow row;
            row.startMs = qMin(left.startMs, right.startMs);
            row.endMs = qMax(left.endMs, right.endMs);
            row.track = left.track;
            row.source = left.text;
            row.translation = right.text;
            row.translated = true;
            rows.append(row);
            ++i;
            ++j;
            continue;
        }
        // No overlap and the gap is too wide: the earlier cue cannot match
        // anything later, so it stays on its own line.
        if (left.endMs <= right.startMs) {
            DisplayRow row;
            row.startMs = left.startMs;
            row.endMs = left.endMs;
            row.track = left.track;
            row.source = left.text;
            rows.append(row);
            ++i;
        } else {
            DisplayRow row;
            row.startMs = right.startMs;
            row.endMs = right.endMs;
            row.track = right.track;
            row.translation = right.text;
            row.translated = true;
            rows.append(row);
            ++j;
        }
    }
    std::stable_sort(rows.begin(), rows.end(),
                     [](const DisplayRow &left, const DisplayRow &right) {
                         if (left.startMs != right.startMs)
                             return left.startMs < right.startMs;
                         return left.endMs < right.endMs;
                     });
    return rows;
}

} // namespace Bilingual
