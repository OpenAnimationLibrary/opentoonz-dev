#include "scenezip.h"
#include "iocommand.h"
#include "menubarcommandids.h"
#include "tenv.h"
#include "toonzqt/menubarcommand.h"

#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>

namespace {
class ImportSceneZip final : public MenuItemHandler {
  Q_DECLARE_TR_FUNCTIONS(ImportSceneZip)
public:
  ImportSceneZip() : MenuItemHandler(MI_ImportSceneZip) {}

  void execute() override {
    QWidget *parent = QApplication::activeWindow();
    const QString title = tr("Scene from ZIP");
    const QString path = QFileDialog::getOpenFileName(
        parent, title, QString(), tr("ZIP archives (*.zip)"));
    if (path.isEmpty()) return;
    SceneZip archive;
    if (!archive.inspect(path)) {
      QMessageBox::warning(parent, title,
                           tr("Cannot read this scene archive. Select a ZIP "
                              "created by OpenToonz Export Scene."));
      return;
    }

    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    QFormLayout form(&dialog);
    QComboBox scenes;
    scenes.addItems(archive.scenes);
    form.addRow(tr("Open scene:"), &scenes);
    QLineEdit folder((TEnv::getStuffDir() + "projects").getQString());
    QPushButton browse(tr("Browse..."));
    QHBoxLayout location;
    location.addWidget(&folder);
    location.addWidget(&browse);
    form.addRow(tr("Extract to:"), &location);
    QLineEdit name(archive.root);
    form.addRow(tr("Project or folder name:"), &name);
    QLabel notice;
    notice.setTextFormat(Qt::PlainText);
    form.addRow(&notice);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto confirm = buttons.button(QDialogButtonBox::Ok);
    confirm->setText(tr("Extract and Open"));
    form.addRow(&buttons);
    auto validate = [&]() {
      QString warning;
      const QDir dir(folder.text());
      if (folder.text().isEmpty() || !dir.isAbsolute())
        warning = tr("Choose an absolute destination folder.");
      else if (!SceneZip::validName(name.text()))
        warning = tr("Enter a valid folder name.");
      else if (dir.exists(name.text()) ||
               QFileInfo(dir.filePath(name.text())).isSymLink())
        warning = tr("This name is already in use. Choose another name.");
      notice.setText(warning.isEmpty()
                         ? QDir::toNativeSeparators(dir.filePath(name.text()))
                         : warning);
      confirm->setEnabled(warning.isEmpty());
    };
    connect(&folder, &QLineEdit::textChanged, &dialog, validate);
    connect(&name, &QLineEdit::textChanged, &dialog, validate);
    connect(&browse, &QPushButton::clicked, &dialog, [&]() {
      const QString dir = QFileDialog::getExistingDirectory(
          &dialog, tr("Extract to"), folder.text());
      if (!dir.isEmpty()) folder.setText(dir);
    });
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    validate();
    name.selectAll();
    name.setFocus();
    if (dialog.exec() != QDialog::Accepted || !IoCmd::saveSceneIfNeeded(title))
      return;

    QDir target(folder.text());
    const QString dest = target.filePath(name.text());
    QProgressDialog progress(tr("Extracting scene archive..."), tr("Cancel"),
                             0, 100, parent);
    progress.setWindowModality(Qt::ApplicationModal);
    const bool ok = archive.extract(target, name.text(), [&](int percent) {
      progress.setValue(percent);
      return !progress.wasCanceled();
    });
    progress.hide();
    if (!ok) {
      if (!progress.wasCanceled())
        QMessageBox::warning(parent, title,
                             tr("Could not extract to %1. Check the archive, "
                                "destination and available disk space.").arg(dest));
      return;
    }
    const QString scene = QDir(dest).filePath(scenes.currentText());
    if (!IoCmd::loadScene(TFilePath(scene.toStdWString()), true, false))
      QMessageBox::information(parent, title,
                               tr("The extracted files are in %1.").arg(dest));
  }
} importSceneZip;
}  // namespace
