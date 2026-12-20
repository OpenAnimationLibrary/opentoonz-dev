// OT-Dev only. Run from a writable portable package with a trusted magick.exe.
#include "texternfx.h"
#include "texception.h"
#include "tiio_std.h"
#include "tnzimage.h"
#include "tstream.h"
#include "tthread.h"
#include "ttile.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QSaveFile>
#include <cstdio>

namespace {
class NegateFixture final : public TBaseRasterFx {
  FX_DECLARATION(NegateFixture)
public:
  bool canHandle(const TRenderSettings &, double) override { return true; }
  bool doGetBBox(double, TRectD &box, const TRenderSettings &) override {
    box = TRectD(0, 0, 8, 8);
    return true;
  }
  void compute(TTile &tile, double frame, const TRenderSettings &ri) override {
    doCompute(tile, frame, ri);
  }
  void doCompute(TTile &tile, double, const TRenderSettings &) override {
    TRaster32P raster = tile.getRaster();
    raster->fill(TPixel32(18, 52, 86, 255));
  }
};
FX_IDENTIFIER(NegateFixture, "otdevNegateFixture")

bool checkPixels(TExternalProgramFx *fx) {
  TFxP source = new NegateFixture();
  if (!fx || !fx->getInputPort("src")) return false;
  fx->connect("src", source.getPointer());
  TRaster32P raster(8, 8);
  TTile tile(raster);
  TRenderSettings settings;
  fx->doCompute(tile, 1.0, settings);
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 8; ++x) {
      const auto pixel = raster->pixels(y)[x];
      if (pixel.r != 237 || pixel.g != 203 || pixel.b != 169 || pixel.m != 255)
        return false;
    }
  fx->disconnect("src");
  return true;
}

int run(const QString &program, bool install) {
  QFileInfo exe(program);
  if (!exe.isAbsolute() || !exe.isFile() || !exe.isExecutable()) return 2;
  const QString folder = QCoreApplication::applicationDirPath() + "/plugins/externFxs";
  if (!QDir().mkpath(folder)) return 3;
  const QString name = install ? "ImageMagickNegate" : "OTDevNegateTest";
  QFile xml(folder + "/" + name + ".xml");
  if (!xml.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return 4;
  struct Cleanup {
    QFile &file;
    bool keep;
    ~Cleanup() { if (!keep) file.remove(); }
  } cleanup{xml, false};
  const auto data = QString(
      "<externFx>\n"
      "  <executable path=\"%1\" args=\"$src -channel RGB -negate +channel PNG32:$out\"/>\n"
      "  <inport name=\"src\" ext=\"png\"/>\n"
      "  <outport name=\"out\" ext=\"png\"/>\n"
      "</externFx>\n").arg(QDir::fromNativeSeparators(exe.absoluteFilePath()).toHtmlEscaped()).toUtf8();
  if (xml.write(data) != data.size() || !xml.flush()) return 5;
  xml.close();
  TFxP fx = TExternFx::create(name.toStdString());
  auto *node = dynamic_cast<TExternalProgramFx *>(fx.getPointer());
  if (!checkPixels(node)) return 6;
  std::puts("PASS factory -> ImageMagick -> 64 inverted pixels");
  QTemporaryDir tmp;
  if (!tmp.isValid()) return 7;
  const TFilePath path((tmp.path() + "/negate.xml").toStdWString());
  {
    TOStream out(path);
    out.openChild("fixture");
    node->saveData(out);
    out.closeChild();
    if (!out.checkStatus()) return 8;
  }
  TFxP loaded = new TExternalProgramFx();
  auto *copy = dynamic_cast<TExternalProgramFx *>(loaded.getPointer());
  {
    TIStream in(path);
    std::string tag;
    if (!in.openChild(tag) || tag != "fixture") return 9;
    copy->loadData(in);
    in.closeChild();
  }
  if (!checkPixels(copy)) return 10;
  TFxP clone = copy->clone(false);
  if (!checkPixels(dynamic_cast<TExternalProgramFx *>(clone.getPointer()))) return 11;
  std::puts("PASS saveData/loadData and clone");
  if (install) {
    // Opt-in for the portable test copy only. Do not touch global profiles.
    const QString menu = QCoreApplication::applicationDirPath() +
                         "/portablestuff/profiles/layouts/fxs/fxs.lst";
    QFile original(menu);
    if (!original.open(QIODevice::ReadOnly)) return 13;
    auto bytes = original.readAll();
    if (original.error() != QFileDevice::NoError) return 13;
    original.close();
    const int pos = bytes.lastIndexOf("</fxs>");
    if (pos < 0 || bytes.contains("_ext_ImageMagickNegate")) return 14;
    if (!QFile::copy(menu, menu + ".before-negate")) return 15;
    bytes.insert(pos, "  <External>\n    _ext_ImageMagickNegate\n  </External>\n");
    QSaveFile updated(menu);
    if (!updated.open(QIODevice::WriteOnly) ||
        updated.write(bytes) != bytes.size() || !updated.commit()) return 16;
    std::puts("Installed External / _ext_ImageMagickNegate in the portable menu.");
  }
  cleanup.keep = install;
  return 0;
}
}  // namespace

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  const auto args = app.arguments();
  if (args.size() != 2 && !(args.size() == 3 && args.at(2) == "--install"))
    return 1;
  try {
    Tiio::defineStd();
    initImageIo();
    TThread::init();
    return run(args.at(1), args.size() == 3);
  } catch (const TException &e) {
    std::fprintf(stderr, "External FX: %s\n", qPrintable(QString::fromStdWString(e.getMessage())));
  } catch (...) {
    std::fputs("Unexpected External FX exception\n", stderr);
  }
  return 12;
}
