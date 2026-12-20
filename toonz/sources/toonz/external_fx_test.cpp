// OT-Dev only. Run from a writable portable package with a trusted magick.exe.
#include "texternfx.h"
#include "tdoubleparam.h"
#include "tparamcontainer.h"
#include <algorithm>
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

bool checkPixels(TExternalProgramFx *fx, int gain = 0) {
  TFxP source = new NegateFixture();
  if (!fx || !fx->getInputPort("src")) return false;
  fx->connect("src", source.getPointer());
  TRaster32P raster(8, 8);
  TTile tile(raster);
  TRenderSettings settings;
  fx->doCompute(tile, gain == 2 ? 9.0 : 0.0, settings);
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 8; ++x) {
      const auto pixel = raster->pixels(y)[x];
      if (pixel.r != (gain ? 18 * gain : 237) ||
          pixel.g != (gain ? 52 * gain : 203) ||
          pixel.b != (gain ? 86 * gain : 169) || pixel.m != 255)
        return false;
    }
  fx->disconnect("src");
  return true;
}

int run(const QString &program, bool install, bool animated) {
  QFileInfo exe(program);
  if (!exe.isAbsolute() || !exe.isFile() || !exe.isExecutable()) return 2;
  const QString folder = QCoreApplication::applicationDirPath() + "/plugins/externFxs";
  if (!QDir().mkpath(folder)) return 3;
  const QString name = animated ? "OTDevGainTest" : (install ? "ImageMagickNegate" : "OTDevNegateTest");
  QFile xml(folder + "/" + name + ".xml");
  if (!xml.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return 4;
  struct Cleanup {
    QFile &file;
    bool keep;
    ~Cleanup() { if (!keep) file.remove(); }
  } cleanup{xml, false};
  auto data = QString(
      "<externFx>\n"
      "  <executable path=\"%1\" args=\"$src -channel RGB -negate +channel PNG32:$out\"/>\n"
      "  <inport name=\"src\" ext=\"png\"/>\n"
      "  <outport name=\"out\" ext=\"png\"/>\n"
      "</externFx>\n").arg(QDir::fromNativeSeparators(exe.absoluteFilePath()).toHtmlEscaped()).toUtf8();
  if (animated) {
    data.replace("<externFx>", "<externFx menu=\"true\">");
    data.replace("-negate", "-evaluate Multiply $Gain");
    data.replace("</externFx>", "<param name=\"Gain\" type=\"double\" default=\"1\" min=\"0\" max=\"3\" step=\"0.1\"/>\n</externFx>");
  }
  if (xml.write(data) != data.size() || !xml.flush()) return 5;
  xml.close();
  TFxP fx = TExternFx::create(name.toStdString());
  auto *node = dynamic_cast<TExternalProgramFx *>(fx.getPointer());
  if (!node) return 20;
  TExternalProgramPolicy::setAllowed(false);
  try {
    TRaster32P raster(8, 8);
    TTile tile(raster);
    node->doCompute(tile, 0, TRenderSettings());
    return 21;
  } catch (const TException &e) {
    if (e.getMessage().find(L"disabled") == std::wstring::npos) return 22;
  }
  if (animated) {
    std::vector<std::string> names;
    TExternFx::getNames(names);
    if (std::find(names.begin(), names.end(), name.toStdString()) == names.end())
      return 23;
    auto *gain = dynamic_cast<TDoubleParam *>(node->getParams()->getParam("Gain"));
    if (!gain || gain->getDefaultValue() != 1.0) return 24;
    gain->setValue(0, 1);
    gain->setValue(9, 2);
  }
  TExternalProgramPolicy::setAllowed(true);
  auto verify = [animated](TExternalProgramFx *fx) {
    return animated ? checkPixels(fx, 1) && checkPixels(fx, 2) : checkPixels(fx);
  };
  if (!verify(node)) return 6;
  if (!animated) std::puts("PASS factory -> ImageMagick -> 64 inverted pixels");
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
  if (!verify(copy)) return 10;
  TFxP clone = copy->clone(false);
  if (!verify(dynamic_cast<TExternalProgramFx *>(clone.getPointer()))) return 11;
  std::puts(animated ? "PASS XML discovery, permission gate and animated Gain at frames 1 and 10 after reload and clone" : "PASS saveData/loadData and clone");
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
    const int status = run(args.at(1), false, true);
    if (status) return status;
    return run(args.at(1), args.size() == 3, false);
  } catch (const TException &e) {
    std::fprintf(stderr, "External FX: %s\n", qPrintable(QString::fromStdWString(e.getMessage())));
  } catch (...) {
    std::fputs("Unexpected External FX exception\n", stderr);
  }
  return 12;
}
