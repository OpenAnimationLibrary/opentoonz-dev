// Standalone Qt Core test. Build with assertions enabled.
#include "../scenezip.h"
#include <cassert>

int main() {
  QTemporaryDir temp;
  assert(temp.isValid());
  QDir dir(temp.path());
  QFile source(dir.filePath("source"));
  assert(source.open(QIODevice::WriteOnly));
  assert(source.write("sample") == 6);
  source.close();
  const QString path = dir.filePath("test.zip");
  const auto proceed = [](int) { return true; };
  auto makeZip = [&](const QString &scene, bool project) {
    SimpleZipWriter writer(path);
    assert(writer.addDirectory("Village"));
    if (project) {
      assert(writer.addFile("Village/Village_otprj.xml", source.fileName()));
      assert(writer.addDirectory("Village/scenes"));
      assert(writer.addFile("Village/scenes/B.tnz", source.fileName()));
    }
    assert(writer.addFile("Village/" + scene, source.fileName()));
    assert(writer.close());
  };
  {
    makeZip("scenes/A.tnz", true);
    SceneZip project;
    assert(project.inspect(path) && project.scenes.size() == 2);
    assert(dir.mkdir("Village"));
    assert(!project.extract(dir, "Village", proceed));
    assert(!project.extract(dir, "../escape", proceed));
    assert(!project.extract(dir, "Cancel", [](int n) { return n == 0; }));
    assert(!dir.exists("Cancel"));
    assert(project.extract(dir, "Copy", proceed));
    assert(dir.exists("Copy/Copy_otprj.xml"));
    assert(!dir.exists("Copy/Village_otprj.xml"));
    assert(dir.exists("Copy/scenes/B.tnz"));
    assert(!dir.exists("Village/scenes"));
    assert(project.extract(QDir(dir.filePath("new/projects")), "Test", proceed));
  }
  {
    makeZip("Café.tnz", false);
    SceneZip standalone;
    assert(standalone.inspect(path));
    assert(standalone.extract(dir, "Standalone", proceed));
    QFile result(dir.filePath("Standalone/Café.tnz"));
    assert(result.open(QIODevice::ReadOnly) && result.readAll() == "sample");
  }
  {
    QFile damaged(path);
    assert(damaged.open(QIODevice::ReadWrite));
    const int pos = damaged.readAll().indexOf("sample");
    assert(pos >= 0 && damaged.seek(pos) && damaged.write("X") == 1);
    damaged.close();
    SceneZip bad;
    assert(bad.inspect(path) && !bad.extract(dir, "Bad", proceed));
    assert(!dir.exists("Bad"));
  }
  for (const QString &pathPart : QStringList{"../A.tnz", "D:/A.tnz",
                                            "CON.tnz", "missing.txt"}) {
    makeZip(pathPart, false);
    SceneZip invalid;
    assert(!invalid.inspect(path));
  }
}
