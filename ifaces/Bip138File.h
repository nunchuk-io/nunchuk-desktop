#ifndef BIP138FILE_H
#define BIP138FILE_H

#include <QByteArray>
#include <QString>

namespace Bip138File {
QString parse(const QByteArray &data);
QString read(const QString &localPath);
bool write(const QString &localPath, const QString &base64);
}

#endif // BIP138FILE_H
