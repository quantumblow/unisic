#pragma once

#include <QByteArray>
#include <QVector>
#include <QtEndian>

// A minimal stored ZIP writer for the archive tests. It is deliberately not a
// general zip implementation: only the fields TranslationArchive reads are
// filled, CRCs stay zero, and the caller controls the entry names (including
// unsafe ones) to exercise the reader's checks.
inline QByteArray makeStoredZip(const QVector<QPair<QString, QByteArray>> &entries,
                                quint16 method = 0)
{
    QByteArray out;
    QByteArray central;
    const auto put16 = [](QByteArray &b, quint16 v) {
        char raw[2];
        qToLittleEndian(v, raw);
        b.append(raw, 2);
    };
    const auto put32 = [](QByteArray &b, quint32 v) {
        char raw[4];
        qToLittleEndian(v, raw);
        b.append(raw, 4);
    };
    for (const auto &entry : entries) {
        const QByteArray name = entry.first.toUtf8();
        const QByteArray data = entry.second;
        const quint32 offset = quint32(out.size());
        put32(out, 0x04034b50);
        put16(out, 20);          // version needed
        put16(out, 0);           // flags
        put16(out, method);
        put16(out, 0);           // time
        put16(out, 0);           // date
        put32(out, 0);           // crc (the reader verifies SHA-256 instead)
        put32(out, quint32(data.size()));
        put32(out, quint32(data.size()));
        put16(out, quint16(name.size()));
        put16(out, 0);           // extra
        out.append(name);
        out.append(data);

        put32(central, 0x02014b50);
        put16(central, 20);      // version made by
        put16(central, 20);      // version needed
        put16(central, 0);       // flags
        put16(central, method);
        put16(central, 0);
        put16(central, 0);
        put32(central, 0);
        put32(central, quint32(data.size()));
        put32(central, quint32(data.size()));
        put16(central, quint16(name.size()));
        put16(central, 0);       // extra
        put16(central, 0);       // comment
        put16(central, 0);       // disk
        put16(central, 0);       // internal attrs
        put32(central, 0);       // external attrs
        put32(central, offset);
        central.append(name);
    }
    const quint32 centralOffset = quint32(out.size());
    out.append(central);
    put32(out, 0x06054b50);
    put16(out, 0);               // disk
    put16(out, 0);               // central disk
    put16(out, quint16(entries.size()));
    put16(out, quint16(entries.size()));
    put32(out, quint32(central.size()));
    put32(out, centralOffset);
    put16(out, 0);               // comment
    return out;
}
