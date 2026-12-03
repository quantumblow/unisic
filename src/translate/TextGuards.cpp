#include "TextGuards.h"

#include <QRegularExpression>

namespace {

bool endsOnWord(const QString &s)
{
    static const QRegularExpression re(QStringLiteral("[\\p{L}\\p{N}]$"));
    return re.match(s).hasMatch();
}

bool hasCjk(const QString &s)
{
    static const QRegularExpression re(QStringLiteral("\\p{Han}"));
    return re.match(s).hasMatch();
}

} // namespace

namespace TextGuards {

QString normalized(const QString &line)
{
    const QString s = line.trimmed();
    if (s.isEmpty() || !endsOnWord(s))
        return s;
    // Version strings, sizes and counts are labels, not sentences.
    static const QRegularExpression numeric(
        QStringLiteral(R"(^[\p{N}.,:%+/\-\s]+$)"));
    if (numeric.match(s).hasMatch())
        return s;
    return s + (hasCjk(s) ? QStringLiteral("。") : QStringLiteral("."));
}

Protected protectAcronyms(const QString &line)
{
    Protected p;
    static const QRegularExpression re(
        QStringLiteral(R"((?<![A-Za-z0-9])([A-Z][A-Z0-9]{1,})(?![A-Za-z0-9]))"));
    QString out;
    int last = 0;
    auto it = re.globalMatch(line);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString token = m.captured(1);
        out += line.mid(last, m.capturedStart(1) - last) + QLatin1Char('x')
               + token + QLatin1Char('x');
        last = m.capturedEnd(1);
        p.tokens << token;
    }
    out += line.mid(last);
    p.text = out;
    return p;
}

QString restoreAcronyms(const QString &translated, const QStringList &tokens)
{
    QString out = translated;
    for (const QString &token : tokens) {
        // The model sometimes pads an unfamiliar token with spaces, so accept
        // "xPNGx" and "x PNG x" alike.
        QRegularExpression re(QStringLiteral("x\\s*%1\\s*x")
                                  .arg(QRegularExpression::escape(token)));
        out.replace(re, token);
    }
    return out;
}

bool looksDegenerate(const QString &source, const QString &translated)
{
    Q_UNUSED(source);
    const QString t = translated.trimmed();
    if (t.isEmpty())
        return true;
    // The same short unit three or more times in a row.
    static const QRegularExpression repeatedUnit(
        QStringLiteral(R"((.{2,8}?)\1{2,})"));
    if (repeatedUnit.match(t).hasMatch())
        return true;
    // One character repeated four or more times.
    static const QRegularExpression repeatedChar(QStringLiteral(R"((.)\1{3,})"));
    return repeatedChar.match(t).hasMatch();
}

bool looksUnchanged(const QString &source, const QString &translation)
{
    const auto squash = [](const QString &text) {
        QString out;
        out.reserve(text.size());
        for (const QChar c : text) {
            if (!c.isSpace())
                out.append(c);
        }
        return out;
    };
    const QString from = squash(source);
    return !from.isEmpty() && from == squash(translation);
}

} // namespace TextGuards
