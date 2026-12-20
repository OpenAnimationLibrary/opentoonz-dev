

#include "texternfx.h"
#include <QFileInfo>
#include <QDir>
#include <atomic>
#include <cmath>
#include <set>
#include "tsystem.h"
#include "tdoubleparam.h"
#include "timage_io.h"
//#include "tfx.h"
#include "trasterfx.h"
//#include "tsystem.h"
//#include "tparamcontainer.h"
#include "tfxparam.h"
#include "tstream.h"
#include "trop.h"

#include <QProcess>
#include <cctype>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {
std::atomic<bool> programsAllowed{false};

// Split the template before substituting paths so each path remains literal.
// Support Qt versions before 5.15 and retain explicit empty arguments.
std::vector<std::string> splitArguments(const std::string &line) {
  std::vector<std::string> result;
  std::string word;
  bool quoted = false, started = false;
  for (size_t i = 0; i < line.size(); ++i) {
    if (line[i] == '"') {
      if (line.compare(i, 3, "\"\"\"") == 0) {
        word += '"';
        i += 2;
      } else {
        quoted = !quoted;
      }
      started = true;
    } else if (!quoted && std::isspace(static_cast<unsigned char>(line[i]))) {
      if (started) result.push_back(word);
      word.clear();
      started = false;
    } else {
      word += line[i];
      started = true;
    }
  }
  if (quoted) throw TException("External FX: unmatched quote");
  if (started) result.push_back(word);
  return result;
}

struct TemporaryFiles {
  std::map<std::string, TFilePath> paths;
  ~TemporaryFiles() {
    for (const auto &entry : paths) {
      try {
        if (TFileStatus(entry.second).doesExist())
          TSystem::deleteFile(entry.second);
      } catch (...) {
        // Cleanup must not mask a render error.
      }
    }
  }
};

void runExternalProgram(const TFilePath &path, const QStringList &arguments) {
  QProcess process;
  process.setStandardInputFile(QProcess::nullDevice());
  process.setStandardOutputFile(QProcess::nullDevice());
  process.setStandardErrorFile(QProcess::nullDevice());
  process.start(QString::fromStdWString(path.getWideString()), arguments);
  if (!process.waitForStarted())
    throw TException("External FX: could not start program");
  if (!process.waitForFinished(60000)) {
    process.kill();
    process.waitForFinished();
    throw TException("External FX: program timed out");
  }
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
    throw TException("External FX: program failed");
}


TFilePath getExternFxPath() {
  return TSystem::getBinDir() + "plugins" + "externFxs";
}

bool validDefinitionName(const std::string &name) {
  // Keep localized filenames intact. Require one component and verify the
  // resolved XML directory separately before opening the definition.
  if (name.empty() || name == "." || name == "..") return false;
  for (unsigned char c : name)
    if (c < 32 || c == '/' || c == '\\' || c == ':') return false;
  return true;
}
}

//=========================================================

void TExternalProgramPolicy::setAllowed(bool allowed) { programsAllowed = allowed; }
bool TExternalProgramPolicy::isAllowed() { return programsAllowed.load(); }

void TExternFx::getNames(std::vector<std::string> &names) {
  names.clear();
  const QDir dir(QString::fromStdWString(getExternFxPath().getWideString()));
  for (const auto &file : dir.entryInfoList(QStringList() << "*.xml",
                                           QDir::Files | QDir::NoSymLinks)) {
    try {
      const auto id = file.completeBaseName().toStdString();
      TExternalProgramFx fx(id);
      if (fx.m_authorized && fx.m_showInMenu) names.push_back(id);
    } catch (...) {
      // One malformed definition must not prevent loading the other effects.
    }
  }
}

//=========================================================

TExternFx *TExternFx::create(std::string name) {
  TExternalProgramFx *fx = new TExternalProgramFx(name);
  return fx;
}

//=========================================================

TExternalProgramFx::TExternalProgramFx(std::string name)
    : m_externFxName(name) {
  initialize(name);
  setName(L"ExternalProgramFx");
  //    addInputPort("input2", m_input2);
}

//------------------------------------------------------------------

TExternalProgramFx::TExternalProgramFx() : m_externFxName() {
  setName(L"ExternalProgramFx");
  //    addInputPort("input2", m_input2);
}

//------------------------------------------------------------------

TExternalProgramFx::~TExternalProgramFx() {}

//------------------------------------------------------------------

