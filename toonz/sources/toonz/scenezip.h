#pragma once

#include "simplezipwriter.h"

#include <QDir>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <QtEndian>
#include <functional>

// Accept only the single-root, stored ZIP layout written by Export Scene.
// Contiguous local records bound the total extracted bytes by the input size.
class SceneZip {
  struct Entry {
    QString path;
    qint64 offset;
    quint32 size, crc;
    bool directory;
  };
  QFile m_file;
  QVector<Entry> m_entries;

  static quint16 word(const QByteArray &b, int i) {
    return qFromLittleEndian<quint16>(b.constData() + i);
  }
  static quint32 number(const QByteArray &b, int i) {
    return qFromLittleEndian<quint32>(b.constData() + i);
  }

public:
  QString root;
  QStringList scenes;

  static bool validName(const QString &name) {
    static const QRegularExpression invalid(
        R"zip([\\/:*?"<>|\x00-\x1f]|[. ]$|^(CON|PRN|AUX|NUL|COM[1-9\x{00b9}\x{00b2}\x{00b3}]|LPT[1-9\x{00b9}\x{00b2}\x{00b3}]) *(?:\.|$))zip",
        QRegularExpression::CaseInsensitiveOption);
    return !name.isEmpty() && name.size() <= 255 &&
           !invalid.match(name).hasMatch();
  }

  bool inspect(const QString &path) {
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::ReadOnly) || m_file.size() < 22 ||
        !m_file.seek(m_file.size() - 22))
      return false;
    const QByteArray end = m_file.read(22);
    if (end.size() != 22 || number(end, 0) != 0x06054b50 ||
        number(end, 4) || word(end, 8) != word(end, 10) || word(end, 20))
      return false;
    const qint64 central = number(end, 16);
    if (central + number(end, 12) != m_file.size() - 22 ||
        number(end, 12) > 32 * 1024 * 1024)
      return false;

    QSet<QString> seen;
    qint64 nextLocal = 0, cursor = central;
    for (int i = 0; i < word(end, 10); ++i) {
      if (!m_file.seek(cursor)) return false;
      const QByteArray h = m_file.read(46);
      if (h.size() != 46 || number(h, 0) != 0x02014b50 ||
          word(h, 8) != 0x0808 || word(h, 10) || number(h, 20) != number(h, 24) ||
          number(h, 30) || word(h, 34) || number(h, 42) != nextLocal ||
          word(h, 28) > 4096)
        return false;
      const QByteArray raw = m_file.read(word(h, 28));
      cursor = m_file.pos();
      QString name = QString::fromUtf8(raw);
      if (raw.size() != word(h, 28) || name.toUtf8() != raw) return false;
      const bool dir = name.endsWith('/');
      if (number(h, 38) != (dir ? 16u : 0u)) return false;
      if (dir) name.chop(1);
      const QStringList parts = name.split('/');
      if (parts.size() > 128) return false;
      for (const QString &part : parts)
        if (!validName(part)) return false;
      const QString key = name.normalized(QString::NormalizationForm_C).toCaseFolded();
      if (seen.contains(key)) return false;
      seen.insert(key);
      if (!i) {
        if (!dir || parts.size() != 1) return false;
        root = name;
      } else if (parts.size() < 2 || parts.first() != root) {
        return false;
      }

      const quint32 size = number(h, 24), crc = number(h, 16);
      if ((dir && size) || !m_file.seek(nextLocal)) return false;
      const QByteArray local = m_file.read(30);
      if (local.size() != 30 || number(local, 0) != 0x04034b50 ||
          word(local, 6) != 0x0808 || word(local, 8) ||
          word(local, 26) != raw.size() || word(local, 28) ||
          m_file.read(raw.size()) != raw)
        return false;
      const qint64 data = m_file.pos();
      nextLocal = data + size + 16;
      if (nextLocal > central || !m_file.seek(data + size)) return false;
      const QByteArray desc = m_file.read(16);
      if (desc.size() != 16 || number(desc, 0) != 0x08074b50 ||
          number(desc, 4) != crc || number(desc, 8) != size ||
          number(desc, 12) != size || (dir && crc))
        return false;
      if (!i) continue;
      const QString relative = name.mid(root.size() + 1);
      m_entries.append(Entry{relative, data, size, crc, dir});
      if (!dir && relative.endsWith(".tnz", Qt::CaseInsensitive))
        scenes.append(relative);
    }
    return nextLocal == central && cursor == m_file.size() - 22 &&
           !scenes.isEmpty();
  }

  bool extract(QDir parent, const QString &name,
               const std::function<bool(int)> &progress) {
    if (!validName(name) || parent.exists(name) || !parent.mkpath("."))
      return false;
    QTemporaryDir stage(parent.filePath(".ot-import-XXXXXX"));
    if (!stage.isValid()) return false;
    QDir work(stage.path());
    int percent = 0;
    for (const Entry &entry : m_entries) {
      if (!progress(percent)) return false;
      QString path = entry.path;
      if (path == root + "_otprj.xml") path = name + "_otprj.xml";
      if (entry.directory) {
        if (!work.mkpath(path)) return false;
        continue;
      }
      QFile file(work.filePath(path));
      if (!work.mkpath(QFileInfo(path).path()) ||
          !file.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
          !m_file.seek(entry.offset))
        return false;
      quint32 crc = 0;
      for (quint32 left = entry.size; left;) {
        const QByteArray block = m_file.read(qMin(left, 1024u * 1024u));
        if (block.isEmpty() || file.write(block) != block.size()) return false;
        crc = SimpleZipWriter::updateCrc32(crc, block);
        left -= block.size();
        percent = int(100 * m_file.pos() / m_file.size());
        if (!progress(percent)) return false;
      }
      if (!file.flush() || crc != entry.crc) return false;
    }
    if (parent.exists(name) || !parent.rename(stage.path(), parent.filePath(name)))
      return false;
    stage.setAutoRemove(false);
    return true;
  }
};
