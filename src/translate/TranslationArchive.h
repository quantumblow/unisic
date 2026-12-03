#pragma once

#include <QString>
#include <QStringList>

namespace Translate {

// Extracts the five pinned model files from the release ZIP. The archive is
// created with ZIP_STORED on purpose: the model is an int8 blob that does not
// compress, and a stored-only reader keeps the app free of a zip library or a
// private Qt API. Unknown entries (LICENSE, NOTICE) are skipped; an entry may
// only be one of `expectedFiles`, with no path separators, so an archive can
// never write outside `destDir`.
//
// The caller hashes every extracted file against its own size and SHA-256 pin;
// this function checks the ZIP structure, the entry sizes and that every
// expected name was present. `error` is technical detail for the wrapper's
// translated message.
bool extractStoredZip(const QString &zipPath, const QString &destDir,
                      const QStringList &expectedFiles, QString *error);

} // namespace Translate