void TExternalProgramFx::initialize(std::string name) {
  m_authorized = false;
  m_showInMenu = false;
  if (!validDefinitionName(name)) return;
  const auto root = getExternFxPath();
  const auto fp   = root + (name + ".xml");
  const QFileInfo xml(QString::fromStdWString(fp.getWideString()));
  const QFileInfo dir(QString::fromStdWString(root.getWideString()));
  if (!dir.isAbsolute() || !dir.isDir() || !xml.isFile() || xml.isSymLink() ||
      dir.canonicalFilePath().isEmpty() ||
      xml.canonicalPath() != dir.canonicalFilePath())
    return;
  TIStream is(fp);
  if (!is) return;

  std::string tagName;
  if (!is.matchTag(tagName) || tagName != "externFx") return;

  m_showInMenu = is.getTagAttribute("menu") == "true";
  std::set<std::string> identifiers;
  int outputs = 0;
  try {
    while (is.matchTag(tagName)) {
      if (tagName == "executable") {
        TFilePath executable = TFilePath(is.getTagAttribute("path"));
        std::string args     = is.getTagAttribute("args");
        if (!executable.isAbsolute())
          throw TException("missing executable path");
        if (args == "") throw TException("missing args string");
        if (m_authorized) throw TException("duplicate executable");
        setExecutable(executable, args);
      } else if (tagName == "inport" || tagName == "outport") {
        std::string portName = is.getTagAttribute("name");
        std::string ext      = is.getTagAttribute("ext");
        if (portName == "") throw TException("missing port name");
        if (ext == "") throw TException("missing port ext");
        if (!identifiers.insert(portName).second)
          throw TException("duplicate port or parameter");
        if (tagName == "outport") ++outputs;
        addPort(portName, ext, tagName == "inport");
      } else if (tagName == "param") {
        std::string paramName = is.getTagAttribute("name");
        if (paramName == "") throw TException("missing param name");
        std::string type = is.getTagAttribute("type");
        if (type == "") throw TException("missing param type");
        if (type != "double")
          throw TException("param type not yet implemented");
        if (!identifiers.insert(paramName).second)
          throw TException("duplicate port or parameter");
        auto number = [&](const char *key, double fallback) {
          const auto text = is.getTagAttribute(key);
          if (text.empty()) return fallback;
          bool ok = false;
          double v = QString::fromStdString(text).toDouble(&ok);
          if (!ok || !std::isfinite(v)) throw TException("invalid FX number");
          return v;
        };
        double initial = number("default", 0.0);
        TDoubleParamP param = new TDoubleParam(initial);
        if (!is.getTagAttribute("min").empty() || !is.getTagAttribute("max").empty()) {
          double lo = number("min", initial);
          double hi = number("max", initial);
          double step = number("step", 1.0);
          if (lo >= hi || initial < lo || initial > hi || step <= 0)
            throw TException("invalid FX range");
          param->setValueRange(lo, hi, step);
        }
        param->setName(paramName);
        m_params.push_back(param);
      } else
        throw TException("unexpected tag " + tagName);
    }
    is.closeChild();
    if (outputs != 1) throw TException("expected one output");

    for (int i = 0; i < (int)m_params.size(); i++)
      bindParam(this, m_params[i]->getName(), m_params[i]);

  } catch (...) {
    m_authorized = false;
  }
}

//------------------------------------------------------------------

void TExternalProgramFx::addPort(std::string portName, std::string ext,
                                 bool isInput) {
  if (isInput) {
    m_ownedPorts.emplace_back(new TRasterFxPort());
    TRasterFxPort *port = m_ownedPorts.back().get();
    m_ports[portName]   = Port(portName, ext, port);
    addInputPort(portName, *port);
  } else
    m_ports[portName] = Port(portName, ext, 0);
}

//------------------------------------------------------------------

// void TExternalProgramFx::addParam(string paramName, const TParamP &param)
//{
//  m_params[paramName] = param;
//  TFx::addParam(paramName, param);
//}

//------------------------------------------------------------------

