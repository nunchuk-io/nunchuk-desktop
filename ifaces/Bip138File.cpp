#include "Bip138File.h"
#include <QFile>
#include <QSaveFile>

namespace {
constexpr qint64 kMaxFileSize = 5 * 1024 * 1024;

QByteArray decode(QByteArray text)
{
    if (text.startsWith("\xEF\xBB\xBF")) {
        text.remove(0, 3);
    }
    text = text.simplified().replace(' ', "");
    const auto decoded = QByteArray::fromBase64Encoding(text, QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || !decoded.decoded.startsWith("BIP138")) {
        return {};
    }
    return decoded.decoded;
}
}

QString Bip138File::parse(const QByteArray &data)
{
    if (data.size() > kMaxFileSize) {
        return {};
    }
    const QByteArray raw = data.startsWith("BIP138") ? data : decode(data);
    return QString::fromLatin1(raw.toBase64());
}

QString Bip138File::read(const QString &localPath)
{
    QFile file(localPath);
    if (localPath.isEmpty() || !file.open(QIODevice::ReadOnly) || file.size() > kMaxFileSize) {
        return {};
    }
    return parse(file.readAll());
}

bool Bip138File::write(const QString &localPath, const QString &base64)
{
    const QByteArray raw = decode(base64.toLatin1());
    if (localPath.isEmpty() || raw.isEmpty()) {
        return false;
    }
    QSaveFile file(localPath);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (file.write(raw) != raw.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}