bool TExternalProgramFx::resolveLocalDefinition() {
  if (!validDefinitionName(m_externFxName)) return false;
  TExternalProgramFx local(m_externFxName);
  if (!local.m_authorized || !local.m_executablePath.isAbsolute() ||
      local.m_ports.size() != m_ports.size() ||
      local.m_params.size() != m_params.size())
    return false;

  for (const auto &item : m_ports) {
    auto it = local.m_ports.find(item.first);
    if (it == local.m_ports.end() || it->second.m_ext != item.second.m_ext ||
        bool(it->second.m_port) != bool(item.second.m_port))
      return false;
  }
  for (size_t i = 0; i < m_params.size(); ++i)
    if (local.m_params[i]->getName() != m_params[i]->getName()) return false;
  for (size_t i = 0; i < m_params.size(); ++i) {
    TDoubleParamP installed = local.m_params[i];
    TDoubleParamP saved = m_params[i];
    double lo, hi, step;
    if (installed->getValueRange(lo, hi, step)) saved->setValueRange(lo, hi, step);
  }
  setExecutable(local.m_executablePath, local.m_args);
  return true;
}

//------------------------------------------------------------------

TFx *TExternalProgramFx::clone(bool recursive) const {
  // Reopening a definition by scene name could turn a blocked FX into an
  // enabled one. Preserve the loaded schema even when no definition exists.
  auto *fx = new TExternalProgramFx();
  fx->m_externFxName   = m_externFxName;
  fx->m_executablePath = m_executablePath;
  fx->m_args           = m_args;
  fx->m_authorized     = m_authorized;
  fx->setActiveTimeRegion(getActiveTimeRegion());
  for (int i = 0; i < getInputPortCount(); ++i) {
    const auto name = getInputPortName(i);
    fx->addPort(name, m_ports.at(name).m_ext, true);
  }
  for (const auto &entry : m_ports)
    if (!entry.second.m_port)
      fx->addPort(entry.first, entry.second.m_ext, false);
  for (const auto &source : m_params) {
    TDoubleParamP param = new TDoubleParam();
    param->setName(source->getName());
    fx->m_params.push_back(param);
  }
  // bindParam stores the address of the smart pointer. Bind only after
  // the vector stops growing, never to a temporary local variable.
  for (auto &param : fx->m_params)
    bindParam(fx, param->getName(), param);
  fx->getParams()->copy(getParams());

  // copia ricorsiva sulle porte
  if (recursive) {
    for (int i = 0; i < getInputPortCount(); ++i) {
      TFxPort *port = getInputPort(i);
      if (port->getFx())
        fx->connect(getInputPortName(i), port->getFx()->clone(true));
    }
  }

  // std::map<std::string, TParamP>::const_iterator j;
  // for(j=m_params.begin(); j!=m_params.end(); ++j)
  //  fx->addParam(j->first, j->second->clone());

  return fx;
}

//------------------------------------------------------------------

std::string TExternalProgramFx::getAlias(double frame, const TRenderSettings &info) const {
  return TExternFx::getAlias(frame, info) + "[" + m_externFxName +
         (m_authorized && TExternalProgramPolicy::isAllowed() ? ":on]" : ":off]");
}

bool TExternalProgramFx::doGetBBox(double frame, TRectD &bBox,
                                   const TRenderSettings &info) {
  // bBox = TRectD(-30,-30,30,30);
  //  return true;

  std::map<std::string, Port>::const_iterator portIt;
  for (portIt = m_ports.begin(); portIt != m_ports.end(); ++portIt) {
    if (portIt->second.m_port != 0) {
      TRasterFxPort *tmp;
      tmp = portIt->second.m_port;
      if (tmp->isConnected()) {
        TRectD tmpbBox;
        (*tmp)->doGetBBox(frame, tmpbBox, info);
        bBox += tmpbBox;
      }
    }
  }

  if (bBox.isEmpty()) {
    bBox = TRectD();
    return false;
  } else
    return true;
  /*
if(m_input1.isConnected() || m_input2.isConnected())
{
bool ret = m_input1->doGetBBox(frame, bBox) || m_input1->doGetBBox(frame, bBox);
return ret;
}
else
{
bBox = TRectD();
return false;
}
*/
}

//------------------------------------------------------------------

void TExternalProgramFx::doCompute(TTile &tile, double frame,
                                   const TRenderSettings &ri) {
  if (!TExternalProgramPolicy::isAllowed())
    throw TException("External FX disabled: enable Run External Effect Programs "
                     "in Preview/Render or pass -allowexternalprograms to TComposer");
  if (!m_authorized)
    throw TException("External FX blocked: no matching local definition with "
                     "an absolute executable path in plugins/externFxs");
  TRaster32P ras = tile.getRaster();
  if (!ras) return;
  TemporaryFiles files;
  auto &tmpFiles = files.paths;
  TFilePath outputTmpFile;

  std::map<std::string, Port>::const_iterator portIt;
  for (portIt = m_ports.begin(); portIt != m_ports.end(); ++portIt) {
    TFilePath fp            = TSystem::getUniqueFile("externfx");
    fp                      = fp.withType(portIt->second.m_ext);
    tmpFiles[portIt->first] = fp;
    if (portIt->second.m_port == 0)  // solo una porta e' di output
      outputTmpFile = fp;
    else {
      TRasterFxPort *tmp;
      tmp = portIt->second.m_port;
      if (tmp->isConnected()) {
        (*tmp)->compute(tile, frame, ri);
        TImageWriter::save(fp, ras);
      }
    }
  }

  if (outputTmpFile == TFilePath())
    throw TException("External FX: missing output port");

  std::string command = m_args;
#ifdef _WIN32
  const auto source = QString::fromStdString(command).toStdWString();
  DWORD size = ExpandEnvironmentStringsW(source.c_str(), nullptr, 0);
  if (!size) throw TException("External FX: environment expansion failed");
  std::vector<wchar_t> expanded(size);
  DWORD count = ExpandEnvironmentStringsW(source.c_str(), expanded.data(), size);
  if (!count || count > size)
    throw TException("External FX: environment expansion failed");
  command = QString::fromWCharArray(expanded.data()).toStdString();
#endif

  QStringList arguments;
  for (auto &arg : splitArguments(command)) {
    size_t i = 0;
    while ((i = arg.find('$', i)) != std::string::npos) {
      size_t end = i + 1;
      while (end < arg.size() &&
             std::isalnum(static_cast<unsigned char>(arg[end])))
        ++end;
      if (end == i + 1) {
        if (end < arg.size() && arg[end] == '$') arg.erase(i, 1);
        ++i;
        continue;
      }

      const auto name = arg.substr(i + 1, end - i - 1);
      std::string value;
      auto it = tmpFiles.find(name);
      if (it != tmpFiles.end()) {
        value = QString::fromStdWString(it->second.getWideString()).toStdString();
      } else {
        TDoubleParamP param = TParamP(getParams()->getParam(name));
        if (param) value = std::to_string(param->getValue(frame));
      }
      arg.replace(i, end - i, value);
      i += value.size();
    }
    arguments.append(QString::fromStdString(arg));
  }

  runExternalProgram(m_executablePath, arguments);
  // load() replaces its raster argument. Copy the result into the actual tile.
  TRasterP output;
  if (!TImageReader::load(outputTmpFile, output) || !output)
    throw TException("External FX: could not read output image");
  if (output->getLx() != ras->getLx() || output->getLy() != ras->getLy())
    throw TException("External FX: output size does not match render tile");
  TRaster32P rgba = output;
  if (rgba)
    ras->copy(rgba);
  else
    TRop::convert(ras, output);
}

//------------------------------------------------------------------

void TExternalProgramFx::loadData(TIStream &is) {
  m_authorized = false;
  std::string tagName;
  while (is.openChild(tagName)) {
    if (tagName == "path") {
      TFilePath ignored;
      is >> ignored;
    } else if (tagName == "args") {
      std::string ignored;
      is >> ignored;
    } else if (tagName == "name") {
      is >> m_externFxName;
    } else if (tagName == "params") {
      while (is.matchTag(tagName)) {
        if (tagName == "param") {
          // assert(0);
          std::string paramName = is.getTagAttribute("name");
          TDoubleParamP param   = new TDoubleParam();
          param->setName(paramName);
          m_params.push_back(param);
        } else
          throw TException("unexpected tag " + tagName);
      }
      for (int i = 0; i < (int)m_params.size(); i++)
        bindParam(this, m_params[i]->getName(), m_params[i]);
    } else if (tagName == "curves") {
      size_t index = 0;
      while (is.openChild(tagName)) {
        if (tagName != "curve" || index >= m_params.size())
          throw TException("invalid External FX curve");
        m_params[index++]->loadData(is);
        is.closeChild();
      }
    } else if (tagName == "ports") {
      while (is.matchTag(tagName)) {
        if (tagName == "port") {
          std::string name = is.getTagAttribute("name");
          std::string ext  = is.getTagAttribute("ext");
          addPort(name, ext, true);
        } else if (tagName == "outport") {
          std::string name = is.getTagAttribute("name");
          std::string ext  = is.getTagAttribute("ext");
          addPort(name, ext, false);
        } else
          throw TException("unexpected tag " + tagName);
      }
    } else if (tagName == "super") {
      TExternFx::loadData(is);
    } else
      throw TException("unexpected tag " + tagName);
    is.closeChild();
  }
  try {
    m_authorized = resolveLocalDefinition();
  } catch (...) {
    // Preserve scene data for editing if the local definition is unreadable.
    m_authorized = false;
  }
}

void TExternalProgramFx::saveData(TOStream &os) {
  os.child("name") << m_externFxName;
  // Only the local declaration supplies the executable and arguments.
  os.openChild("params");
  for (int i = 0; i < getParams()->getParamCount(); i++) {
    std::map<std::string, std::string> attr;
    attr["name"] = getParams()->getParamName(i);
    attr["type"] = "double";
    os.openCloseChild("param", attr);
  }
  os.closeChild();
  if (!m_params.empty()) {
    os.openChild("curves");
    for (auto &param : m_params) {
      os.openChild("curve");
      param->saveData(os);
      os.closeChild();
    }
    os.closeChild();
  }
  os.openChild("ports");
  std::map<std::string, Port>::iterator portIt;
  for (portIt = m_ports.begin(); portIt != m_ports.end(); ++portIt) {
    std::map<std::string, std::string> attr;
    attr["name"]        = portIt->second.m_name;
    attr["ext"]         = portIt->second.m_ext;
    std::string tagName = portIt->second.m_port == 0 ? "outport" : "port";
    os.openCloseChild(tagName, attr);
  }
  os.closeChild();
  os.openChild("super");
  TExternFx::saveData(os);
  os.closeChild();
}

//------------------------------------------------------------------

#ifdef CICCIO
//-------------------------------------------------------------------

void ExternalProgramFx::doCompute(TTile &tile, double frame,
                                  const TRenderSettings &ri) {
  if (!m_input1.isConnected() || !m_input2.isConnected()) {
    tile.getRaster()->clear();
    return;
  }
  std::string name1("C:\\temp\\uno..tif");
  std::string name2("C:\\temp\\due..tif");
  std::string outname("C:\\temp\\outfile.0001.jpg");
  std::string program("C:\\temp\\xdissolve.exe");
  std::string extension(".jpg");
  TFilePath programpath(program);

  m_input1->compute(tile, frame, ri);
  TFilePath fname1(name1);
  TFilePath fname2(name2);
  std::string tmp1 = fname1.getName() + extension;
  std::string tmp2 = fname2.getName() + extension;

  TFilePath tmpname1(fname1.getParentDir() + tmp1);
  TFilePath tmpname2(fname2.getParentDir() + tmp2);
  TFilePath out(outname);
  TImageWriter::save(tmpname1, tile.getRaster());
  m_input2->compute(tile, frame, ri);
  TImageWriter::save(tmpname2, tile.getRaster());

  std::string arglist = " -range1 1 1 -start2 1 -startout 1 ";
  arglist += toString(tmpname1.getWideString());
  arglist += " " + toString(tmpname2.getWideString());
  arglist += " " + outname;
  std::string cmdline = program + arglist;

#ifdef _WIN32
  STARTUPINFO si;
  PROCESS_INFORMATION pinfo;

  GetStartupInfo(&si);

  BOOL ret =
      CreateProcess(NULL,                     // name of executable module
                    (char *)cmdline.c_str(),  // command line string
                    NULL,                     // SD
                    NULL,                     // SD
                    TRUE,                     // handle inheritance option
                    CREATE_NO_WINDOW, /*CREATE_NEW_CONSOLE*/  // creation flags
                    NULL,   // new environment block
                    NULL,   // current directory name
                    &si,    // startup information
                    &pinfo  // process information
                    );

  if (!ret) DWORD err = GetLastError();

  // aspetta che il processo termini
  WaitForSingleObject(pinfo.hProcess, INFINITE);

  DWORD exitCode;
  ret = GetExitCodeProcess(pinfo.hProcess,  // handle to the process
                           &exitCode);      // termination status

#else
  int exitCode = system(cmdline.c_str());
#endif
  TImageReader::load(out, tile.getRaster());

  TSystem::deleteFile(tmpname1);
  TSystem::deleteFile(tmpname2);
  TSystem::deleteFile(out);
}

FX_PLUGIN_IDENTIFIER(ExternalProgramFx, "externalProgramFx");
* /

#endif
    FX_IDENTIFIER(TExternalProgramFx, "externalProgramFx")
